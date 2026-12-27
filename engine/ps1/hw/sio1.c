/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "sio1.h"

enum { READY_WITHOUT_CTS = 1 }; /* status bits 0 and 2 are on while nothing waits, although CTS is off; 0: always off */

/* control */
#define ACKNOWLEDGE 0x0010u
#define RESET 0x0040u
#define UNKNOWN 0x0080u /* can be set only while the baud rate factor is not 0 */
#define SEND_IRQ 0x0400u
#define CONTROL_READABLE 0x1FAFu
#define MODE_WRITABLE 0x00FFu
#define FACTOR 0x0003u

/* status */
#define READY 0x0005u /* room for a byte, and none being sent */
#define REQUEST 0x0200u

static uint32_t status(const PsxSio1 *s)
{
    return (uint32_t)s->timer << 11 | (s->request ? REQUEST : 0) | (READY_WITHOUT_CTS && !s->waiting ? READY : 0);
}

static void update_request(PsxSio1 *s)
{
    if (s->request || !(s->control & SEND_IRQ) || !(status(s) & READY)) return;
    s->request = 1;
    if (s->irq) s->irq(s->user);
}

static uint16_t trimmed(uint16_t value, uint16_t mode) /* the bytes change places and get the character length */
{
    static const uint16_t keep[4] = {0x1F1F, 0x3F3F, 0x7F7F, 0xFFFF}, add[4] = {0xC0C0, 0x8080, 0, 0};
    int length = mode >> 2 & 3;
    return (uint16_t)(((value << 8 | value >> 8) & keep[length]) | add[length]);
}

void psx_sio1_reset(PsxSio1 *s)
{
    s->mode = s->control = s->baud = s->timer = 0;
    s->internal = trimmed(0, 0);
    s->waiting = s->request = 0;
}

void psx_sio1_run(PsxSio1 *s, int64_t cycles)
{
    int64_t reload = s->baud / 2;
    if (!reload || !(s->mode & FACTOR)) return; /* it stands still without a factor */
    int64_t left = (s->timer ? s->timer : reload) - cycles % reload; /* it counts from reload down to 1 */
    s->timer = (uint16_t)(left > 0 ? left : left + reload);
}

uint32_t psx_sio1_read(const PsxSio1 *s, uint32_t address)
{
    uint32_t word;
    switch (address & 0xC) {
    case 0x0: word = 0; break; /* the empty queue */
    case 0x4: word = status(s); break;
    case 0x8: word = s->mode | (uint32_t)s->control << 16; break;
    default: word = s->internal | (uint32_t)s->baud << 16; break;
    }
    return word >> (address & 3) * 8;
}

void psx_sio1_write(PsxSio1 *s, uint32_t address, uint32_t value)
{
    uint16_t half = (uint16_t)(value << (address & 1) * 8);
    switch (address & 0xE) {
    case 0x0:
        s->waiting = 1;
        break;
    case 0x8:
        s->mode = half & MODE_WRITABLE;
        if (!(s->mode & FACTOR)) s->control &= (uint16_t)~UNKNOWN;
        break;
    case 0xA:
        if (half & RESET) {
            uint16_t internal = s->internal; /* the only one that a reset leaves alone */
            psx_sio1_reset(s);
            s->internal = internal;
            break;
        }
        if (half & ACKNOWLEDGE) s->request = 0; /* comes again at once if its reason is still there */
        s->control = half & CONTROL_READABLE;
        if (!(s->mode & FACTOR)) s->control &= (uint16_t)~UNKNOWN;
        update_request(s);
        break;
    case 0xC: s->internal = trimmed(half, s->mode); break;
    case 0xE:
        s->baud = half;
        s->timer = half / 2;
        break;
    default: break;
    }
}
