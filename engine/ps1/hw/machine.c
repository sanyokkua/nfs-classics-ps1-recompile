/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "machine.h"

enum { MEMORY = 0x1F801000, MEMORY_END = 0x1F801023, RAM_SIZE = 0x1F801060, RAM_SIZE_END = 0x1F801063,
       CACHE = 0x1FFE0130, IO = 0x1F801000, IO_END = 0x1F801FFF };
enum { DEV0, DEV8, DEV0_DELAY, DEV1_DELAY, BIOS_DELAY, SPU_DELAY, CD_DELAY, DEV8_DELAY, COMMON };
#define AUTO_INCREMENT 0x2000u
#define CACHE_WRITABLE 0xFFFFFBBFu /* bits 6 and 10 always read 0 */

/* As the BIOS leaves them (psx-spx names two or three usual values for some). */
static const uint32_t memory_at_start[9] = {0x1F000000, 0x1F802000, 0x0013243F, 0x00003022, 0x0013243F,
                                            0x200931E1, 0x00020843, 0x00070777, 0x00031125};
enum { RAM_SIZE_AT_START = 0x0B88, CACHE_AT_START = 0x0001E988 };

/* Addresses in the I/O area that hold nothing and cause no error. Read as 0; the console shows leftovers of the bus. */
static int harmless(uint32_t a)
{
    return (a >= 0x1F801070 && a < 0x1F801078) || (a >= 0x1F801100 && a < 0x1F801140) || (a >= 0x1F801E80 && a <= IO_END);
}

static uint32_t low(uint32_t value, int size) { return value & (0xFFFFFFFFu >> (32 - size * 8)); }

/* ---- time ---- */

void psx_machine_sync(PsxMachine *m, int device)
{
    const PsxDevice *v;
    if (device < 0) return;
    v = &m->device[device];
    for (int i = 0; i < m->devices; i++)
        if (v->needs >> i & 1) psx_machine_sync(m, i);
    int64_t cycles = m->now - m->reached[device];
    if (cycles <= 0) return;
    m->reached[device] = m->now; /* first, so that a call back from its run finds it done */
    if (v->run) v->run(v->user, cycles);
}

static int64_t due(const PsxMachine *m, int device)
{
    const PsxDevice *v = &m->device[device];
    int64_t cycles = v->next ? v->next(v->user) : INT64_MAX, reached = m->reached[device];
    if (cycles < 1) cycles = 1;
    return cycles > INT64_MAX - reached ? INT64_MAX : reached + cycles;
}

static void find_next(PsxMachine *m)
{
    m->next = INT64_MAX;
    for (int i = 0; i < m->devices; i++) {
        int64_t at = due(m, i);
        if (at < m->next) m->next = at;
    }
}

int64_t psx_machine_run_to(PsxMachine *m, int64_t cycle)
{
    while (m->next <= cycle) {
        if (m->next > m->now) m->now = m->next;
        for (int i = 0; i < m->devices; i++)
            if (due(m, i) <= m->now) psx_machine_sync(m, i);
        find_next(m);
    }
    if (cycle > m->now) m->now = cycle;
    return m->next;
}

void psx_machine_reset(PsxMachine *m)
{
    m->now = 0;
    for (int i = 0; i < PSX_DEVICES; i++) m->reached[i] = 0;
    for (int i = 0; i < 9; i++) m->memory[i] = memory_at_start[i];
    m->ram_size = RAM_SIZE_AT_START;
    m->cache = CACHE_AT_START;
    find_next(m);
}

/* ---- the registers that belong to no device ---- */

static uint32_t *own_register(PsxMachine *m, uint32_t address)
{
    if (address >= MEMORY && address <= MEMORY_END) return &m->memory[(address - MEMORY) >> 2];
    if (address >= RAM_SIZE && address <= RAM_SIZE_END) return &m->ram_size;
    return address >> 2 == CACHE >> 2 ? &m->cache : 0;
}

static void write_own(PsxMachine *m, uint32_t *r, uint32_t address, uint32_t value)
{
    uint32_t word = value << (address & 3) * 8;
    if (r == &m->cache) {
        if (!(address & 3)) m->cache = value & CACHE_WRITABLE;
        return;
    }
    if (r == &m->ram_size) {
        m->ram_size = word & 0xFFFF;
        return;
    }
    switch (r - m->memory) {
    case DEV0: case DEV8: word = 0x1F000000 | (word & 0xFFFFFF); break;
    case COMMON: word &= 0x3FFFF; break;
    case DEV0_DELAY: word &= 0xAF1FFFFF; break;
    default: word &= 0x2F1FFFFF; break; /* bit 28 is an error flag that a 1 clears; no error is ever noted here */
    }
    *r = word;
    if (m->memory_changed) m->memory_changed(m->user);
}

