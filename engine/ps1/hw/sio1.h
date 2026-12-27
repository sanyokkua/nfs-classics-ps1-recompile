/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's serial port, SIO1, 1F801050h-1F80105Fh, with nothing plugged in: no byte ever comes, and none leaves,
 * because sending needs the other side's CTS. Written from hardware documentation. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PsxSio1 {
    uint16_t mode, control, baud;
    uint16_t internal; /* 1F80105Ch, as it reads back */
    uint16_t timer;    /* status bits 11-25 */
    uint8_t waiting;   /* a byte was written; it waits for ever */
    uint8_t request;   /* status bit 9 */

    /* Interrupt 8 is requested (status bit 9 goes from 0 to 1), only during a write. May be null. */
    void (*irq)(void *user);
    void *user;
} PsxSio1;

void psx_sio1_reset(PsxSio1 *s); /* power on; keeps irq and user */

/* CPU cycles (33.8688 MHz) pass. Only the baud rate timer in the status moves; nothing happens by itself. */
void psx_sio1_run(PsxSio1 *s, int64_t cycles);

/* A read gives what follows from the address on; a narrower access takes the low bits. Reading changes nothing here. */
uint32_t psx_sio1_read(const PsxSio1 *s, uint32_t address);

/* The port does not look at the width of a write: value is the CPU register, and the halfword register at the address takes
 * its own 16 bits of it. A 32-bit write does not reach the next register. */
void psx_sio1_write(PsxSio1 *s, uint32_t address, uint32_t value);

#ifdef __cplusplus
}
#endif
