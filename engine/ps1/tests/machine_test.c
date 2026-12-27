/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The clock, the I/O addresses, the interrupt controller and the serial port, with devices made up for the test. */
#include "../hw/irq.h"
#include "../hw/machine.h"
#include "../hw/sio1.h"
#include <stdio.h>
#include <string.h>

static int checks, faults;

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %lld (%llXh), expected %lld (%llXh)\n", line, what, (long long)got, (long long)got & 0xFFFFFFFF,
           (long long)want, (long long)want & 0xFFFFFFFF);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))

/* ---- a device that acts every period cycles, and can push another one ---- */

typedef struct Clock {
    int number;
    int64_t time, period, left; /* left: until it acts; period 0: never */
    int acts, runs;
    struct Clock *pushes; /* its count goes up when this one acts; it must be at the present then */
    int64_t pushed;
} Clock;

static PsxMachine m;
static Clock clocks[4];
static uint64_t trace;
static int64_t log_time[64];
static int log_device[64], logged, errors, changes;

static void note(uint64_t what) { trace = (trace ^ what) * 0x100000001B3u; }

static void clock_run(void *user, int64_t cycles)
{
    Clock *c = user;
    c->runs++;
    c->time += cycles;
    if (!c->period) return;
    c->left -= cycles;
    if (c->left < 0) EQ(c->left, 0); /* never past its own event */
    if (c->left > 0) return;
    c->left = c->period;
    c->acts++;
    note((uint64_t)c->time * 16 + (unsigned)c->number);
    if (logged < 64) log_time[logged] = c->time, log_device[logged++] = c->number;
    if (c->pushes) {
        psx_machine_sync(&m, c->pushes->number);
        if (c->pushes->time != c->time) EQ(c->pushes->time, c->time);
        c->pushes->pushed++;
        if (c->pushes->period) c->pushes->left = 1 + c->pushes->pushed % 50; /* and its next event moves */
    }
}
static int64_t clock_next(void *user) { const Clock *c = user; return c->period ? c->left : INT64_MAX; }

static uint32_t clock_read(void *user, uint32_t address, int size)
{
    Clock *c = user;
    (void)size;
    EQ(c->time, m.now);
    note((uint64_t)c->time << 8 | address);
    return (uint32_t)c->time;
}
static void clock_write(void *user, uint32_t address, uint32_t value, int size)
{
    Clock *c = user;
    (void)address, (void)size;
    EQ(c->time, m.now);
    c->period = c->left = value;
}

static void bus_error(void *user, uint32_t address, int size, int is_write)
{
    (void)user, (void)address, (void)size, (void)is_write;
    errors++;
}
static void changed(void *user) { (void)user, changes++; }

static PsxDevice device[4] = {{clock_run, clock_next, &clocks[0], 0}, {clock_run, clock_next, &clocks[1], 0},
                              {clock_run, clock_next, &clocks[2], 1u << 1}, {clock_run, 0, &clocks[3], 0}};
static const PsxRange clock_range[4] = {{0x1F801100, 0x1F80110F, PSX_IO_WORD, 0, clock_read, 0, clock_write, &clocks[0]},
                                        {0x1F801110, 0x1F80111F, PSX_IO_WORD, 1, clock_read, 0, clock_write, &clocks[1]},
                                        {0x1F801120, 0x1F80112F, PSX_IO_WORD, 2, clock_read, 0, clock_write, &clocks[2]},
                                        {0x1F801130, 0x1F80113F, PSX_IO_WORD, 3, clock_read, 0, clock_write, &clocks[3]}};

static void setup(int64_t a, int64_t b, int64_t c)
{
    int64_t period[4] = {a, b, c, 0};
    memset(clocks, 0, sizeof clocks);
    for (int i = 0; i < 4; i++) clocks[i].number = i, clocks[i].period = clocks[i].left = period[i];
    m.device = device, m.devices = 4, m.range = clock_range, m.ranges = 4;
    m.bus_error = bus_error, m.memory_changed = changed;
    logged = errors = changes = 0;
    trace = 1469598103934665603u;
    psx_machine_reset(&m);
}

