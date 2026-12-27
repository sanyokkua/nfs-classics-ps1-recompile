/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* Tables, events, threads, interrupts. The facts and their sources: facts/bios.md. */
#include "internal.h"
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>

/* Where the documentation is silent: the choice made. */
enum {
    NEW_THREAD_SR = 0,         /* SR in a thread block that was never used; games write their own after OpenTh */
    VBLANK_ACK_AT_BOOT = 1,    /* the flag of C0:0A for the vertical blank */
    HANDLERS_LOOK_AT_MASK = 1, /* the default handlers take a request only if I_MASK enables it */
    EXIT_HANGS = 1,            /* exit never returns; interrupts go on. 0: back to the game, with a line in the log */
    INTERRUPT_ENTRY = 1184,    /* CPU cycles from the interrupt to the first handler */
    INTERRUPT_EXIT = 128,      /* and from B0:17 back to the game */
    SYSCALL_CYCLES = 60,
    GAME_ELEMENT_CYCLES = 28,  /* an element that the game has put into a chain */
    DELIVER_CYCLES = 334,      /* telling an event to all that are open, and for each of these */
    OPEN_EVENT_CYCLES = 8,
    PADS_CHECK_CYCLES = 58,    /* the pads' handler, at every interrupt once it is installed */
    PADS_CYCLES = 1596,        /* reading both pads, beyond the waiting for their answers */
    CHAIN_LIMIT = 256          /* elements of one chain before it is taken for a loop, which hangs the console */
};

/* SR bits */
#define IE_NOW 0x001u
#define IM_HARDWARE 0x400u
#define IRQ_HANDLERS_MASK (HANDLERS_LOOK_AT_MASK ? psx_io_r32(I_MASK) : 0x7FFu)

/* The default chain elements, in this order at ELEMENTS */
enum { CD_DMA, CD_IO, SYSCALL, VBLANK, TIMER2, TIMER1, TIMER0, PAD_CARD, DEFAULT, ELEMENT_COUNT };
_Static_assert(ELEMENTS + PAD_CARD * 16 == PAD_CARD_ELEMENT, "the element that port.c starts and stops");

/* An interrupt in progress on one thread */
typedef struct Frame {
    jmp_buf out;
    struct Frame *outer;
    uint32_t reg[32], hi, lo, epc, sr, cause;
    volatile int reused; /* the thread was left from inside the handler, so its thread block has the handler's registers */
} Frame;

static struct {
    uint32_t hook;             /* the exit structure (B0:19) */
    uint32_t timer_ack[4];     /* C0:0A; 3: vertical blank */
    uint8_t auto_ack[11];      /* C0:0D */
    uint32_t cd_return[2];     /* A0:9E: 0 drive, 1 DMA */
    uint32_t cd_event[5];
    Heap memory;               /* B0:00 */
    int thread;
    uint8_t alive[BIOS_THREADS], fresh[BIOS_THREADS];
    Frame *frame[BIOS_THREADS];
    uint8_t reported[3][256];
} K;

BiosConf bios_conf = {4, 16, 0x801FFF00u};
void (*bios_tty)(const char *);
void (*bios_log)(const char *);

void kernel_say(const char *format, ...)
{
    char line[200];
    va_list list;
    if (!bios_log) return;
    va_start(list, format);
    vsnprintf(line, sizeof line, format, list);
    va_end(list);
    bios_log(line);
}

void kernel_call(uint32_t fn)
{
    uint32_t sp = R.r[29];
    R.r[29] = sp - 0x18; /* the called function may write its arguments to the stack */
    if (!bios_dispatch_kernel(fn)) psx_call(fn);
    R.r[29] = sp;
}

/* ---- events ---- */

static uint32_t event_count(void) { return psx_r32(EVCB_PTR + 4) / EVCB_SIZE; }
static uint32_t event_block(uint32_t n) { return psx_r32(EVCB_PTR) + n * EVCB_SIZE; }

static uint32_t event_of(uint32_t handle) /* 0 for a bad one */
{
    uint32_t n = handle & 0xFFFF;
    return handle >> 24 == 0xF1 && n < event_count() ? event_block(n) : 0;
}

enum { EV_CLASS = 0, EV_STATUS = 4, EV_SPEC = 8, EV_MODE = 12, EV_FUNC = 16 };
enum { EV_DISABLED = 0x1000, EV_BUSY = 0x2000, EV_READY = 0x4000, EV_CALL = 0x1000, EV_MARK = 0x2000 };

static int event_is(uint32_t e, uint32_t status, uint32_t class, uint32_t spec)
{
    return psx_r32(e + EV_STATUS) == status && psx_r32(e + EV_CLASS) == class && psx_r32(e + EV_SPEC) == spec;
}

void deliver_event(uint32_t class, uint32_t spec)
{
    for (uint32_t n = 0; n < event_count(); n++) {
        uint32_t e = event_block(n), mode = psx_r32(e + EV_MODE), fn = psx_r32(e + EV_FUNC);
        if (!event_is(e, EV_BUSY, class, spec)) continue;
        if (mode == EV_MARK) psx_w32(e + EV_STATUS, EV_READY);
        else if (mode == EV_CALL && fn) kernel_call(fn);
    }
}

void undeliver_event(uint32_t class, uint32_t spec)
{
    for (uint32_t n = 0; n < event_count(); n++) {
        uint32_t e = event_block(n);
        if (event_is(e, EV_READY, class, spec) && psx_r32(e + EV_MODE) == EV_MARK) psx_w32(e + EV_STATUS, EV_BUSY);
    }
}

