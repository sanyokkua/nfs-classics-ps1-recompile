/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The controllers, read through the port's registers at every vertical blank (B0:12-16, 5B), and the start and stop of
 * the handler that they share with the memory cards (B0:4A-4C). */
#include "internal.h"

enum {
    START_ENABLES_VBLANK = 1, /* starting sets bit 0 of I_MASK, gives the request to this handler (C0:0A) and lets it
                               * acknowledge (B0:5B): "initializes some flags" is all that is documented */
    CHIP_SELECT_CYCLES = 300  /* from the selection to the first byte */
};

#define PORT_DATA 0x1F801040u
#define PORT_STATUS 0x1F801044u
#define PORT_MODE 0x1F801048u
#define PORT_CONTROL 0x1F80104Au
#define PORT_BAUD 0x1F80104Eu
#define RECEIVED 0x002u /* status */
#define ACKNOWLEDGED 0x200u
#define SELECT 0x1003u  /* control: send, chip select, interrupt by /ACK */
#define CLEAR 0x0010u

#define CLIP_SITE (PAD_CODE + 0x3D8) /* a game that patches this word wants all output values */

static uint32_t buffer[2], output[2], buttons_to;
static uint32_t pads_on, cards_on, acknowledge;

void port_init(void)
{
    memset(buffer, 0, sizeof buffer);
    memset(output, 0, sizeof output);
    buttons_to = pads_on = cards_on = acknowledge = 0;
}

/* ---- one controller ---- */

static int wait_for(uint32_t bit, int cycles)
{
    for (; cycles > 0; cycles -= 16) {
        if (psx_io_r16(PORT_STATUS) & bit) return 1;
        R.cycles += 16;
        PSX_POLL();
    }
    return 0;
}

/* Sends a byte; the answer, or -1 without one or without the /ACK that asks for more. */
static int exchange(uint32_t select, uint32_t byte, int ack_cycles)
{
    psx_io_w8(PORT_DATA, byte & 0xFF);
    psx_io_w16(PORT_CONTROL, select | CLEAR); /* an /ACK of the byte before */
    irq_ack(7);
    if (!wait_for(RECEIVED, 4000)) return -1;
    int answer = (int)(psx_io_r8(PORT_DATA) & 0xFF);
    return !ack_cycles || wait_for(ACKNOWLEDGED, ack_cycles) ? answer : -1;
}

static int read_bytes(uint32_t port, uint32_t to)
{
    enum { FIRST_ACK = 3522, ACK = 2574 }; /* the console's 104 and 76 microseconds */
    uint32_t select = SELECT | port << 13;
    int id, count, clip = !psx_r32(CLIP_SITE);
    if (exchange(select, 0x01, FIRST_ACK) < 0) return 0;
    if ((id = exchange(select, 0x42, ACK)) < 0 || exchange(select, 0, ACK) != 0x5A) return 0;
    psx_w8(to + 1, (uint32_t)id);
    count = (id & 15 ? id & 15 : 16) * 2;
    for (int i = 0; i < count; i++) {
        uint32_t send = output[port] ? psx_r8(output[port] + (uint32_t)i) : 0;
        int answer = exchange(select, clip ? send != 0 : send, i < count - 1 ? ACK : 0);
        if (answer < 0) return 0;
        psx_w8(to + 2 + (uint32_t)i, (uint32_t)answer);
    }
    return 1;
}

static void read_pad(uint32_t port)
{
    if (!buffer[port]) return;
    psx_io_w16(PORT_CONTROL, 0);
    psx_io_w16(PORT_MODE, 0x0D); /* 8 bits, no parity */
    psx_io_w16(PORT_BAUD, 0x88); /* 250 kHz */
    psx_io_w16(PORT_CONTROL, SELECT | CLEAR | port << 13);
    R.cycles += CHIP_SELECT_CYCLES;
    PSX_POLL();
    for (int i = 0; i < 8 && psx_io_r16(PORT_STATUS) & RECEIVED; i++) psx_io_r8(PORT_DATA); /* old bytes */
    psx_w8(buffer[port], read_bytes(port, buffer[port]) ? 0 : 0xFF);
    psx_io_w16(PORT_CONTROL, CLEAR);
    psx_io_w16(PORT_CONTROL, 0);
    irq_ack(7);
}

