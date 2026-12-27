/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "pads.h"
#include <string.h>

/* Where the documentation gives only rough numbers, is silent or disagrees with itself: the choice made. Times are CPU cycles
 * and at least 1. The delays count from the end of the byte (its eighth bit) to the falling edge of /ACK. */
enum {
    BYTE_EXTRA = 0,             /* added to the eight bits of each byte */
    PAD_ACK_DELAY = 400,        /* about 12 us */
    PAD_ACK_LENGTH = 100,       /* 60-155, by model */
    CARD_ACK_DELAY = 412,       /* the interrupt comes 1500 after the beginning of the byte, which takes 1088 */
    CARD_READ_DELAY = 31000,    /* on top of it once in each read, while the card fetches the sector */
    CARD_ACK_LENGTH = 100,
    PAD_WATCHDOG = 3 * 33868800, /* a pad that knows configuration mode resets itself when left alone; 0: never */
    LOW_ACK_REQUESTS_AGAIN = 1, /* acknowledging while /ACK is low: 1 another interrupt at once, 0 no effect */
    BAD_MODE_ERROR = 0xFF,      /* command 44h with an unknown mode; older pads are said to answer 0 */
    FLAG_NEW = 0x08,            /* card FLAG: nothing written since it was put in */
    FLAG_BAD_WRITE = 0x04,      /* card FLAG after a write that failed, until one succeeds; 0: never shown */
    BLANK = 0xFF                /* what psx_card_format puts where the console's BIOS writes nothing */
};

/* control bits */
#define SEND 0x0001u
#define SELECT 0x0002u
#define RECEIVE 0x0004u /* take one byte also when no port is selected */
#define ACKNOWLEDGE 0x0010u
#define RESET 0x0040u
#define QUEUE_IRQ(control) (1 << ((control) >> 8 & 3)) /* bytes */
#define IRQ_SEND 0x0400u
#define IRQ_RECEIVE 0x0800u
#define IRQ_ACK 0x1000u
#define PORT(control) ((control) >> 13 & 1)
#define CONTROL_BITS 0x3F2Fu
#define MODE_BITS 0x013Fu

enum { NOBODY, PAD, CARD, FINISHED }; /* PsxPads.device; FINISHED: silent until the next selection */

/* ---- controllers ---- */

static void pad_power_on(PsxPad *d)
{
    d->analog = d->locked = d->config = d->watched = 0;
    d->idle = 0;
    memset(d->map, 0xFF, sizeof d->map);
    memset(d->rumble, 0, sizeof d->rumble);
}

/* The address byte: the pad looks at its buttons and lays out the answer to a read command. */
static void pad_addressed(PsxPads *p, const PsxPad *d)
{
    int negcon = d->type == PSX_PAD_NEGCON, axes = negcon || d->analog || d->config, halfwords = axes ? 3 : 1;
    unsigned absent = negcon ? 0x0700 : axes ? 0 : 0x0006; /* L3 and R3 are off in digital mode; the triggers of a NeGcon are axes */
    /* Motors mapped to later bytes make the digital answer longer. */
    if (!axes && (d->map[2] & d->map[3]) != 0xFF) halfwords = 2;
    if (!axes && (d->map[4] & d->map[5]) != 0xFF) halfwords = 3;
    p->length = (uint8_t)(3 + 2 * halfwords);
    p->id = (uint8_t)(d->config ? 0xF3 : (negcon ? 0x20 : axes ? 0x70 : 0x40) + halfwords);
    p->reply[0] = (uint8_t)(d->buttons | absent);
    p->reply[1] = (uint8_t)((d->buttons | absent) >> 8);
    for (int i = 0; i < 4; i++) p->reply[2 + i] = axes ? d->axes[i] : 0;
}