static uint32_t delivery_cost(void)
{
    uint32_t open = 0, table = psx_r32(EVCB_PTR), size = psx_r32(EVCB_PTR + 4);
    for (uint32_t at = 0; at < size; at += EVCB_SIZE) open += psx_r32(table + at + EV_STATUS) != 0;
    return DELIVER_CYCLES + OPEN_EVENT_CYCLES * open;
}

static uint32_t b_deliver(void) { return deliver_event(ARG0, ARG1), 0; }
static uint32_t b_undeliver(void) { return undeliver_event(ARG0, ARG1), 0; }

static uint32_t free_event(void)
{
    for (uint32_t n = 0; n < event_count(); n++)
        if (!psx_r32(event_block(n) + EV_STATUS)) return n;
    return FAILED;
}

static uint32_t open_event(uint32_t class, uint32_t spec, uint32_t mode, uint32_t fn)
{
    uint32_t n = free_event(), e = event_block(n);
    if (n == FAILED) return FAILED;
    psx_w32(e + EV_CLASS, class);
    psx_w32(e + EV_STATUS, EV_DISABLED);
    psx_w32(e + EV_SPEC, spec);
    psx_w32(e + EV_MODE, mode);
    psx_w32(e + EV_FUNC, fn);
    return 0xF1000000u | n;
}
static uint32_t b_open_event(void) { return open_event(ARG0, ARG1, ARG2, ARG3); }

/* Close, enable and disable always return 1. An unused block stays unused. */
static uint32_t set_event(uint32_t handle, uint32_t status)
{
    uint32_t e = event_of(handle);
    if (e && psx_r32(e + EV_STATUS)) psx_w32(e + EV_STATUS, status);
    return 1;
}
static uint32_t b_close_event(void) { return set_event(ARG0, 0); }
static uint32_t b_enable_event(void) { return set_event(ARG0, EV_BUSY); }
static uint32_t b_disable_event(void) { return set_event(ARG0, EV_DISABLED); }

static uint32_t b_test_event(void)
{
    uint32_t e = event_of(ARG0);
    if (!e || psx_r32(e + EV_STATUS) != EV_READY) return 0;
    psx_w32(e + EV_STATUS, EV_BUSY);
    return 1;
}

static uint32_t b_wait_event(void)
{
    uint32_t handle = ARG0, e = event_of(handle);
    while (e && psx_r32(e + EV_STATUS) == EV_BUSY) { /* an interrupt, or another thread, makes it ready */
        R.cycles += 64;
        PSX_POLL();
    }
    ARG0 = handle;
    return b_test_event();
}

/* ---- threads: registers in the thread blocks, C stacks by bios_thread_switch ---- */

enum { TH_STATUS = 0, TH_REG = 8, TH_EPC = 0x88, TH_HI = 0x8C, TH_LO = 0x90, TH_SR = 0x94, TH_CAUSE = 0x98 };
enum { TH_FREE = 0x1000, TH_USED = 0x4000 };

static uint32_t thread_count(void)
{
    uint32_t n = psx_r32(TCB_PTR + 4) / TCB_SIZE;
    return n < BIOS_THREADS ? n : BIOS_THREADS;
}
static uint32_t thread_block(uint32_t n) { return psx_r32(TCB_PTR) + n * TCB_SIZE; }
static uint32_t thread_number(uint32_t block) { return (PSX_PHYS(block) - PSX_PHYS(psx_r32(TCB_PTR))) / TCB_SIZE; }

/* What an exception does to the interrupt-enable bits of SR, and what RFE does. */
static uint32_t push(uint32_t sr) { return (sr & ~0x3Fu) | (sr << 2 & 0x3F); }
static uint32_t pop(uint32_t sr) { return (sr & ~0xFu) | (sr >> 2 & 0xF); }

static void save_registers(int n, const uint32_t *reg, uint32_t hi, uint32_t lo, uint32_t epc)
{
    uint32_t t = thread_block((uint32_t)n);
    for (uint32_t i = 1; i < 32; i++) psx_w32(t + TH_REG + i * 4, reg[i]);
    psx_w32(t + TH_EPC, epc), psx_w32(t + TH_HI, hi), psx_w32(t + TH_LO, lo);
}

static void load_registers(int n)
{
    uint32_t t = thread_block((uint32_t)n);
    for (uint32_t i = 1; i < 32; i++)
        if (i != 26) R.r[i] = psx_r32(t + TH_REG + i * 4);
    R.hi = psx_r32(t + TH_HI), R.lo = psx_r32(t + TH_LO);
}

static void thread_main(int n);

static void switch_to(int to)
{
    int from = K.thread, flag = cpu_in_exception(), fresh = K.fresh[to];
    K.fresh[from] = K.fresh[to] = 0; /* from has a context now, even if it was closed and opened again meanwhile */
    K.thread = to;
    psx_w32(psx_r32(PCB_PTR), thread_block((uint32_t)to));
    bios_thread_switch(from, to, fresh, thread_main);
    cpu_set_in_exception(flag); /* back again; the one who switched has set K.thread */
}

static void thread_main(int n)
{
    uint32_t t = thread_block((uint32_t)n);
    K.frame[n] = NULL;
    cpu_set_in_exception(0);
    load_registers(n);
    cop0_write(12, pop(psx_r32(t + TH_SR)));
    psx_call(psx_r32(t + TH_EPC));
    kernel_say("kernel: thread %d has returned, which crashes a console", n);
    psx_w32(t + TH_STATUS, TH_FREE);
    for (;;) switch_to(n ? 0 : 1); /* a C stack cannot end */
}

