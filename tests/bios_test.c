/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit test of the high-level BIOS (runtime/bios/psx_bios.c) with a stub CPU side: "game functions" are C callbacks
 * registered at fake addresses and run by psx_call(); COP0, the interrupt controller and time are simulated. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "psx_bios.h"
#include "psx_bios_hooks.h"
#include "psx_rec.h"

/* ---- stub CPU side ---- */
PsxCpu R;
uint8_t psx_ram[0x200000];
uint8_t psx_scratch[0x400];

static uint32_t cop0[32];
uint32_t cop0_read(int reg) { return cop0[reg]; }
void cop0_write(int reg, uint32_t v) { cop0[reg] = v; }
void cop0_rfe(void) { cop0[12] = (cop0[12] & ~0xFu) | ((cop0[12] >> 2) & 0xFu); }
static int in_exc;
int cpu_in_exception(void) { return in_exc; }
void cpu_set_in_exception(int on) { in_exc = on; }

static uint32_t i_stat, i_mask;
uint32_t psx_io_r32(uint32_t p) { return p == 0x1f801070 ? i_stat : p == 0x1f801074 ? i_mask : 0; }
uint32_t psx_io_r16(uint32_t p) { return psx_io_r32(p) & 0xffff; }
uint32_t psx_io_r8(uint32_t p) { (void)p; return 0; }
void psx_io_w32(uint32_t p, uint32_t v) {
    if (p == 0x1f801070) i_stat &= v;  /* writing 0 bits acknowledges */
    else if (p == 0x1f801074) i_mask = v;
}
void psx_io_w16(uint32_t p, uint32_t v) { psx_io_w32(p, v | 0xffff0000u); }
void psx_io_w8(uint32_t p, uint32_t v) { (void)p; (void)v; }

static void (*events_hook)(void);
static int events_calls;
void psx_events(void) {
    events_calls++;
    R.next_event = R.cycles + 1000;
    if (events_hook) events_hook();
}

uint16_t host_pad_buttons(int port) { (void)port; return 0; }

typedef void (*game_fn)(void);
static struct { uint32_t addr; game_fn fn; } game_fns[32];
static int n_game_fns;
static void reg_fn(uint32_t addr, game_fn fn) { game_fns[n_game_fns].addr = addr; game_fns[n_game_fns++].fn = fn; }

void psx_call(uint32_t addr) {
    uint32_t ra = R.r[31];
    int i;
    R.r[31] = 0xdead0000u;
    for (i = 0; i < n_game_fns; i++)
        if (game_fns[i].addr == addr) { game_fns[i].fn(); R.r[31] = ra; return; }
    fprintf(stderr, "psx_call: no function at %08x\n", addr);
    exit(2);
}

/* ---- helpers ---- */
static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static uint32_t bcall(uint32_t vec, uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    R.r[4] = a0; R.r[5] = a1; R.r[6] = a2; R.r[7] = a3; R.r[9] = fn;
    psx_bios_call(vec);
    return R.r[2];
}
static void put_str(uint32_t addr, const char *s) { memcpy(psx_ram + (addr & 0x1fffff), s, strlen(s) + 1); }

/* What the CPU side does before bios_exception(): EPC, Cause, SR mode stack push. */
static void take_irq(void) {
    uint32_t sr = cop0[12];
    cop0[14] = 0x80012340u;
    cop0[13] = 0x400;
    cop0[12] = (sr & ~0x3Fu) | ((sr << 2) & 0x3Cu);
    bios_exception();
}

static void reset(void) {
    memset(&R, 0, sizeof(R));
    memset(psx_ram, 0, sizeof(psx_ram));
    memset(cop0, 0, sizeof(cop0));
    i_stat = i_mask = 0;
    events_hook = NULL;
    n_game_fns = 0;
    bios_init();
    cop0[12] = 0x401;  /* IEc, IM2 */
}