/* A configuration command; the answers that depend on its parameter are completed by pad_parameter. */
static void pad_configure(PsxPads *p, const PsxPad *d)
{
    if (p->command == 0x42) return;
    memset(p->reply, 0, sizeof p->reply);
    if (p->command == 0x45) {
        /* a pad of the PlayStation, two modes, the present one, two motors, one combination of them */
        const uint8_t model[6] = {1, 2, d->analog, 2, 1, 0};
        memcpy(p->reply, model, sizeof model);
    } else if (p->command == 0x4D) {
        memcpy(p->reply, d->map, sizeof d->map);
    }
}

/* Parameter n (0-5) of a command, which comes at the same time as p->reply[n] goes out. */
static void pad_parameter(PsxPads *p, PsxPad *d, int n, uint8_t in)
{
    /* what each motor is: function, kind, size of its value, current */
    static const uint8_t motors[2][4] = {{1, 2, 0, 10}, {1, 1, 1, 20}};
    int configuring = p->id == 0xF3;
    if (p->command == 0x42) d->rumble[n] = in;
    if (p->command == 0x43 && n == 0) {
        d->config = configuring ? in != 0 : in == 1;
        d->watched |= d->config;
    }
    if (!configuring) return;
    switch (p->command) {
    case 0x44:
        if (n == 0) {
            if (in < 2) d->analog = in;
            else p->reply[2] = BAD_MODE_ERROR;
            memset(d->map, 0xFF, sizeof d->map);
        } else if (n == 1) {
            d->locked = (in & 3) == 3;
        }
        break;
    case 0x46:
        if (n == 0 && in < 2) memcpy(p->reply + 2, motors[in], 4);
        break;
    case 0x47:
        if (n == 0 && in == 0) p->reply[2] = 2, p->reply[4] = 1;
        break;
    case 0x48:
        if (n == 0 && in < 2) p->reply[4] = 1;
        break;
    case 0x4C:
        if (n == 0 && in < 2) p->reply[3] = in ? 7 : 4;
        break;
    case 0x4D:
        d->map[n] = in;
        break;
    }
}

/* The devices: the byte from the console goes in, the answer to *out. Returns the time until /ACK, 0 for none. */
static int pad_byte(PsxPads *p, PsxPad *d, uint8_t in, uint8_t *out)
{
    int at = p->position;
    if (at == 1) {
        *out = p->id;
        p->command = in;
        if (d->config) {
            if (in < 0x40 || in > 0x4F) return 0;
            pad_configure(p, d);
        } else if (in != 0x42 && !(in == 0x43 && d->type == PSX_PAD_ANALOG)) {
            return 0;
        }
    } else if (at == 2) {
        *out = 0x5A;
    } else {
        *out = p->reply[at - 3];
        pad_parameter(p, d, at - 3, in);
    }
    return at + 1 < p->length ? p->pad_ack : 0;
}

/* ---- memory cards ---- */

static uint8_t *sector_of(const PsxPads *p, const PsxCard *c) { return c->data + p->address * 128; }

/* The checksum byte has arrived: the sector goes to the card, or the write has failed. */
static uint8_t card_store(PsxPads *p, PsxCard *c, uint8_t checksum)
{
    int bad_sector = p->address > 0x3FF;
    if (bad_sector || checksum != p->sum) {
        c->flag |= FLAG_BAD_WRITE;
        return bad_sector ? 0xFF : 0x4E;
    }
    memcpy(sector_of(p, c), p->sector, sizeof p->sector);
    c->flag &= (uint8_t)~(FLAG_NEW | FLAG_BAD_WRITE);
    c->dirty = 1;
    c->writes++;
    return 0x47;
}