static int can_run(uint32_t n)
{
    if (n < thread_count() && K.alive[n]) return 1;
    kernel_say("kernel: change to thread %u, which was never opened", n);
    return 0;
}

static void change_thread(uint32_t to)
{
    int me = K.thread;
    if ((int)to == me || !can_run(to)) return;
    R.r[2] = 1; /* for the return */
    save_registers(me, R.r, R.hi, R.lo, R.r[31]);
    psx_w32(thread_block((uint32_t)me) + TH_SR, push(cop0_read(12)));
    if (K.frame[me]) K.frame[me]->reused = 1;
    switch_to((int)to);
    load_registers(me);
    cop0_write(12, pop(psx_r32(thread_block((uint32_t)me) + TH_SR)));
}

static uint32_t b_change_thread(void) { return change_thread(ARG0 & 0xFFFF), 1; }

static uint32_t free_thread(void)
{
    for (uint32_t n = 0; n < thread_count(); n++)
        if (psx_r32(thread_block(n) + TH_STATUS) == TH_FREE) return n;
    return FAILED;
}

static uint32_t b_open_thread(void)
{
    uint32_t n = free_thread(), t = thread_block(n);
    if (n == FAILED) return FAILED;
    psx_w32(t + TH_STATUS, TH_USED);
    psx_w32(t + 4, 0x1000);
    psx_w32(t + TH_EPC, ARG0);
    psx_w32(t + TH_REG + 29 * 4, ARG1);
    psx_w32(t + TH_REG + 30 * 4, ARG1);
    psx_w32(t + TH_REG + 28 * 4, ARG2);
    K.alive[n] = K.fresh[n] = 1;
    return 0xFF000000u | n;
}

static uint32_t b_close_thread(void)
{
    uint32_t n = ARG0 & 0xFFFF;
    if (n < thread_count()) psx_w32(thread_block(n) + TH_STATUS, TH_FREE);
    return 1;
}

/* ---- exceptions ---- */

void psx_syscall_hle(uint32_t pc)
{
    uint32_t sr = cop0_read(12);
    (void)pc;
    R.cycles += SYSCALL_CYCLES;
    switch (ARG0) {
    case 0: break;
    case 1:
        R.r[2] = (sr & IE_NOW) && (sr & IM_HARDWARE);
        cop0_write(12, sr & ~(IE_NOW | IM_HARDWARE));
        break;
    case 2: cop0_write(12, sr | IE_NOW | IM_HARDWARE); break;
    case 3: change_thread(thread_number(ARG1)); break;
    default: deliver_event(0xF0000010u, 0x4000);
    }
}

static uint32_t chain(uint32_t priority) { return psx_r32(EXCB_PTR) + (priority & 3) * EXCB_SIZE; }

uint32_t enqueue(uint32_t priority, uint32_t element)
{
    psx_w32(element, psx_r32(chain(priority)));
    psx_w32(chain(priority), element);
    return 0;
}

uint32_t dequeue(uint32_t priority, uint32_t element)
{
    uint32_t link = chain(priority);
    for (int i = 0; i < CHAIN_LIMIT && psx_r32(link); i++, link = psx_r32(link)) {
        if (PSX_PHYS(psx_r32(link)) != PSX_PHYS(element)) continue;
        psx_w32(link, psx_r32(element)); /* the element keeps its own pointer, the walk may be standing on it */
        return element;
    }
    return 0;
}
static uint32_t c_enqueue(void) { return enqueue(ARG0, ARG1); }
static uint32_t c_dequeue(void) { return dequeue(ARG0, ARG1); }

static void run_chain(uint32_t priority)
{
    uint32_t e = psx_r32(chain(priority));
    for (int i = 0; e; i++) {
        uint32_t next = psx_r32(e), second = psx_r32(e + 4), first = psx_r32(e + 8);
        if (i == CHAIN_LIMIT) {
            kernel_say("kernel: interrupt chain %u is a loop", priority);
            return;
        }
        if (PSX_PHYS(first) >= 0x10000) R.cycles += GAME_ELEMENT_CYCLES;
        if (first) {
            kernel_call(first);
            ARG0 = R.r[2];
            if (ARG0 && second) kernel_call(second);
        }
        e = next;
    }
}

static uint32_t exception_stack(void)
{
    uint32_t top = K.thread ? 0x9000u + 0x1000u * (uint32_t)((K.thread - 1) % 3 + 1) : STACK_TOP;
    return top - 4;
}

/* The exit structure has the layout of setjmp's buffer: ra, sp, fp, s0-s7, gp. */
static void load_buffer(uint32_t b)
{
    R.r[31] = psx_r32(b), R.r[29] = psx_r32(b + 4), R.r[30] = psx_r32(b + 8), R.r[28] = psx_r32(b + 0x2C);
    for (uint32_t i = 0; i < 8; i++) R.r[16 + i] = psx_r32(b + 0xC + i * 4);
}