static void clock_order(void)
{
    setup(30, 20, 60), EQ(m.next, 20);
    EQ(psx_machine_run_to(&m, 19), 20), EQ(logged, 0), EQ(m.now, 19);
    EQ(psx_machine_run_to(&m, 20), 30), EQ(logged, 1); /* the event's own cycle is included */
    EQ(psx_machine_run_to(&m, 61), 80), EQ(m.now, 61);
    static const int who[] = {1, 0, 1, 0, 1, 2};
    static const int64_t when[] = {20, 30, 40, 60, 60, 60}; /* at the same cycle in the order of the table */
    EQ(logged, 6);
    for (int i = 0; i < 6; i++) EQ(log_device[i], who[i]), EQ(log_time[i], when[i]);
    EQ(clocks[3].runs, 0), EQ(clocks[0].time, 60); /* no device runs without a reason */
    EQ(psx_machine_run_to(&m, 10), 80), EQ(m.now, 61); /* time does not go back */

    /* a device that needs another one: that one is brought to the present first, but is not run for others */
    setup(0, 0, 50), psx_machine_run_to(&m, 70), EQ(clocks[1].time, 50), EQ(clocks[0].time, 0);
    EQ(psx_machine_read(&m, 75, 0x1F801120, 4), 75), EQ(clocks[1].time, 75), EQ(clocks[0].time, 0);
    EQ(psx_machine_read(&m, 80, 0x1F801110, 4), 80), EQ(clocks[2].time, 75);
    EQ(psx_machine_read(&m, 90, 0x1F801130, 4), 90), EQ(clocks[3].time, 90);
    /* what is due at the cycle of an access happens before it; a write moves the next event */
    EQ(psx_machine_read(&m, 100, 0x1F801120, 4), 100), EQ(clocks[2].acts, 2), EQ(m.next, 150);
    psx_machine_write(&m, 110, 0x1F801100, 7, 4), EQ(m.next, 117), EQ(psx_machine_run_to(&m, 117), 124), EQ(clocks[0].acts, 1);
    psx_machine_write(&m, 118, 0x1F801100, 0, 4), EQ(m.next, 150);
    /* a device that changes another one in the middle of its run */
    setup(100, 0, 0), clocks[0].pushes = &clocks[3], psx_machine_run_to(&m, 1000), EQ(clocks[3].pushed, 10), EQ(clocks[3].time, 1000);
    setup(0, 0, 0), EQ(m.next, INT64_MAX), EQ(psx_machine_run_to(&m, INT64_C(1) << 60), INT64_MAX);
}

static uint32_t seed;
static uint32_t dice(uint32_t n) { return ((seed = seed * 1664525 + 1013904223) >> 8) % n; }

/* The same accesses at the same cycles, with the time in between cut into pieces or not. */
static uint64_t history(uint32_t first, int cuts)
{
    uint32_t cut = 99;
    int64_t at = 0;
    seed = first;
    int64_t a = 1 + dice(90), b = 1 + dice(90), c = 1 + dice(90);
    setup(a, b, c), clocks[0].pushes = &clocks[1], clocks[2].pushes = &clocks[3];
    for (int i = 0; i < 100; i++) {
        int64_t then = at + dice(200);
        while (cuts && at < then) {
            cut = cut * 69069 + 1, at += 1 + (cut >> 16) % 30;
            psx_machine_run_to(&m, at < then ? at : then);
        }
        at = then;
        uint32_t address = 0x1F801100 + dice(4) * 16;
        if (dice(3)) psx_machine_read(&m, at, address, 4);
        else if (address != 0x1F801130) psx_machine_write(&m, at, address, dice(120), 4);
        else psx_machine_run_to(&m, at);
        note((uint64_t)m.next);
    }
    return trace;
}

static void cuts(void)
{
    for (uint32_t i = 1; i <= 300; i++) {
        uint64_t whole = history(i * 104729, 0);
        EQ(history(i * 104729, 1) == whole, 1);
    }
}

/* ---- addresses ---- */