static int card_byte(PsxPads *p, PsxCard *c, uint8_t in, uint8_t *out)
{
    static const uint8_t identity[6] = {0x5C, 0x5D, 0x04, 0x00, 0x00, 0x80};
    int at = p->position;
    if (at == 1) {
        *out = c->flag;
        p->command = in;
        return in == 'R' || in == 'W' || in == 'S' ? p->card_ack : 0;
    }
    if (at < 4) {
        *out = at == 2 ? 0x5A : 0x5D;
        return p->card_ack;
    }
    if (p->command == 'S') {
        *out = identity[at - 4];
        return at < 9 ? p->card_ack : 0;
    }
    if (at < 6) { /* the sector number */
        *out = at == 4 ? 0 : p->previous;
        p->address = (uint16_t)(p->address << 8 | in);
        p->sum = at == 4 ? in : p->sum ^ in;
        return p->card_ack;
    }
    if (p->command == 'W') {
        *out = p->previous;
        if (at < 134) p->sector[at - 6] = in, p->sum ^= in;
        else if (at == 134) p->sum = card_store(p, c, in); /* from here on the end byte */
        else *out = at == 135 ? 0x5C : at == 136 ? 0x5D : p->sum;
        return at < 137 ? p->card_ack : 0;
    }
    int bad = p->address > 0x3FF;
    if (at < 8) {
        *out = at == 6 ? 0x5C : 0x5D;
        return p->card_ack + (at == 6 ? p->card_fetch : 0);
    }
    if (at < 10) {
        *out = bad ? 0xFF : at == 8 ? (uint8_t)(p->address >> 8) : (uint8_t)p->address;
        return bad && at == 9 ? 0 : p->card_ack;
    }
    if (at < 138) p->sum ^= *out = sector_of(p, c)[at - 10];
    else *out = at == 138 ? p->sum : 0x47;
    return at < 139 ? p->card_ack : 0;
}

static void checksum(uint8_t *frame)
{
    frame[127] = 0;
    for (int i = 0; i < 127; i++) frame[127] ^= frame[i];
}

void psx_card_format(uint8_t *data)
{
    memset(data, BLANK, PSX_CARD_SIZE);
    memset(data, 0, 36 * 128);
    for (int i = 0; i < 36; i++) {
        uint8_t *frame = data + i * 128;
        if (i == 0) {
            frame[0] = 'M', frame[1] = 'C';
        } else {
            if (i < 16) frame[0] = 0xA0;       /* directory: a free block */
            else memset(frame, 0xFF, 4);       /* list of broken sectors: none */
            frame[8] = frame[9] = 0xFF;        /* no next block */
        }
        checksum(frame);
    }
    memcpy(data + 63 * 128, data, 128); /* the frame that the BIOS writes to as a test */
}

/* ---- the port ---- */

static uint32_t bit_time(const PsxPads *p)
{
    static const uint8_t factor[4] = {1, 1, 16, 64};
    uint32_t time = (uint32_t)p->baud * factor[p->mode & 3];
    return time ? time : 1;
}

/* An interrupt is requested as long as its condition lasts, but only the change of status bit 9 is one. */
static void interrupts(PsxPads *p)
{
    unsigned c = p->control;
    if (p->request) return;
    if (!((c & IRQ_SEND && !p->waiting) || (c & IRQ_RECEIVE && p->received >= QUEUE_IRQ(c)) || (c & IRQ_ACK && p->ack_low)))
        return;
    p->request = 1;
    if (p->irq) p->irq(p->user);
}

static void begin_byte(PsxPads *p)
{
    if (!p->waiting || p->sending || !(p->control & SEND || p->enabled)) return;
    p->out = p->next_out;
    p->waiting = p->enabled = 0;
    p->sending = 8 * (int64_t)bit_time(p) + BYTE_EXTRA;
}

/* The byte p->out has gone to whatever is selected; returns the one that came back. */
static uint8_t exchange(PsxPads *p)
{
    uint8_t in = 0xFF; /* nobody drives the line */
    int port = PORT(p->control), delay = 0;
    PsxPad *pad = &p->pad[port];
    if (p->device == NOBODY) {
        p->device = FINISHED;
        if (p->out == 0x01 && pad->type != PSX_PAD_NONE) {
            p->device = PAD;
            pad_addressed(p, pad);
            delay = p->pad_ack;
        } else if (p->out == 0x81 && p->card[port].data) {
            p->device = CARD;
            delay = p->card_ack;
        }
    } else if (p->device == PAD) {
        delay = pad_byte(p, pad, p->out, &in);
    } else if (p->device == CARD) {
        delay = card_byte(p, &p->card[port], p->out, &in);
    }
    p->position++;
    p->previous = p->out;
    p->ack_wait = delay;
    if (!delay) p->device = FINISHED;
    return in;
}