void bios_exception(void)
{
    Frame f;
    const int me = K.thread, flag = cpu_in_exception();
    const uint32_t t = thread_block((uint32_t)me);
    memcpy(f.reg, R.r, sizeof f.reg);
    f.hi = R.hi, f.lo = R.lo, f.epc = cop0_read(14), f.sr = cop0_read(12), f.cause = cop0_read(13);
    f.outer = K.frame[me], f.reused = 0;
    save_registers(me, f.reg, f.hi, f.lo, f.epc);
    psx_w32(t + TH_SR, f.sr), psx_w32(t + TH_CAUSE, f.cause);
    K.frame[me] = &f;
    cpu_set_in_exception(1);
    if (!_setjmp(f.out)) {
        R.r[29] = exception_stack() - 0x10;
        R.cycles += INTERRUPT_ENTRY;
        for (uint32_t priority = 0; priority < 4; priority++) run_chain(priority);
        if (PSX_PHYS(psx_r32(K.hook)) != B_CODE + 0x17 * 16) { /* the default exit would only come back here */
            load_buffer(K.hook);
            R.r[2] = 1;
            psx_call(R.r[31]);
        }
    }
    R.cycles += INTERRUPT_EXIT;
    K.frame[me] = f.outer;
    if (f.reused) {
        save_registers(me, f.reg, f.hi, f.lo, f.epc);
        psx_w32(t + TH_SR, f.sr);
    }
    /* A handler may have made another thread the current one: this one then sleeps here. */
    uint32_t next = thread_number(psx_r32(psx_r32(PCB_PTR)));
    if ((int)next != me && can_run(next)) switch_to((int)next);
    psx_w32(psx_r32(PCB_PTR), t);
    load_registers(me);
    cop0_write(12, psx_r32(t + TH_SR));
    cpu_set_in_exception(flag);
}

static uint32_t b_return_from_exception(void)
{
    uint32_t next = thread_number(psx_r32(psx_r32(PCB_PTR)));
    if (K.frame[K.thread]) _longjmp(K.frame[K.thread]->out, 1);
    /* Outside of an interrupt: only a change of the thread makes sense. */
    if ((int)next != K.thread && can_run(next)) {
        int me = K.thread;
        switch_to((int)next);
        load_registers(me);
        cop0_write(12, pop(psx_r32(thread_block((uint32_t)me) + TH_SR)));
    } else kernel_say("kernel: B0:17 (ReturnFromException) outside of an exception");
    return R.r[2];
}

static uint32_t b_default_exit(void)
{
    for (uint32_t i = 0; i < 0x30; i += 4) psx_w32(EXIT_BUFFER + i, 0);
    psx_w32(EXIT_BUFFER, B_CODE + 0x17 * 16);
    psx_w32(EXIT_BUFFER + 4, STACK_TOP - 4);
    return K.hook = EXIT_BUFFER;
}
static uint32_t b_set_exit(void) { return K.hook = ARG0; }

/* ---- the default handlers: a check, and if it says yes the work ---- */

static uint32_t no(void) { return 0; }

static uint32_t requested(int irq) { return (psx_io_r32(I_STAT) & IRQ_HANDLERS_MASK) >> irq & 1; }

static uint32_t counter_irq(int counter, int irq)
{
    R.cycles += delivery_cost();
    deliver_event(0xF2000000u + (uint32_t)counter, 2);
    if (K.timer_ack[counter]) {
        irq_ack(irq);
        b_return_from_exception();
    }
    return 0;
}
static uint32_t pads_check(void) { return R.cycles += PADS_CHECK_CYCLES, pad_irq_check(); }
static uint32_t pads_irq(void) { return R.cycles += PADS_CYCLES, pad_irq(); }
static uint32_t vblank_check(void) { return requested(0); }
static uint32_t vblank_irq(void) { return counter_irq(3, 0); }
static uint32_t timer0_check(void) { return requested(4); }
static uint32_t timer0_irq(void) { return counter_irq(0, 4); }
static uint32_t timer1_check(void) { return requested(5); }
static uint32_t timer1_irq(void) { return counter_irq(1, 5); }
static uint32_t timer2_check(void) { return requested(6); }
static uint32_t timer2_irq(void) { return counter_irq(2, 6); }

/* The kernel's own reads finish at once, so an interrupt of the drive belongs to no command of the kernel. */
static uint32_t cd_check(void) { return requested(2); }
static uint32_t cd_irq(void)
{
    static const uint16_t specs[8] = {0, 0x20, 0x20, 0x20, 0x80, 0x8000, 0, 0};
    uint32_t bank = psx_io_r8(0x1F801800u) & 3, type;
    psx_io_w8(0x1F801800u, 1);
    type = psx_io_r8(0x1F801803u) & 7;
    if (type) psx_io_w8(0x1F801803u, 7);
    psx_io_w8(0x1F801800u, bank);
    if (specs[type]) deliver_event(0xF0000003u, specs[type]);
    if (K.cd_return[0]) {
        irq_ack(2);
        b_return_from_exception();
    }
    return 0;
}

static uint32_t cd_dma_check(void) { return requested(3) && psx_io_r32(0x1F8010F4u) >> 27 & 1; }
static uint32_t cd_dma_irq(void)
{
    psx_io_w32(0x1F8010F4u, (psx_io_r32(0x1F8010F4u) & 0x00FFFFFFu) | 1u << 27);
    deliver_event(0xF0000003u, 0x10);
    if (K.cd_return[1]) {
        irq_ack(3);
        b_return_from_exception();
    }
    return 0;
}

static uint32_t default_irq(void)
{
    R.cycles += delivery_cost() - DELIVER_CYCLES;
    static const uint8_t classes[11] = {1, 2, 3, 4, 5, 6, 6, 8, 0xB, 9, 0xA};
    for (int irq = 0; irq < 11; irq++) {
        if (!requested(irq)) continue;
        deliver_event(0xF0000000u + classes[irq], 0x1000);
        if (K.auto_ack[irq]) irq_ack(irq);
    }
    return 0;
}