/* ---- the handler ---- */

uint32_t pad_irq_check(void) { return (uint32_t)irq_pending(0); }

uint32_t pad_irq(void)
{
    if (cards_on) cards_vblank();
    if (pads_on) read_pad(0), read_pad(1);
    if (pads_on && buttons_to) pad_simple();
    if (acknowledge) irq_ack(0);
    return 0;
}

static uint32_t start(void)
{
    dequeue(2, PAD_CARD_ELEMENT); /* it may run already for the other of the two */
    enqueue(2, PAD_CARD_ELEMENT);
    if (START_ENABLES_VBLANK) {
        acknowledge = 1;
        set_vblank_ack(0);
        irq_ack(0);
        psx_io_w32(I_MASK, psx_io_r32(I_MASK) | 1);
    }
    return 1;
}

static uint32_t set_buffers(uint32_t one, uint32_t size_one, uint32_t two, uint32_t size_two)
{
    for (uint32_t i = 0; i < size_one; i++) psx_w8(one + i, 0);
    for (uint32_t i = 0; i < size_two; i++) psx_w8(two + i, 0);
    buffer[0] = one, buffer[1] = two;
    buttons_to = 0;
    return pads_on = 1;
}
uint32_t pad_init(void) { return set_buffers(ARG0, ARG1, ARG2, ARG3); }
uint32_t pad_start(void) { return start(); }
uint32_t pad_stop(void) { return dequeue(2, PAD_CARD_ELEMENT), cards_on = 0, 1; }

uint32_t pad_init_simple(void)
{
    uint32_t to = ARG1;
    if (ARG0 >> 1 != 0x20000000u >> 1) return 0;
    set_buffers(PAD_BUFFERS, 0x22, PAD_BUFFERS + 0x22, 0x22);
    start();
    buttons_to = to;
    return 2;
}

static uint32_t simple_buttons(uint32_t b)
{
    uint32_t v = psx_r8(b + 2) << 8 | psx_r8(b + 3), id = psx_r8(b + 1);
    if (psx_r8(b) || (id != 0x41 && id != 0x23)) return 0xFFFF;
    if (id == 0x23) { /* NeGcon: the analog buttons I and II for Cross and Square */
        v |= 0x7C7;
        if (psx_r8(b + 5) > 0x10) v &= ~0x40u;
        if (psx_r8(b + 6) > 0x10) v &= ~0x80u;
    }
    return v;
}
uint32_t pad_simple(void) /* also writes to address 0 when no address was given, as on the console */
{
    uint32_t v = simple_buttons(PAD_BUFFERS) | simple_buttons(PAD_BUFFERS + 0x22) << 16;
    psx_w32(buttons_to, v);
    return v;
}

uint32_t pad_change_ack(void)
{
    uint32_t old = acknowledge;
    acknowledge = ARG0;
    return old;
}

/* Not in the tables; games find these behind B0:5B. */
uint32_t pad_set_output(void) { return output[0] = ARG0, output[1] = ARG2, 0; }
uint32_t pad_enable(void) { return pads_on = 1; }
uint32_t pad_disable(void) { return pads_on = 0; }

/* ---- the memory cards' share ---- */

uint32_t cards_enable(void)
{
    pads_on = ARG0 != 0;
    /* The call of the card's early interrupt handler. Games read its address here to patch it; nothing runs it. */
    psx_w32(HANDLER + 0x70, 0x3C020000u);              /* lui v0,0 */
    psx_w32(HANDLER + 0x74, 0x24420000u | EARLY_CARD); /* addiu v0,v0,.. */
    psx_w32(HANDLER + 0x78, 0x0040F809u);              /* jalr v0 */
    return 1;
}
uint32_t cards_start(void) { return cards_on = 1, start(); }