static void end_byte(PsxPads *p)
{
    int selected = (p->control & SELECT) != 0;
    uint8_t in = selected ? exchange(p) : 0xFF;
    if (selected || p->control & RECEIVE) {
        /* All free places take the byte, the last one also when the queue is full. */
        for (int i = p->received < 8 ? p->received : 7; i < 8; i++) p->queue[i] = in;
        if (p->received < 8) p->received++;
        p->control &= (uint16_t)~RECEIVE;
    }
    begin_byte(p);
}

/* The device that was selected lets go of the lines. */
static void deselect(PsxPads *p)
{
    p->device = NOBODY;
    p->position = 0;
    p->ack_wait = p->ack_low = 0;
}

static void control(PsxPads *p, uint16_t value)
{
    unsigned lines = SELECT | 0x2000u, change = p->control ^ value;
    if (value & RESET) {
        p->mode = p->control = p->baud = 0;
        p->request = p->waiting = p->enabled = p->received = 0;
        p->sending = 0;
        p->clock = 0;
        deselect(p);
        return;
    }
    p->control = value & CONTROL_BITS;
    if (change & lines) {
        deselect(p);
        if (value & SELECT) {
            PsxPad *pad = &p->pad[PORT(value)];
            if (PAD_WATCHDOG > 0 && pad->watched && pad->idle >= PAD_WATCHDOG) pad_power_on(pad);
            pad->idle = 0;
        }
    }
    if (value & ACKNOWLEDGE && (LOW_ACK_REQUESTS_AGAIN || !(value & IRQ_ACK && p->ack_low))) p->request = 0;
    begin_byte(p);
    interrupts(p);
}

/* ---- time ---- */

int64_t psx_pads_next(const PsxPads *p)
{
    int64_t next = INT64_MAX;
    if (p->sending) next = p->sending;
    if (p->ack_wait && p->ack_wait < next) next = p->ack_wait;
    if (p->ack_low && p->ack_low < next) next = p->ack_low;
    return next;
}

void psx_pads_run(PsxPads *p, int64_t cycles)
{
    if (cycles <= 0) return;
    p->clock = (uint32_t)((p->clock + cycles) % bit_time(p));
    for (int port = 0; port < 2; port++)
        if (!(p->control & SELECT) || PORT(p->control) != port) p->pad[port].idle += cycles;
    while (cycles > 0) {
        int64_t step = psx_pads_next(p);
        int sent, ack;
        if (step > cycles) step = cycles;
        cycles -= step;
        sent = p->sending && !(p->sending -= step);
        ack = p->ack_wait && !(p->ack_wait -= step);
        if (p->ack_low) p->ack_low -= step;
        if (ack) p->ack_low = p->device == CARD ? CARD_ACK_LENGTH : PAD_ACK_LENGTH;
        if (ack) interrupts(p); /* before the byte, which can end in the same cycle */
        if (sent) end_byte(p);
        if (sent) interrupts(p);
    }
}

/* ---- registers ---- */

static uint32_t status(const PsxPads *p)
{
    uint32_t bit = bit_time(p), half = bit / 2, timer = p->clock < half ? half - p->clock : bit - p->clock;
    return !p->waiting | (p->received != 0) << 1 | (!p->waiting && !p->sending) << 2 | (p->ack_low != 0) << 7 |
           p->request << 9 | (p->baud ? timer : 0) << 11;
}