static const KernelFn chain_functions[ELEMENT_COUNT][2] = {
    [CD_DMA] = {cd_dma_check, cd_dma_irq}, [CD_IO] = {cd_check, cd_irq}, [SYSCALL] = {no, no},
    [VBLANK] = {vblank_check, vblank_irq}, [TIMER2] = {timer2_check, timer2_irq}, [TIMER1] = {timer1_check, timer1_irq},
    [TIMER0] = {timer0_check, timer0_irq}, [PAD_CARD] = {pads_check, pads_irq}, [DEFAULT] = {default_irq, no},
};

/* Twice in a chain would make it a loop, so an element is taken out first. */
static void put(uint32_t priority, uint32_t element)
{
    dequeue(priority, ELEMENTS + element * 16);
    enqueue(priority, ELEMENTS + element * 16);
}

static uint32_t c_counter_handlers(void)
{
    uint32_t priority = ARG0;
    psx_io_w32(I_MASK, psx_io_r32(I_MASK) & ~0x71u);
    for (uint32_t n = 0; n < 3; n++) {
        psx_io_w16(0x1F801104u + n * 16, 0), psx_io_w16(0x1F801108u + n * 16, 0);
        K.timer_ack[n] = 1;
    }
    K.timer_ack[3] = VBLANK_ACK_AT_BOOT;
    put(priority, TIMER0), put(priority, TIMER1), put(priority, TIMER2), put(priority, VBLANK);
    return 0;
}
static uint32_t c_syscall_handler(void) { return put(ARG0, SYSCALL), 0; }
static uint32_t c_default_handler(void)
{
    memset(K.auto_ack, 0, sizeof K.auto_ack);
    return put(ARG0, DEFAULT), 0;
}

void set_vblank_ack(int on) { K.timer_ack[3] = (uint32_t)on; }
static uint32_t c_counter_ack(void)
{
    uint32_t *flag = &K.timer_ack[ARG0 & 3], old = *flag;
    *flag = ARG1;
    return old;
}
static uint32_t c_auto_ack(void)
{
    if (ARG0 < 11) K.auto_ack[ARG0] = ARG1 != 0;
    return 0;
}

/* ---- the CD drive's part of the kernel ---- */

static uint32_t cd_enqueue(void) { return put(0, CD_IO), put(0, CD_DMA), 0; }
static uint32_t cd_dequeue(void) { return dequeue(0, ELEMENTS + CD_DMA * 16), dequeue(0, ELEMENTS + CD_IO * 16), 0; }

static void cd_events(void)
{
    static const uint16_t specs[5] = {0x10, 0x20, 0x40, 0x80, 0x8000};
    for (int i = 0; i < 5; i++) {
        set_event(K.cd_event[i], 0);
        K.cd_event[i] = open_event(0xF0000003u, specs[i], EV_MARK, 0);
        set_event(K.cd_event[i], EV_BUSY);
    }
}

static uint32_t a_cd_init(void)
{
    cd_events(), cd_enqueue();
    cop0_write(12, cop0_read(12) | IE_NOW | IM_HARDWARE);
    return 1;
}

static uint32_t a_cd_remove(void) /* leaves interrupts off, as documented */
{
    cop0_write(12, cop0_read(12) & ~(IE_NOW | IM_HARDWARE));
    for (int i = 0; i < 5; i++) set_event(K.cd_event[i], 0), K.cd_event[i] = 0;
    return cd_dequeue(), 1;
}

static uint32_t a_cd_return(void)
{
    uint32_t *flag = &K.cd_return[ARG0 & 1], old = *flag;
    *flag = ARG1;
    return old;
}

/* ---- root counters, GPU, the rest ---- */

static uint32_t b_init_timer(void)
{
    uint32_t t = ARG0 & 0xFFFF, port = 0x1F801100u + t * 16;
    if (t > 2) return 0;
    psx_io_w16(port + 4, 0);
    psx_io_w16(port + 8, ARG1 & 0xFFFF);
    psx_io_w16(port + 4, (ARG2 & 0x10 ? 0x49u : 0x48u) | (ARG2 & 1 ? 0 : 0x100u) | (ARG2 & 0x1000 ? 0x10u : 0));
    return 1;
}
static uint32_t b_get_timer(void)
{
    uint32_t t = ARG0 & 0xFFFF;
    return t < 3 ? psx_io_r16(0x1F801100u + t * 16) & 0xFFFF : 0;
}
static uint32_t timer_bit(void) { return (ARG0 & 0xFFFF) < 3 ? 0x10u << (ARG0 & 0xFFFF) : (ARG0 & 0xFFFF) == 3; }
static uint32_t b_timer_on(void) { return psx_io_w32(I_MASK, psx_io_r32(I_MASK) | timer_bit()), (ARG0 & 0xFFFF) < 3; }
static uint32_t b_timer_off(void) { return psx_io_w32(I_MASK, psx_io_r32(I_MASK) & ~timer_bit()), 1; }
static uint32_t b_restart_timer(void)
{
    if ((ARG0 & 0xFFFF) > 2) return 0;
    psx_io_w16(0x1F801100u + (ARG0 & 0xFFFF) * 16, 0);
    return 1;
}

#define GP0 0x1F801810u
#define GP1 0x1F801814u

