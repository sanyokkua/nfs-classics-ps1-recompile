/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's geometry coprocessor (GTE, COP2): registers and commands, bit for bit including FLAG.
 * Written from hardware documentation. Commands take effect at once; the caller accounts for the time. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* All zero is the power-on state. */
typedef struct PsxGte {
    uint32_t data[32]; /* cop2r0-31 as MFC2 returns them; IRGB, ORGB, SXYP and LZCR are derived on reading */
    uint32_t ctrl[32]; /* cop2r32-63 as CFC2 returns them */

    /* Wider picture, 0 for off: a projected point's horizontal distance from the screen centre (IR1 * quotient,
     * before OFX) times this 16.16 factor, rounded down. MAC0, SX and their flags follow the new value. */
    int32_t wide;

    /* Called, if set, for every vertex RTPS and RTPT project: the SXY word stored, the same x and y in pixels and
     * the depth SZ, both without the hardware's rounding (x and y limited to -1024..1023 like SXY). */
    void (*precise)(uint32_t sxy, float x, float y, float z);
} PsxGte;

/* reg is 0-31 in all four. */
uint32_t psx_gte_read_data(const PsxGte *g, int reg);            /* MFC2, SWC2 */
uint32_t psx_gte_read_ctrl(const PsxGte *g, int reg);            /* CFC2 */
void psx_gte_write_data(PsxGte *g, int reg, uint32_t v);         /* MTC2, LWC2 */
void psx_gte_write_ctrl(PsxGte *g, int reg, uint32_t v);         /* CTC2 */

/* Runs a COP2 command (the instruction word or its low 25 bits); returns the cycles it takes.
 * The unofficial command numbers (all but 00h, which is RTPS) run leftovers of earlier commands on the hardware.
 * That is not modelled: they only clear FLAG and return 0. */
int psx_gte_command(PsxGte *g, uint32_t op);

#ifdef __cplusplus
}
#endif