uint16_t psx_pads_peek(const PsxPads *p, uint32_t address)
{
    uint32_t v = 0;
    switch (address & 14) {
    case 0: v = p->queue[0] | p->queue[1] << 8; break;
    case 2: v = p->queue[2] | p->queue[3] << 8; break;
    case 4: v = status(p); break;
    case 6: v = status(p) >> 16; break;
    case 8: v = p->mode; break;
    case 10: v = p->control; break;
    case 14: v = p->baud; break;
    }
    return (uint16_t)(address & 1 ? v >> 8 & 0xFF : v);
}

uint16_t psx_pads_read(PsxPads *p, uint32_t address)
{
    uint16_t v = psx_pads_peek(p, address);
    if ((address & 15) == 0) {
        memmove(p->queue, p->queue + 1, 7);
        p->queue[7] = 0;
        if (p->received) p->received--;
    }
    return v;
}

void psx_pads_write(PsxPads *p, uint32_t address, uint16_t value)
{
    if (address & 1) value = (uint16_t)(value << 8); /* the CPU shifts, the register takes all its bits */
    switch (address & 14) {
    case 0:
        p->next_out = (uint8_t)value;
        p->waiting = 1;
        p->enabled = (p->control & SEND) != 0;
        begin_byte(p);
        interrupts(p);
        break;
    case 8:
        p->mode = value & MODE_BITS;
        p->clock = 0;
        break;
    case 10:
        control(p, value);
        break;
    case 14:
        p->baud = value;
        p->clock = 0;
        break;
    }
}

/* ---- the caller's side ---- */

/* A device that is changed in the middle of its transfer is silent for the rest of it. */
static void interrupt_transfer(PsxPads *p, int port, int device)
{
    if (p->device != device || PORT(p->control) != port) return;
    p->device = FINISHED;
    p->ack_wait = p->ack_low = 0;
}

void psx_pads_reset(PsxPads *p)
{
    PsxPads old = *p;
    memset(p, 0, sizeof *p);
    p->irq = old.irq, p->user = old.user;
    p->pad_ack = old.pad_ack ? old.pad_ack : PAD_ACK_DELAY;
    p->card_ack = old.card_ack ? old.card_ack : CARD_ACK_DELAY;
    p->card_fetch = old.card_ack ? old.card_fetch : CARD_READ_DELAY;
    for (int port = 0; port < 2; port++) {
        PsxPad *pad = &p->pad[port];
        pad->type = old.pad[port].type;
        pad->buttons = old.pad[port].buttons;
        memcpy(pad->axes, old.pad[port].axes, sizeof pad->axes);
        pad_power_on(pad);
        p->card[port].data = old.card[port].data;
        p->card[port].dirty = old.card[port].dirty;
        p->card[port].writes = old.card[port].writes;
        p->card[port].flag = FLAG_NEW;
    }
}

void psx_pads_connect(PsxPads *p, int port, int type)
{
    PsxPad *pad = &p->pad[port & 1];
    if (pad->type == type) return;
    interrupt_transfer(p, port & 1, PAD);
    pad->type = (uint8_t)type;
    pad->buttons = 0xFFFF;
    memset(pad->axes, type == PSX_PAD_NEGCON ? 0 : 0x80, sizeof pad->axes);
    pad->axes[0] = 0x80;
    pad_power_on(pad);
}

void psx_pads_input(PsxPads *p, int port, uint16_t buttons, const uint8_t axes[4])
{
    p->pad[port & 1].buttons = buttons;
    memcpy(p->pad[port & 1].axes, axes, 4);
}

void psx_pads_analog(PsxPads *p, int port, int on)
{
    PsxPad *pad = &p->pad[port & 1];
    if (pad->type != PSX_PAD_ANALOG || pad->locked || pad->analog == (on != 0)) return;
    pad->analog = on != 0;
    memset(pad->map, 0xFF, sizeof pad->map); /* the button also takes the motors away from the game */
}

void psx_pads_card(PsxPads *p, int port, uint8_t *data)
{
    interrupt_transfer(p, port & 1, CARD);
    p->card[port & 1] = (PsxCard){.data = data, .flag = FLAG_NEW};
}
