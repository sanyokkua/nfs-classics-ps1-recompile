/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's clock and I/O addresses: which device acts when, and which device an address belongs to. The devices
 * themselves come in tables. Has the memory control and cache control registers, which belong to no device.
 * Written from hardware documentation and published measurements of the hardware. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PSX_DEVICES = 16, PSX_NO_DEVICE = -1 };

/* A device that lives in time. Devices whose events fall on the same cycle act in the order of the table. */
typedef struct PsxDevice {
    void (*run)(void *user, int64_t cycles); /* CPU cycles pass; null: time means nothing to it */
    int64_t (*next)(void *user); /* cycles (at least 1) until it next acts by itself, INT64_MAX or a null function: never */
    void *user;
    uint32_t needs; /* bit n: device n has to be brought to the present before this one is run; no circles */
} PsxDevice;

/* How a device is connected, which decides what narrow and wide accesses become. value is always the whole CPU register. */
enum {
    PSX_IO_WORD,  /* on the CPU's chip: a write puts the shifted register on the bus and the device takes all of it */
    PSX_IO_HALF,  /* the serial ports: the halfword register at the address takes its 16 bits, and only that one */
    PSX_IO_BUS16, /* the sound chip: halfwords, low one first; a byte is a halfword at an even address, nothing at an odd one */
    PSX_IO_BUS8,  /* the CD drive: bytes, low one first */
    PSX_IO_RAW    /* the DMA controller: address, value and size as they are */
};

/* Addresses of a device. The functions get size 4, 2 (HALF, BUS16) or 1 (BUS8) and an address that fits it, RAW everything.
 * Null functions read 0 and ignore writes. */
typedef struct PsxRange {
    uint32_t first, last; /* physical, inclusive */
    int kind;
    int device; /* brought to the present before each access, or PSX_NO_DEVICE */
    uint32_t (*read)(void *user, uint32_t address, int size);
    uint32_t (*peek)(void *user, uint32_t address, int size); /* without side effects */
    void (*write)(void *user, uint32_t address, uint32_t value, int size);
    void *user;
} PsxRange;

typedef struct PsxMachine {
    int64_t now;  /* CPU cycles since the reset */
    int64_t next; /* the cycle of the next event, INT64_MAX for never. Right after every call below */
    int64_t reached[PSX_DEVICES]; /* the cycle up to which each device has been run */

    uint32_t memory[9]; /* 1F801000h-1F801023h */
    uint32_t ram_size;  /* 1F801060h */
    uint32_t cache;     /* FFFE0130h */

    /* Set by the caller before the reset. */
    const PsxDevice *device;
    const PsxRange *range; /* the first one that has the address counts */
    int devices, ranges;
    void (*memory_changed)(void *user); /* a register in memory[] was written; may be null */
    /* An address where nothing is: the console raises a bus error. The read then gives FFFFFFFFh. May be null. */
    void (*bus_error)(void *user, uint32_t address, int size, int is_write);
    void *user; /* of these two */
} PsxMachine;

/* Cycle 0, with the memory control registers as the BIOS leaves them. The devices are reset by the caller, before this. */
void psx_machine_reset(PsxMachine *m);

/* Lets everything happen that is due up to and including this cycle, and returns the cycle of the next event. */
int64_t psx_machine_run_to(PsxMachine *m, int64_t cycle);

/* Brings one device and those it needs to the present. A device may call it for another one in the middle of its own run, for
 * example the GPU for the timers before it tells them that a line has ended. */
void psx_machine_sync(PsxMachine *m, int device);

/* Accesses of the CPU at this cycle, size 1, 2 or 4, aligned: first everything that is due happens, then the device of the
 * address is brought to the present. Addresses are physical (1F801000h and up, also 1FFE0130h or FFFE0130h). RAM, scratchpad
 * and BIOS are the caller's. A write may change m->next. peek is for debuggers, and gives the state at the last event. */
uint32_t psx_machine_read(PsxMachine *m, int64_t cycle, uint32_t address, int size);
uint32_t psx_machine_peek(const PsxMachine *m, uint32_t address, int size);
void psx_machine_write(PsxMachine *m, int64_t cycle, uint32_t address, uint32_t value, int size);

#ifdef __cplusplus
}
#endif