static int wait_until(uint32_t port, uint32_t bit, uint32_t level)
{
    for (int i = 0; i < 0x40000; i++) { /* about eight frames; a console takes many seconds */
        if ((psx_io_r32(port) >> bit & 1) == level) return 1;
        R.cycles += 32;
        PSX_POLL();
    }
    kernel_say("kernel: the GPU does not become ready");
    return 0;
}

static uint32_t a_gpu_sync(void)
{
    if (!(psx_io_r32(GP1) >> 29 & 3)) return wait_until(GP1, 28, 1) ? 0 : FAILED;
    if (!wait_until(0x1F8010A8u, 24, 0) || !wait_until(GP1, 28, 1)) return FAILED;
    psx_io_w32(GP1, 0x04000000u);
    return 0;
}
static uint32_t a_gpu_command(void) { return psx_io_w32(GP1, ARG0), R.r[2]; }
static uint32_t a_gpu_word(void)
{
    uint32_t word = ARG0, result = a_gpu_sync();
    psx_io_w32(GP0, word);
    return result;
}
static uint32_t a_gpu_words(void)
{
    a_gpu_sync();
    for (int32_t i = 0; i < (int32_t)ARG1; i++) psx_io_w32(GP0, psx_r32(ARG0 + (uint32_t)i * 4));
    return 0;
}
static uint32_t a_gpu_status(void) { return psx_io_r32(GP1); }

static uint32_t a_setjmp(void)
{
    uint32_t b = ARG0;
    psx_w32(b, R.r[31]), psx_w32(b + 4, R.r[29]), psx_w32(b + 8, R.r[30]), psx_w32(b + 0x2C, R.r[28]);
    for (uint32_t i = 0; i < 8; i++) psx_w32(b + 0xC + i * 4, R.r[16 + i]);
    return 0;
}

/* The game goes on at the buffer's address, on top of the present C stack: right for code that ends in B0:17 or never
 * returns, as in an interrupt. */
static uint32_t a_longjmp(void)
{
    uint32_t value = ARG1;
    load_buffer(ARG0);
    R.r[2] = value;
    psx_call(R.r[31]);
    kernel_say("kernel: the code after A0:14 (longjmp) has returned");
    return R.r[2];
}

static uint32_t c_ioabort(void)
{
    uint32_t second = ARG1;
    tty_guest(ARG0), tty_guest(second);
    kernel_say("kernel: C0:19 (_ioabort): a console would leave the game's code here");
    return 0;
}

/* A game that ends itself. The function in A0's table comes last, so that a game which has replaced it goes on. */
static uint32_t b_exit(void)
{
    uint32_t code = ARG0;
    files_close_all();
    ARG0 = code;
    kernel_call(psx_r32(A_TABLE + 0x3A * 4));
    return R.r[2];
}
static uint32_t a_hang(void)
{
    kernel_say("kernel: the game has ended itself (code %d, from %08X)", (int)ARG0, R.r[31]);
    while (EXIT_HANGS) {
        R.cycles += 64;
        PSX_POLL();
    }
    return 0;
}

static uint32_t b_alloc(void) { return heap_alloc(&K.memory, ARG0); }
static uint32_t b_free(void) { return heap_free(ARG0), 0; }
static uint32_t c_init_memory(void) { return heap_init(&K.memory, ARG0, ARG1), 0; }
static uint32_t b_c0_table(void) { return C_TABLE; }
static uint32_t b_b0_table(void) { return B_TABLE; }

static uint32_t a_get_conf(void)
{
    psx_w32(ARG0, psx_r32(CONF + 4)), psx_w32(ARG1, psx_r32(CONF)), psx_w32(ARG2, psx_r32(CONF + 8));
    return R.r[2];
}

static uint32_t a_set_memory(void)
{
    if (ARG0 == 2 || ARG0 == 8) psx_w32(0x60, ARG0);
    return 0;
}

static uint32_t c_vectors(void) /* the words that the documentation gives for the "garbage" at address 0 */
{
    static const uint32_t code[4] = {0x3C1A0000u, 0x275A0000u | HANDLER, 0x03400008u, 0};
    for (uint32_t i = 0; i < 4; i++) psx_w32(0x80 + i * 4, code[i]), psx_w32(i * 4, code[i]);
    return 0;
}

static uint32_t a_vectors(void)
{
    for (uint32_t set = 0; set < 3; set++) {
        uint32_t at = 0xA0 + set * 16;
        psx_w32(at, 0x3C080000u), psx_w32(at + 4, 0x25080000u | (0x500 + set * 16)); /* jr 5x0h; never run here */
        psx_w32(at + 8, 0x01000008u), psx_w32(at + 12, 0);
    }
    return 0;
}

static uint32_t c_adjust_a0(void)
{
    for (uint32_t n = 0; n < 10; n++) psx_w32(A_TABLE + n * 4, psx_r32(B_TABLE + (0x32 + n) * 4));
    for (uint32_t n = 0; n < 4; n++) psx_w32(A_TABLE + (0x3B + n) * 4, psx_r32(B_TABLE + (0x3C + n) * 4));
    return 0;
}

static uint32_t no_character(void) { return FAILED; } /* there is no character set without the BIOS image */

/* ---- the tables ---- */

static uint32_t a_set_conf(void);

