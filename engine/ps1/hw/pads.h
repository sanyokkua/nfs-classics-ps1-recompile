/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's controller and memory card port (SIO0), 1F801040h-1F80104Fh, with a controller and a memory card on
 * each of its two ports. Written from hardware documentation. Time comes only from psx_pads_run, so the same calls always
 * give the same result, and one call with a large count is the same as many calls with small ones. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSX_CARD_SIZE 0x20000 /* 1024 sectors of 128 bytes */

enum { PSX_PAD_NONE, PSX_PAD_DIGITAL, PSX_PAD_NEGCON, PSX_PAD_ANALOG };

typedef struct PsxPad {
    uint8_t type;      /* PSX_PAD_... */
    uint8_t analog;    /* the DualShock's mode: 1 analog (LED on), 0 digital */
    uint8_t locked;    /* the game has locked the Analog button */
    uint8_t config;    /* in configuration mode */
    uint8_t watched;   /* configuration mode was used: the pad resets itself when it is left alone for long */
    uint8_t axes[4];
    uint8_t map[6];    /* command 4Dh: the motor that each rumble byte drives, FFh for none */
    uint8_t rumble[6]; /* the 4th-9th byte of the last read command, for the caller; nothing here uses them */
    uint16_t buttons;
    int64_t idle;      /* CPU cycles since the port was last selected */
} PsxPad;

typedef struct PsxCard {
    uint8_t *data;   /* PSX_CARD_SIZE bytes of the caller, null for no card */
    uint8_t flag;    /* the FLAG byte that the card answers a command with */
    uint8_t dirty;   /* set by each sector written; the caller clears it when it has saved the card */
    uint32_t writes; /* sectors written since the card was put in */
} PsxCard;

typedef struct PsxPads {
    PsxPad pad[2];
    PsxCard card[2];

    /* the port */
    uint16_t mode, control, baud;
    uint8_t request;       /* status bit 9 */
    uint8_t waiting;       /* a byte to send waits in next_out */
    uint8_t enabled;       /* sending was enabled when it was written */
    uint8_t next_out, out; /* out: the byte on the line */
    uint8_t received;      /* bytes in the queue, 0-8 */
    uint8_t queue[8];
    uint32_t clock;        /* CPU cycles into the present bit of the baud rate timer */
    int64_t sending;       /* CPU cycles until the byte on the line is through, 0 for none */
    int64_t ack_wait;      /* until the device pulls /ACK low, 0 for never */
    int64_t ack_low;       /* until it lets go, 0 while /ACK is high */

    /* the transfer with the selected device */
    uint8_t device;        /* which one was addressed */
    uint8_t position;      /* bytes since the selection */
    uint8_t length;        /* controller: bytes in the whole transfer */
    uint8_t id, command;
    uint8_t previous, sum; /* card: the last byte from the console, the running checksum */
    uint8_t reply[6];      /* controller: what follows the ID */
    uint8_t sector[128];   /* card: data to be written */
    uint16_t address;      /* card: sector number */

    /* CPU cycles from the end of a byte to the device's /ACK, and what a card adds once in a read to fetch the sector.
     * Set before psx_pads_reset by a caller that wants other times; 0 (all of them) takes the console's. */
    int32_t pad_ack, card_ack, card_fetch;

    /* Interrupt 7 is requested (status bit 9 goes from 0 to 1), may be null. Must not call the functions below. */
    void (*irq)(void *user);
    void *user;
} PsxPads;

/* Power on. Keeps irq, user, the times of /ACK, the types of the controllers with their buttons and axes, and the cards with dirty and writes.
 * A DualShock is in digital mode afterwards, as after psx_pads_connect. Begin with a PsxPads of zeros. */
void psx_pads_reset(PsxPads *p);

/* Plugs a controller in (port 0 or 1). The type that is there already changes nothing. */
void psx_pads_connect(PsxPads *p, int port, int type);

/* What the player holds; a controller looks at it when a transfer addresses it.
 * buttons, 0 = pressed: bit 0 Select, 1 L3, 2 R3, 3 Start, 4 Up, 5 Right, 6 Down, 7 Left, 8 L2, 9 R2, 10 L1, 11 R1,
 * 12 Triangle, 13 Circle, 14 Cross, 15 Square. The NeGcon has 3-7, 11 R, 12 B and 13 A; bits 8-10 always read as
 * released, and the caller leaves out the others that a real one never sends.
 * axes: DualShock right X, right Y, left X, left Y (80h is the middle); NeGcon twist (80h), I, II, L (0 is released). */
void psx_pads_input(PsxPads *p, int port, uint16_t buttons, const uint8_t axes[4]);

/* The DualShock's Analog button, pushed if that is what it takes to reach the mode. The game can lock it. */
void psx_pads_analog(PsxPads *p, int port, int on);

/* Puts a card in, null takes it out. Also the same one again counts as a new card for the game. Clears dirty and writes. */
void psx_pads_card(PsxPads *p, int port, uint8_t *data);

/* Fills PSX_CARD_SIZE bytes with an empty formatted card. */
void psx_card_format(uint8_t *data);

void psx_pads_run(PsxPads *p, int64_t cycles); /* CPU cycles (33.8688 MHz) pass */

/* CPU cycles (at least 1) until the port next changes by itself, the only time psx_pads_run can call irq, if no other
 * call comes between; INT64_MAX for never. */
int64_t psx_pads_next(const PsxPads *p);

/* Accesses of 8 and 16 bits. The hardware does not look at the width of a write, so give the low 16 bits of the CPU register
 * also for a byte. A read returns what follows from the address on; a byte access takes the low 8 bits.
 * Reading 1F801040h takes a byte off the queue; peek does not. */
uint16_t psx_pads_read(PsxPads *p, uint32_t address);
uint16_t psx_pads_peek(const PsxPads *p, uint32_t address);
void psx_pads_write(PsxPads *p, uint32_t address, uint16_t value);

#ifdef __cplusplus
}
#endif