static struct { uint32_t address, value; int size; } wrote[8];
static int writes, reads;
static uint32_t bytes_read(void *user, uint32_t address, int size)
{
    (void)user, reads++;
    return size == 4 ? address * 0x10001 : size == 2 ? address & 0xFFFF : address & 0xFF;
}
static void remember(void *user, uint32_t address, uint32_t value, int size)
{
    (void)user;
    if (writes < 8) wrote[writes].address = address, wrote[writes].value = value, wrote[writes].size = size;
    writes++;
}
#define RANGE(first, last, kind) {first, last, kind, PSX_NO_DEVICE, bytes_read, bytes_read, remember, 0}
static const PsxRange ranges[] = {RANGE(0x1F801040, 0x1F80105F, PSX_IO_HALF), RANGE(0x1F801080, 0x1F8010FF, PSX_IO_RAW),
                                  RANGE(0x1F801800, 0x1F801803, PSX_IO_BUS8), RANGE(0x1F801810, 0x1F801817, PSX_IO_WORD),
                                  RANGE(0x1F801C00, 0x1F801E7F, PSX_IO_BUS16), {0x1F801820, 0x1F801827, 0, -1, 0, 0, 0, 0}};

static void put(int line, uint32_t address, int size, int count, uint32_t first_at, uint32_t first, uint32_t second_at,
                uint32_t second)
{
    writes = 0;
    psx_machine_write(&m, m.now, address, 0xAABBCCDD, size);
    equal(line, "writes", writes, count);
    if (count > 0) equal(line, "address", wrote[0].address, first_at), equal(line, "value", wrote[0].value, first);
    if (count > 1) equal(line, "address", wrote[1].address, second_at), equal(line, "value", wrote[1].value, second);
}
#define WRITES(...) put(__LINE__, __VA_ARGS__)
#define GET(a, size) psx_machine_read(&m, m.now, a, size)
#define PUT(a, v, size) psx_machine_write(&m, m.now, a, v, size)

static void widths(void)
{
    setup(0, 0, 0), m.range = ranges, m.ranges = 6;
    WRITES(0x1F801810, 4, 1, 0x1F801810, 0xAABBCCDD, 0, 0); /* on the chip: the whole register, shifted */
    WRITES(0x1F801815, 1, 1, 0x1F801814, 0xBBCCDD00, 0, 0);
    WRITES(0x1F801812, 2, 1, 0x1F801810, 0xCCDD0000, 0, 0);
    WRITES(0x1F801813, 1, 1, 0x1F801810, 0xDD000000, 0, 0);
    WRITES(0x1F80105A, 1, 1, 0x1F80105A, 0xCCDD, 0, 0); /* serial: one halfword register */
    WRITES(0x1F80105D, 1, 1, 0x1F80105C, 0xDD00, 0, 0);
    WRITES(0x1F801048, 4, 1, 0x1F801048, 0xCCDD, 0, 0);
    WRITES(0x1F801C04, 4, 2, 0x1F801C04, 0xCCDD, 0x1F801C06, 0xAABB); /* sound */
    WRITES(0x1F801C04, 1, 1, 0x1F801C04, 0xCCDD, 0, 0);
    WRITES(0x1F801C05, 1, 0, 0, 0, 0, 0);
    WRITES(0x1F801800, 1, 1, 0x1F801800, 0xDD, 0, 0); /* CD: all bytes to one register */
    WRITES(0x1F801800, 2, 2, 0x1F801800, 0xDD, 0x1F801800, 0xCC);
    WRITES(0x1F801800, 4, 4, 0x1F801800, 0xDD, 0x1F801800, 0xCC), EQ(wrote[3].value, 0xAA);
    WRITES(0x1F8010F5, 1, 1, 0x1F8010F5, 0xAABBCCDD, 0, 0), EQ(wrote[0].size, 1);

    EQ(GET(0x1F801810, 4), 0x37901810), EQ(GET(0x1F801812, 2), 0x3790), EQ(GET(0x1F801811, 1), 0x18);
    EQ(GET(0x1F801C04, 4), 0x1C061C04), EQ(GET(0x1F801C05, 1), 0x1C), EQ(GET(0x1F801044, 2), 0x1044);
    EQ(GET(0x1F801802, 1), 2), EQ(GET(0x1F801802, 2), 0x0202), EQ(GET(0x1F801802, 4), 0x02020202);
    EQ(GET(0x1F801820, 4), 0), PUT(0x1F801820, 5, 4), EQ(psx_machine_peek(&m, 0x1F801C04, 2), 0x1C04);
    reads = 0, PUT(0x1F801018, 0x00022843, 4), EQ(GET(0x1F801800, 4), 0x03020100), EQ(reads, 4); /* with auto increment */
    WRITES(0x1F801800, 2, 2, 0x1F801800, 0xDD, 0x1F801801, 0xCC);
    EQ(errors, 0);
}