static const KernelFn a_functions[A_COUNT] = {
    [0x00] = file_open, file_seek, file_read, file_write, file_close,
    [0x06] = b_exit, file_isatty, file_getc, file_putc,
    [0x13] = a_setjmp, a_longjmp,
    [0x3A] = a_hang, [0x41] = exe_header, exe_load, exe_run, no /* FlushCache */, a_vectors,
    [0x48] = a_gpu_command, a_gpu_word, a_gpu_words, [0x4D] = a_gpu_status, a_gpu_sync,
    [0x54] = a_cd_init, card_bu_init, a_cd_remove, no, no, no, no,
    [0x5B] = no, no, tty_in_out, no, cd_open, cd_read, no,
    [0x65] = card_open, card_read, card_write, no, card_first, card_next, card_erase, card_undelete, card_format,
             card_rename, card_clear_error,
    [0x70] = card_bu_init, a_cd_init, a_cd_remove,
    [0x9C] = a_set_conf, a_get_conf, a_cd_return, a_set_memory,
    [0xA2] = cd_enqueue, cd_dequeue,
    [0xAB] = card_info, card_load, card_auto, [0xAF] = card_write_test,
};

static const KernelFn b_functions[B_COUNT] = {
    [0x00] = b_alloc, b_free, b_init_timer, b_get_timer, b_timer_on, b_timer_off, b_restart_timer,
    [0x07] = b_deliver, b_open_event, b_close_event, b_wait_event, b_test_event, b_enable_event, b_disable_event,
    [0x0E] = b_open_thread, b_close_thread, b_change_thread,
    [0x12] = pad_init, pad_start, pad_stop, pad_init_simple, pad_simple,
    [0x17] = b_return_from_exception, b_default_exit, b_set_exit,
    [0x20] = b_undeliver,
    [0x32] = file_open, file_seek, file_read, file_write, file_close, [0x38] = b_exit, file_isatty, file_getc, file_putc,
    [0x41] = file_format, file_first, file_next, file_rename, file_erase, file_undelete, device_add, device_delete,
    [0x4A] = cards_enable, cards_start, pad_stop, card_info_low, card_write_sector, card_read_sector, card_new, no_character,
    [0x53] = no_character, file_errno, file_error, b_c0_table, b_b0_table, card_channel, file_test_device,
    [0x5B] = pad_change_ack, card_status, card_status,
};

static const KernelFn c_functions[C_COUNT] = {
    c_counter_handlers, c_syscall_handler, c_enqueue, c_dequeue, free_event, free_thread, [0x07] = c_vectors, c_init_memory,
    [0x0A] = c_counter_ack, [0x0C] = c_default_handler, c_auto_ack, no, no, no, no, [0x14] = no,
    [0x19] = c_ioabort, card_set_find_mode, [0x1C] = c_adjust_a0, card_get_find_mode,
};

typedef struct Set { uint32_t table, code, count; const KernelFn *fn; } Set;
static const Set sets[3] = {
    {A_TABLE, A_CODE, A_COUNT, a_functions}, {B_TABLE, B_CODE, B_COUNT, b_functions}, {C_TABLE, C_CODE, C_COUNT, c_functions},
};

static uint32_t code_of(uint32_t set, uint32_t n)
{
    if (set == 1 && n == 0x5B) return PAD_CODE;
    if (set == 2 && n == 0x06) return HANDLER;
    return sets[set].code + n * 16;
}

/* CPU cycles that a call takes, beyond what its own waiting adds. Not documented: the earlier ports' numbers, which their
 * games ran well with; strings and copies are counted as short ones. */
static uint32_t cost(uint32_t set, uint32_t n)
{
    static const struct { uint8_t set, n; uint16_t cycles; } list[] = {
        {0, 0x33, 62}, {0, 0x39, 50}, {0, 0x44, 1022}, {0, 0x49, 90}, {0, 0x70, 682}, {0, 0x72, 162},
        {1, 0x09, 42}, {1, 0x0A, 52}, {1, 0x0B, 52}, {1, 0x0C, 52}, {1, 0x0D, 52}, {1, 0x19, 28}, {1, 0x35, 0} /* the device counts */,
        {1, 0x4A, 1158}, {1, 0x4B, 464}, {1, 0x5B, 34}, {2, 0x02, 40}, {2, 0x03, 46}, {2, 0x0A, 38}};
    if (set == 0 && n == 0x33 && R.r[2]) return 142;
    if (set == 1 && n == 0x07) return 2 + delivery_cost();
    if (set == 1 && n == 0x08) return 148 + 16 * (R.r[2] & 0xFF); /* looks for a free block */
    for (unsigned i = 0; i < sizeof list / sizeof *list; i++)
        if (list[i].set == set && list[i].n == n) return list[i].cycles;
    return 22;
}

static void run_function(uint32_t set, uint32_t n)
{
    KernelFn fn = n < sets[set].count ? sets[set].fn[n] : NULL;
    if (!fn && set == 0 && n >= 0x0A && n < 0x40) fn = string_functions[n];
    if (!fn && set == 1 && n >= 0x3C && n < 0x40) fn = string_functions[n - 1];
    if (!fn && !K.reported[set][n & 0xFF]) {
        K.reported[set][n & 0xFF] = 1;
        kernel_say("kernel: %c0:%02X is not provided (from %08X)", 'A' + (int)set, n, R.r[31]);
    }
    R.r[2] = fn ? fn() : 0;
    R.cycles += cost(set, n);
}