/* ---- heap ---- */
static void test_heap(void) {
    uint32_t p1, p2, p3, p4, p5, i;
    reset();
    memset(psx_ram + 0x100000, 0xaa, 0x8000);
    bcall(0xA0, 0x39, 0x80100000u, 0x8000, 0, 0);  /* InitHeap */
    p1 = bcall(0xA0, 0x33, 100, 0, 0, 0);
    p2 = bcall(0xA0, 0x33, 200, 0, 0, 0);
    CHECK(p1 >= 0x80100000u && p1 + 100 <= 0x80108000u);
    CHECK(p2 >= p1 + 100 && p2 + 200 <= 0x80108000u);
    bcall(0xA0, 0x34, p1, 0, 0, 0);  /* free */
    p3 = bcall(0xA0, 0x33, 64, 0, 0, 0);
    CHECK(p3 == p1);  /* the freed block is reused */
    for (i = 0; i < 200; i++) psx_ram[(p2 & 0x1fffff) + i] = (uint8_t)i;
    p4 = bcall(0xA0, 0x38, p2, 400, 0, 0);  /* realloc */
    CHECK(p4 != 0 && p4 != p2);
    for (i = 0; i < 200; i++)
        if (psx_ram[(p4 & 0x1fffff) + i] != (uint8_t)i) break;
    CHECK(i == 200);  /* contents kept */
    p5 = bcall(0xA0, 0x37, 10, 10, 0, 0);  /* calloc */
    CHECK(p5 != 0);
    for (i = 0; i < 100; i++)
        if (psx_ram[(p5 & 0x1fffff) + i] != 0) break;
    CHECK(i == 100);
    CHECK(bcall(0xA0, 0x33, 0x10000, 0, 0, 0) == 0);  /* larger than the heap */
}

/* ---- events ---- */
static int handler_calls, handler_irq_masked;
static void ev_handler(void) {
    handler_calls++;
    handler_irq_masked = (cop0[12] & 0x400) == 0;
}

static uint32_t mark_ev;
static void deliver_from_irq(void) {
    if (events_calls == 3) bcall(0xB0, 0x07, 0xf0000009u, 0x20, 0, 0);
}

static void test_events(void) {
    uint32_t ev, st;
    reset();
    reg_fn(0x80020000u, ev_handler);
    ev = bcall(0xB0, 0x08, 0xf2000003u, 2, 0x1000, 0x80020000u);  /* OpenEvent, EvMdCALL */
    CHECK((ev >> 24) == 0xf1);
    bcall(0xB0, 0x07, 0xf2000003u, 2, 0, 0);
    CHECK(handler_calls == 0);  /* disabled */
    CHECK(bcall(0xB0, 0x0c, ev, 0, 0, 0) == 1);  /* EnableEvent */
    bcall(0xB0, 0x07, 0xf2000003u, 2, 0, 0);
    CHECK(handler_calls == 1);
    CHECK(handler_irq_masked);       /* handlers run with interrupts off */
    CHECK(cop0[12] == 0x401);        /* and SR is back afterwards */
    bcall(0xB0, 0x07, 0xf2000003u, 4, 0, 0);
    CHECK(handler_calls == 1);  /* other spec */
    bcall(0xB0, 0x0d, ev, 0, 0, 0);  /* DisableEvent */
    bcall(0xB0, 0x07, 0xf2000003u, 2, 0, 0);
    CHECK(handler_calls == 1);
    bcall(0xB0, 0x09, ev, 0, 0, 0);  /* CloseEvent */

    mark_ev = bcall(0xB0, 0x08, 0xf0000009u, 0x20, 0x2000, 0);  /* EvMdMARK */
    CHECK(bcall(0xB0, 0x0b, mark_ev, 0, 0, 0) == 0);  /* TestEvent: disabled */
    CHECK(bcall(0xB0, 0x0a, mark_ev, 0, 0, 0) == 0);  /* WaitEvent: disabled returns 0 */
    bcall(0xB0, 0x0c, mark_ev, 0, 0, 0);
    CHECK(bcall(0xB0, 0x0b, mark_ev, 0, 0, 0) == 0);  /* busy */
    bcall(0xB0, 0x07, 0xf0000009u, 0x20, 0, 0);
    CHECK(bcall(0xB0, 0x0b, mark_ev, 0, 0, 0) == 1);  /* ready, then back to busy */
    CHECK(bcall(0xB0, 0x0b, mark_ev, 0, 0, 0) == 0);

    events_calls = 0;
    events_hook = deliver_from_irq;  /* "an interrupt" delivers the event while WaitEvent spins */
    CHECK(bcall(0xB0, 0x0a, mark_ev, 0, 0, 0) == 1);
    CHECK(events_calls == 3);
    st = *(uint32_t *)(psx_ram + ((*(uint32_t *)(psx_ram + 0x120)) & 0x1fffff) + (mark_ev & 0xffff) * 0x1c + 4);
    CHECK(st == 0x2000);  /* back to busy */
}