static void own_registers(void)
{
    static const uint32_t usual[] = {0x1F000000, 0x1F802000, 0x0013243F, 0x00003022, 0x0013243F, 0x200931E1, 0x00020843,
                                     0x00070777, 0x00031125};
    static const uint32_t all[] = {0x1FFFFFFF, 0x1FFFFFFF, 0xAF1FFFFF, 0x2F1FFFFF, 0x2F1FFFFF, 0x2F1FFFFF, 0x2F1FFFFF,
                                   0x2F1FFFFF, 0x0003FFFF};
    setup(0, 0, 0);
    for (uint32_t i = 0; i < 9; i++) {
        EQ(GET(0x1F801000 + i * 4, 4), usual[i]);
        PUT(0x1F801000 + i * 4, 0xFFFFFFFF, 4), EQ(GET(0x1F801000 + i * 4, 4), all[i]), EQ(changes, i + 1);
    }
    PUT(0x1F801015, 0x12345678, 1), EQ(GET(0x1F801014, 4), 0x24167800 & 0x2F1FFFFF); /* 34567800h without the fixed bits */
    EQ(GET(0x1F801060, 4), 0xB88), PUT(0x1F801060, 0x12340888, 1), EQ(GET(0x1F801060, 4), 0x888), EQ(GET(0x1F801061, 1), 8);
    EQ(GET(0xFFFE0130, 4), 0x1E988), PUT(0xFFFE0131, 0, 1), PUT(0xFFFE0132, 0, 2), EQ(GET(0x1FFE0130, 4), 0x1E988);
    PUT(0xFFFE0130, 0xFFFFFFFF, 1), EQ(GET(0xFFFE0130, 4), 0xFFFFFBBF), EQ(psx_machine_peek(&m, 0xFFFE0130, 2), 0xFBBF);
    EQ(errors, 0);
    /* holes: an error, except where the console has none */
    static const uint32_t holes[] = {0x1F801024, 0x1F80103C, 0x1F801064, 0x1F801078, 0x1F801140, 0x1F801804, 0x1F801818,
                                     0x1F801828};
    m.ranges = 0;
    for (int i = 0; i < 8; i++) EQ(GET(holes[i], 4), 0xFFFFFFFF), PUT(holes[i], 1, 4), EQ(errors, 2 * i + 2);
    errors = 0, EQ(GET(0x1F801130, 4), 0), EQ(GET(0x1F801E80, 2), 0xFFFF), EQ(GET(0x1F801FFC, 4), 0xFFFFFFFF);
    EQ(GET(0x1F000000, 4), 0xFFFFFFFF), EQ(GET(0x1F802021, 1), 0xFF); /* nothing plugged in */
    PUT(0x1F802041, 1, 1), EQ(errors, 0);
    m.bus_error = 0, EQ(GET(0x1F801024, 1), 0xFF), m.memory_changed = 0, PUT(0x1F801000, 0, 4);
}

static void interrupt_controller(void)
{
    PsxIrq q = {0, 0, 0};
    for (int i = 0; i < PSX_IRQ_COUNT; i++) {
        psx_irq_set(&q, i, 1), EQ(psx_irq_read(&q, 0x1F801070), 1 << i), EQ(psx_irq_line(&q), 0);
        psx_irq_write(&q, 0x1F801074, 1u << i), EQ(psx_irq_line(&q), 1);
        psx_irq_write(&q, 0x1F801070, ~(1u << i)), EQ(psx_irq_line(&q), 0); /* 0 acknowledges */
        psx_irq_set(&q, i, 1), EQ(q.status, 0);                             /* still on: no edge */
        psx_irq_set(&q, i, 0), EQ(q.status, 0), psx_irq_set(&q, i, 1), EQ(q.status, 1 << i);
        psx_irq_set(&q, i, 0), EQ(q.status, 1 << i); /* the bit stays when the source goes away */
        psx_irq_write(&q, 0x1F801070, 0), psx_irq_pulse(&q, i), psx_irq_pulse(&q, i), EQ(q.status, 1 << i);
        psx_irq_write(&q, 0x1F801070, 1u << i), EQ(q.status, 1 << i), psx_irq_write(&q, 0x1F801070, 0), EQ(q.status, 0);
    }
    psx_irq_write(&q, 0x1F801074, 0x12345678), EQ(psx_irq_read(&q, 0x1F801074), 0x678);
}