int bios_dispatch_kernel(uint32_t addr)
{
    uint32_t p = PSX_PHYS(addr);
    if (p >= 0x10000 || addr >= 0xC0000000u) return 0;
    if (PSX_IS_BIOS_VECTOR(p)) return psx_bios_call(p), 1;
    if (p == 0x500 || p == 0x510 || p == 0x520) return psx_bios_call(p - 0x460), 1;
    switch (p) {
    case PAD_CODE: return run_function(1, 0x5B), 1;
    case PAD_CODE + 0x7A0: return R.r[2] = pad_set_output(), 1; /* documented distances from B0:5B */
    case PAD_CODE + 0x884: return R.r[2] = pad_enable(), 1;
    case PAD_CODE + 0x894: return R.r[2] = pad_disable(), 1;
    }
    if (p & 15) return 0;
    if (p >= CHAIN_CODE && p < CHAIN_CODE + ELEMENT_COUNT * 32) {
        R.r[2] = chain_functions[(p - CHAIN_CODE) / 32][p >> 4 & 1]();
        return 1;
    }
    for (uint32_t set = 0; set < 3; set++)
        if (p >= sets[set].code && p < sets[set].code + sets[set].count * 16)
            return run_function(set, (p - sets[set].code) / 16), 1;
    return 0;
}

void psx_bios_call(uint32_t vector)
{
    uint32_t set = (PSX_PHYS(vector) >> 4) - 10, n = R.r[9];
    if (set > 2) return;
    if (set == 2 && n >= 0x80) set = 1, n -= 0x80; /* the B table follows the C table */
    if (n >= sets[set].count) {
        run_function(set, n);
        return;
    }
    uint32_t entry = psx_r32(sets[set].table + n * 4); /* the game may have put its own function there */
    if (!bios_dispatch_kernel(entry)) psx_call(entry);
}

/* ---- start ---- */

static uint32_t allocate(uint32_t pointer, uint32_t size)
{
    uint32_t block = heap_alloc(&K.memory, size);
    psx_w32(pointer, block), psx_w32(pointer + 4, size);
    for (uint32_t i = 0; i < size; i += 4) psx_w32(block + i, 0);
    return block;
}

static void control_blocks(uint32_t threads, uint32_t events, uint32_t stack)
{
    psx_w32(CONF, threads), psx_w32(CONF + 4, events), psx_w32(CONF + 8, stack);
    heap_init(&K.memory, KERNEL_MEMORY, 0x2000);
    allocate(EXCB_PTR, 4 * EXCB_SIZE);
    allocate(EVCB_PTR, events * EVCB_SIZE);
    allocate(PCB_PTR, 4);
    allocate(TCB_PTR, threads * TCB_SIZE);
    memset(K.alive, 0, sizeof K.alive);
    for (uint32_t n = 0; n < threads; n++) {
        psx_w32(thread_block(n) + TH_STATUS, (int)n == K.thread ? TH_USED : TH_FREE);
        psx_w32(thread_block(n) + TH_SR, NEW_THREAD_SR);
    }
    K.alive[K.thread] = 1;
    psx_w32(psx_r32(PCB_PTR), thread_block((uint32_t)K.thread));

    uint32_t priority = ARG0;
    ARG0 = 0, c_syscall_handler();
    ARG0 = 1, c_counter_handlers();
    ARG0 = 3, c_default_handler();
    ARG0 = priority;
    cd_enqueue(), cd_events();
}

static uint32_t a_set_conf(void) /* keeps the thread that calls, under its number */
{
    uint32_t events = ARG0, threads = ARG1;
    if (threads <= (uint32_t)K.thread || threads > BIOS_THREADS || events * EVCB_SIZE + threads * TCB_SIZE > 0x1F00) {
        kernel_say("kernel: A0:9C (SetConf) with %u events and %u threads", events, threads);
        return 0;
    }
    control_blocks(threads, events, ARG2);
    return 0;
}

void bios_init(void)
{
    memset(&K, 0, sizeof K);
    memset(psx_ram, 0, 0x10000);
    psx_w32(0x60, 2), psx_w32(0x68, 0xFF);
    a_vectors(), c_vectors();
    psx_w32(0, 3); /* what is left there after the console's start; some games read it */
    for (uint32_t set = 0; set < 3; set++)
        for (uint32_t n = 0; n < sets[set].count; n++) {
            uint32_t code = code_of(set, n);
            psx_w32(sets[set].table + n * 4, code);
            if (code == HANDLER || code == PAD_CODE) continue;
            psx_w32(code, 0x240A00A0u + set * 16), psx_w32(code + 4, 0x01400008u); /* li t2,vector; jr t2 */
            psx_w32(code + 8, 0x24090000u | n);                                    /* li t1,n */
        }
    /* Some games take the address of the three values from the first two instructions of GetConf. */
    psx_w32(A_CODE + 0x9D * 16, 0x3C020000u), psx_w32(A_CODE + 0x9D * 16 + 4, 0x8C420000u | (CONF + 8));
    c_adjust_a0();
    for (uint32_t i = 0; i < ELEMENT_COUNT; i++) {
        psx_w32(ELEMENTS + i * 16 + 4, CHAIN_CODE + i * 32 + 16);
        psx_w32(ELEMENTS + i * 16 + 8, CHAIN_CODE + i * 32);
    }
    K.cd_return[0] = K.cd_return[1] = 1;
    uint32_t threads = bios_conf.threads, events = bios_conf.events;
    if (!threads || threads > BIOS_THREADS || events * EVCB_SIZE + threads * TCB_SIZE > 0x1F00) threads = 4, events = 16;
    control_blocks(threads, events, bios_conf.stack);
    b_default_exit();
    strings_init(), files_init(), cards_init(), port_init();
}