/* ---- interrupt chains and ReturnFromException ---- */
static int h1_calls, h2_calls, low_prio_calls, after_rfe;
static void game_verifier(void) { h2_calls++; R.r[2] = (i_stat & i_mask & 0x200) ? 1 : 0; }
static void game_handler(void) {
    h1_calls++;
    psx_w32(0x1f801070, ~0x200u);  /* acknowledge IRQ9 (SPU) */
    R.r[16] = 0xbad; R.r[29] = 0xbad; R.r[2] = 0xbad;
}
static void game_handler_rfe(void) {
    h1_calls++;
    psx_w32(0x1f801070, ~0x200u);
    R.r[16] = 0xbad;
    bcall(0xB0, 0x17, 0, 0, 0, 0);  /* ReturnFromException: does not come back */
    after_rfe = 1;
}
static void low_prio_verifier(void) { low_prio_calls++; R.r[2] = 0; }

static void set_regs(void) { R.r[16] = 0x1234; R.r[29] = 0x801ff000u; R.r[2] = 0x55; R.r[31] = 0x80011110u; R.hi = 7; }
static int regs_back(void) {
    return R.r[16] == 0x1234 && R.r[29] == 0x801ff000u && R.r[2] == 0x55 && R.r[31] == 0x80011110u && R.hi == 7;
}

static void test_chain(void) {
    uint32_t tcb;
    reset();
    reg_fn(0x80020100u, game_handler);
    reg_fn(0x80020200u, game_verifier);
    psx_w32(0x80030000u, 0); psx_w32(0x80030004u, 0x80020100u); psx_w32(0x80030008u, 0x80020200u);
    CHECK(bcall(0xC0, 0x02, 1, 0x80030000u, 0, 0) == 0);  /* SysEnqIntRP(1, entry) */

    i_stat = 0x200; i_mask = 0x200;  /* IRQ9: no default kernel handler acknowledges it */
    set_regs();
    take_irq();
    CHECK(h2_calls == 1 && h1_calls == 1);
    CHECK(i_stat == 0);           /* acknowledged by the game handler */
    CHECK(regs_back());           /* registers restored from the TCB */
    CHECK(cop0[12] == 0x401);     /* SR popped by RFE */
    tcb = psx_r32(psx_r32(0x108));
    CHECK(psx_r32(tcb + 8 + 16 * 4) == 0x1234);  /* s0 saved in the TCB, as games may read it */
    CHECK(psx_r32(tcb + 0x88) == 0x80012340u);    /* EPC */

    CHECK(bcall(0xC0, 0x03, 1, 0x80030000u, 0, 0) != 0);  /* SysDeqIntRP */
    set_regs();
    take_irq();  /* nothing pending: the default exit still returns */
    CHECK(h2_calls == 1 && regs_back() && cop0[12] == 0x401);
}

static void test_rfe_unwind(void) {
    reset();
    h1_calls = h2_calls = 0;
    reg_fn(0x80020100u, game_handler_rfe);
    reg_fn(0x80020200u, game_verifier);
    reg_fn(0x80020300u, low_prio_verifier);
    psx_w32(0x80030000u, 0); psx_w32(0x80030004u, 0x80020100u); psx_w32(0x80030008u, 0x80020200u);
    psx_w32(0x80030010u, 0); psx_w32(0x80030014u, 0); psx_w32(0x80030018u, 0x80020300u);
    bcall(0xC0, 0x02, 1, 0x80030000u, 0, 0);
    bcall(0xC0, 0x02, 3, 0x80030010u, 0, 0);  /* lower priority: must be skipped */
    i_stat = 0x200; i_mask = 0x200;  /* IRQ9: no default kernel handler acknowledges it */
    set_regs();
    take_irq();
    CHECK(h1_calls == 1);
    CHECK(after_rfe == 0);       /* the handler's native frame was abandoned */
    CHECK(low_prio_calls == 0);  /* lower priority chains not processed */
    CHECK(regs_back() && cop0[12] == 0x401 && i_stat == 0);
    bcall(0xB0, 0x17, 0, 0, 0, 0);  /* outside an exception: logged and ignored */
    CHECK(R.r[16] == 0x1234);
}