static int requests;
static void serial_irq(void *user) { (void)user, requests++; }

static void serial_port(void)
{
    PsxSio1 s;
    memset(&s, 0xFF, sizeof s), s.irq = serial_irq, psx_sio1_reset(&s);
    enum { DATA = 0x1F801050, STATUS = 0x1F801054, MODE = 0x1F801058, CONTROL = 0x1F80105A, INTERNAL = 0x1F80105C,
           BAUD = 0x1F80105E };
    EQ(psx_sio1_read(&s, STATUS), 5), EQ(psx_sio1_read(&s, DATA), 0), EQ(psx_sio1_read(&s, CONTROL), 0);
    EQ(psx_sio1_read(&s, INTERNAL), 0xC0C0); /* measured: "cpu/io-access-bitwidth" */
    psx_sio1_write(&s, MODE, 0x12345678), EQ(psx_sio1_read(&s, MODE), 0x78);
    static const uint16_t swapped[4] = {0xD4D2, 0xB492, 0x3412, 0x3412};
    for (uint32_t i = 0; i < 4; i++)
        psx_sio1_write(&s, MODE, i << 2 | 2), psx_sio1_write(&s, INTERNAL, 0x1234), EQ(psx_sio1_read(&s, INTERNAL), swapped[i]);
    psx_sio1_write(&s, INTERNAL + 1, 0x56), EQ(psx_sio1_read(&s, INTERNAL), 0x0056);
    psx_sio1_write(&s, BAUD, 0x100), EQ(psx_sio1_read(&s, STATUS), 128 << 11 | 5), EQ(psx_sio1_read(&s, INTERNAL) >> 16, 0x100);
    psx_sio1_run(&s, 127), EQ(psx_sio1_read(&s, STATUS) >> 11, 1), psx_sio1_run(&s, 1), EQ(psx_sio1_read(&s, STATUS) >> 11, 128);
    PsxSio1 twin = s;
    for (int i = 0; i < 1000; i++) psx_sio1_run(&s, i % 300);
    int64_t sum = 0;
    for (int i = 0; i < 1000; i++) sum += i % 300;
    psx_sio1_run(&twin, sum), EQ(twin.timer, s.timer);
    psx_sio1_write(&s, CONTROL, 0xFFBF & ~0x10u), EQ(psx_sio1_read(&s, CONTROL) & 0xFFFF, 0x1FAF);
    EQ(requests, 1), EQ(psx_sio1_read(&s, STATUS) >> 9 & 1, 1);
    psx_sio1_write(&s, CONTROL, 0x0410), EQ(requests, 2); /* the reason is still there */
    psx_sio1_write(&s, CONTROL, 0x0010), EQ(requests, 2), EQ(psx_sio1_read(&s, STATUS) >> 9 & 1, 0);
    psx_sio1_write(&s, DATA, 0x55), psx_sio1_run(&s, 1000000), EQ(psx_sio1_read(&s, STATUS) & 0x7FF, 0); /* never sent */
    psx_sio1_write(&s, CONTROL, 0x0400), EQ(requests, 2);
    psx_sio1_write(&s, CONTROL, 0x0040), EQ(psx_sio1_read(&s, STATUS), 5), EQ(psx_sio1_read(&s, MODE), 0);
    EQ(psx_sio1_read(&s, INTERNAL), 0x0056);
}

int main(void)
{
    clock_order();
    cuts();
    widths();
    own_registers();
    interrupt_controller();
    serial_port();
    printf("machine: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