/* ---- accesses ---- */

static const PsxRange *find_range(const PsxMachine *m, uint32_t address)
{
    for (int i = 0; i < m->ranges; i++)
        if (address >= m->range[i].first && address <= m->range[i].last) return &m->range[i];
    return 0;
}

typedef uint32_t Reader(void *user, uint32_t address, int size);

static uint32_t read_range(const PsxMachine *m, const PsxRange *g, Reader *read, uint32_t address, int size)
{
    uint32_t value = 0, step, unit = 2;
    if (!read) return 0;
    if (g->kind == PSX_IO_RAW) return read(g->user, address, size);
    if (g->kind == PSX_IO_WORD) return low(read(g->user, address & ~3u, 4) >> (address & 3) * 8, size);
    if (g->kind == PSX_IO_BUS8) unit = 1;
    if ((uint32_t)size < unit) return low(read(g->user, address & ~1u, 2) >> (address & 1) * 8, size);
    step = unit == 1 && !(m->memory[CD_DELAY] & AUTO_INCREMENT) ? 0 : 1; /* the drive's bytes all come from one register */
    for (uint32_t at = 0; at < (uint32_t)size; at += unit)
        value |= low(read(g->user, address + at * step, (int)unit), (int)unit) << at * 8;
    return value;
}

static void write_range(const PsxMachine *m, const PsxRange *g, uint32_t address, uint32_t value, int size)
{
    if (!g->write) return;
    switch (g->kind) {
    case PSX_IO_RAW:
        g->write(g->user, address, value, size);
        break;
    case PSX_IO_WORD:
        g->write(g->user, address & ~3u, value << (address & 3) * 8, 4);
        break;
    case PSX_IO_HALF:
        g->write(g->user, address & ~1u, low(value << (address & 1) * 8, 2), 2);
        break;
    case PSX_IO_BUS16:
        if (address & 1) break;
        g->write(g->user, address, low(value, 2), 2);
        if (size == 4) g->write(g->user, address + 2, value >> 16, 2);
        break;
    default:
        for (uint32_t at = 0; at < (uint32_t)size; at++)
            g->write(g->user, address + (m->memory[CD_DELAY] & AUTO_INCREMENT ? at : 0), low(value >> at * 8, 1), 1);
        break;
    }
}

/* What an address without a device gives, and whether that is an error. */
static uint32_t nothing(uint32_t address, int *error)
{
    *error = address >= IO && address <= IO_END && !harmless(address);
    return address >= IO && address <= IO_END && address < 0x1F801E80 && !*error ? 0 : 0xFFFFFFFF;
}

uint32_t psx_machine_read(PsxMachine *m, int64_t cycle, uint32_t address, int size)
{
    const PsxRange *g;
    uint32_t value, *own;
    int error;
    psx_machine_run_to(m, cycle);
    address &= 0x1FFFFFFF;
    if ((g = find_range(m, address))) {
        psx_machine_sync(m, g->device);
        value = read_range(m, g, g->read, address, size);
        find_next(m);
        return value;
    }
    if ((own = own_register(m, address))) return low(*own >> (address & 3) * 8, size);
    value = nothing(address, &error);
    if (error && m->bus_error) m->bus_error(m->user, address, size, 0);
    return low(value, size);
}

uint32_t psx_machine_peek(const PsxMachine *m, uint32_t address, int size)
{
    const PsxRange *g;
    const uint32_t *own;
    int error;
    address &= 0x1FFFFFFF;
    if ((g = find_range(m, address))) return read_range(m, g, g->peek, address, size);
    own = own_register((PsxMachine *)m, address); /* only looked at */
    return low(own ? *own >> (address & 3) * 8 : nothing(address, &error), size);
}

void psx_machine_write(PsxMachine *m, int64_t cycle, uint32_t address, uint32_t value, int size)
{
    const PsxRange *g;
    uint32_t *own;
    int error;
    psx_machine_run_to(m, cycle);
    address &= 0x1FFFFFFF;
    if ((g = find_range(m, address))) {
        psx_machine_sync(m, g->device);
        write_range(m, g, address, value, size);
    } else if ((own = own_register(m, address))) {
        write_own(m, own, address, value);
    } else {
        nothing(address, &error);
        if (error && m->bus_error) m->bus_error(m->user, address, size, 1);
    }
    find_next(m); /* any device may have been changed through the callbacks of this one */
}