/* ---- SetCustomExitFromException (B0:19) ---- */
static int custom_calls, custom_ok;
static void custom_exit(void) {
    custom_calls++;
    custom_ok = R.r[29] == 0x80050000u && R.r[2] == 1 && R.r[16] == 0x1111 && R.r[23] == 0x8888 &&
                R.r[28] == 0x80060000u && (cop0[12] & 1) == 0;
    psx_w32(0x1f801070, ~1u);
    bcall(0xB0, 0x17, 0, 0, 0, 0);
}

static void test_custom_exit(void) {
    uint32_t b = 0x80040000u, i;
    reset();
    reg_fn(0x80020400u, custom_exit);
    psx_w32(b + 0, 0x80020400u); psx_w32(b + 4, 0x80050000u); psx_w32(b + 8, 0);
    for (i = 0; i < 8; i++) psx_w32(b + 0xc + i * 4, 0x1111 * (i + 1));
    psx_w32(b + 0x2c, 0x80060000u);
    bcall(0xC0, 0x0a, 3, 0, 0, 0);  /* ChangeClearRCnt(3, 0): the kernel does not ack vblank itself */
    bcall(0xB0, 0x19, b, 0, 0, 0);  /* HookEntryInt */
    i_stat = 1; i_mask = 1;
    set_regs();
    take_irq();
    CHECK(custom_calls == 1 && custom_ok);
    CHECK(regs_back() && i_stat == 0 && cop0[12] == 0x401);
    bcall(0xB0, 0x18, 0, 0, 0, 0);  /* ResetEntryInt */
    i_stat = 1;
    psx_w32(0x8600 + 12, 1);       /* vblank auto-ack back on */
    take_irq();
    CHECK(custom_calls == 1 && i_stat == 0);
}

/* ---- critical sections (syscall) ---- */
static void test_critical(void) {
    reset();
    R.r[4] = 1; R.r[16] = 0x77;
    psx_syscall_hle(0x80010000u);
    CHECK(R.r[2] == 1 && (cop0[12] & 0x401) == 0);
    CHECK(R.r[4] == 1 && R.r[16] == 0x77);
    R.r[4] = 1;
    psx_syscall_hle(0x80010000u);
    CHECK(R.r[2] == 0);  /* already in a critical section */
    R.r[4] = 2; R.r[2] = 0x99;
    psx_syscall_hle(0x80010000u);
    CHECK((cop0[12] & 0x401) == 0x401 && R.r[2] == 0x99);
}

/* ---- memory card ---- */
static uint8_t card[128 * 1024];
static int flushes;
static void card_flush(int port, uint32_t off, uint32_t size) { (void)port; (void)off; (void)size; flushes++; }

static void test_card(void) {
    uint32_t buf = 0x80070000u, buf2 = 0x80071000u, dir = 0x80072000u, i, ev;
    reset();
    memset(card, 0, sizeof(card));
    bios_card_attach(0, card, card_flush);
    bcall(0xB0, 0x4a, 0, 0, 0, 0);  /* InitCARD(0) */
    bcall(0xB0, 0x4b, 0, 0, 0, 0);  /* StartCARD */
    put_str(0x80060000u, "bu00:");
    CHECK(bcall(0xB0, 0x41, 0x80060000u, 0, 0, 0) == 1);  /* format */
    CHECK(card[0] == 'M' && card[1] == 'C' && card[128] == 0xa0);
    put_str(0x80060100u, "bu00:NFSTEST");
    CHECK(bcall(0xB0, 0x32, 0x80060100u, 0x200 | (1u << 16) | 2, 0, 0) == 2);  /* open FCREAT, 1 block */
    for (i = 0; i < 128; i++) psx_ram[(buf & 0x1fffff) + i] = (uint8_t)(i * 3);
    CHECK(bcall(0xB0, 0x35, 2, buf, 128, 0) == 128);  /* write */
    CHECK(bcall(0xB0, 0x36, 2, 0, 0, 0) == 2);        /* close */
    CHECK(bcall(0xB0, 0x32, 0x80060100u, 1, 0, 0) == 2);
    CHECK(bcall(0xB0, 0x34, 2, buf2, 128, 0) == 128);  /* read */
    CHECK(!memcmp(psx_ram + (buf & 0x1fffff), psx_ram + (buf2 & 0x1fffff), 128));
    put_str(0x80060200u, "bu00:*");
    CHECK(bcall(0xB0, 0x42, 0x80060200u, dir, 0, 0) == dir);  /* firstfile */
    CHECK(!strcmp((char *)psx_ram + (dir & 0x1fffff), "NFSTEST"));
    CHECK(psx_r32(dir + 24) == 8192);
    CHECK(bcall(0xB0, 0x43, dir, 0, 0, 0) == 0);  /* nextfile: no more */
    put_str(0x80060300u, "bu10:X");
    CHECK(bcall(0xB0, 0x32, 0x80060300u, 1, 0, 0) == 0xffffffffu);  /* no card in slot 2 */
    CHECK(flushes >= 2);

    /* _card_info: the result comes as an event from the vblank interrupt */
    ev = bcall(0xB0, 0x08, 0xf4000001u, 0x0004, 0x2000, 0);
    bcall(0xB0, 0x0c, ev, 0, 0, 0);
    CHECK(bcall(0xA0, 0xab, 0x00, 0, 0, 0) == 1);
    i_stat = 1; i_mask = 1;
    take_irq();
    CHECK(i_stat == 0);  /* vblank acked by the pad/card handler (ChangeClearPad) */
    CHECK(bcall(0xB0, 0x0b, ev, 0, 0, 0) == 1);  /* card present, not new (it was written) */
}

/* ---- dispatch details ---- */
static int patched_calls;
static void patched_malloc(void) { patched_calls++; R.r[2] = 0x1234; }

static void test_dispatch(void) {
    reset();
    CHECK(bcall(0xA0, 0x00, 0, 0, 0, 0) == 0);  /* unimplemented: logged once, returns 0 */
    reg_fn(0x80020500u, patched_malloc);
    psx_w32(0x200 + 0x33 * 4, 0x80020500u);  /* game patches the A0 table */
    CHECK(bcall(0xA0, 0x33, 16, 0, 0, 0) == 0x1234 && patched_calls == 1);
    CHECK(bios_dispatch_kernel(0x1010 + 0x39 * 4) == 1);  /* A0 trap address: InitHeap */
    CHECK(bios_dispatch_kernel(0x80123456u) == 0);
    CHECK(bcall(0xB0, 0x5b, 0, 0, 0, 0) == 0);  /* ChangeClearPad returns the old value (0 at boot) */
}

/* ---- threads (B0:0E OpenTh, 0F CloseTh, 10 ChangeTh) ---- */
static int th_steps;
static uint32_t th_sp, th_gp, th_v0_resume;
static void thread_fn(void) {
    th_sp = R.r[29]; th_gp = R.r[28];
    th_steps++;
    R.r[16] = 0x2222;                                   /* the thread's own s0 */
    th_v0_resume = bcall(0xB0, 0x10, 0xff000000u, 0, 0, 0);   /* back to the main thread */
    CHECK(R.r[16] == 0x2222);
    th_steps++;
    bcall(0xB0, 0x10, 0xff000000u, 0, 0, 0);
    CHECK(0);   /* never resumed again */
}

static void test_threads(void) {
    uint32_t th;
    reset();
    reg_fn(0x80030000u, thread_fn);
    th = bcall(0xB0, 0x0e, 0x80030000u, 0x801f0000u, 0x800c0000u, 0);   /* OpenTh */
    CHECK(th == 0xff000001u);
    R.r[16] = 0x1111;
    CHECK(bcall(0xB0, 0x10, th, 0, 0, 0) == 1);   /* ChangeTh: runs the thread until it switches back */
    CHECK(th_steps == 1 && th_sp == 0x801f0000u && th_gp == 0x800c0000u);
    CHECK(R.r[16] == 0x1111);                     /* the main thread's registers came back */
    CHECK(bcall(0xB0, 0x10, th, 0, 0, 0) == 1);   /* resumes it after its ChangeTh */
    CHECK(th_steps == 2 && th_v0_resume == 1);
    CHECK(bcall(0xB0, 0x10, 0xff000000u, 0, 0, 0) == 1);   /* to itself: nothing happens */
    CHECK(bcall(0xB0, 0x0f, th, 0, 0, 0) == 1);   /* CloseTh */
    CHECK(bcall(0xB0, 0x10, th, 0, 0, 0) == 0);   /* a closed thread is not switched to */
    CHECK(bcall(0xB0, 0x0e, 0x80030000u, 0x801f0000u, 0x800c0000u, 0) == 0xff000001u);   /* the slot is reused */
}

int main(void) {
    test_heap();
    test_events();
    test_chain();
    test_rfe_unwind();
    test_custom_exit();
    test_critical();
    test_card();
    test_dispatch();
    test_threads();
    printf("bios_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
