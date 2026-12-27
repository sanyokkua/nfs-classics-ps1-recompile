/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The CD drive against the rules of the hardware documentation, with a made-up disc and values worked out by hand. */
#include "../hw/cd.h"
#include <stdio.h>
#include <string.h>

static int checks, faults;
static PsxCd c, twin;
static PsxCdDisc disc;
static int rises, level_now;

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %lld (%llXh), expected %lld (%llXh)\n", line, what, (long long)got, (long long)got & 0xFFFFFFFF,
           (long long)want, (long long)want & 0xFFFFFFFF);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))
#define NEAR(what, low, high) (v_ = (int64_t)(what), equal(__LINE__, #what " in range", v_ >= (low) && v_ <= (high), 1))
static int64_t v_;

/* ---- the disc: track 1 data 0-1049, track 2 audio from 1200 with a pregap of 150, track 3 audio 2000-2599 ---- */

enum { BAD = 40, FORM2 = 50, MODE1 = 60, XA = 100, AUDIO = 1200, LAST = 2000, OUT = 2600 };
static uint8_t special[PSX_CD_RAW - 16]; /* subheader and data of the sectors from XA on */

static int read_disc(void *user, int32_t lba, uint8_t raw[PSX_CD_RAW])
{
    (void)user;
    if (lba < 0 || lba >= OUT) EQ(lba, 0);
    if (lba == BAD) return 0;
    if (lba >= AUDIO - 150) {
        for (int i = 0; i < 588; i++) {
            int l = lba < AUDIO ? 0 : lba, r = lba < AUDIO ? 0 : -2 * lba;
            raw[i * 4] = (uint8_t)l, raw[i * 4 + 1] = (uint8_t)(l >> 8), raw[i * 4 + 2] = (uint8_t)r;
            raw[i * 4 + 3] = (uint8_t)(r >> 8);
        }
        return 1;
    }
    int at = lba + 150;
    memset(raw, 0xFF, 12), raw[0] = raw[11] = 0;
    raw[12] = 0, raw[13] = (uint8_t)(at / 75 / 10 * 16 + at / 75 % 10), raw[14] = (uint8_t)(at % 75 / 10 * 16 + at % 75 % 10);
    raw[15] = lba == MODE1 ? 1 : 2;
    for (int i = 16; i < PSX_CD_RAW; i++) raw[i] = (uint8_t)(lba + i * 3);
    if (lba == MODE1) return 1;
    raw[16] = 1, raw[17] = 2, raw[18] = lba == FORM2 ? 0x20 : 0x08, raw[19] = 0;
    if (lba >= XA) memcpy(raw + 16, special, sizeof special), raw[17] = (uint8_t)(lba & 3);
    return 1;
}

/* ---- the console's side ---- */

static void put(int bank, int reg, int v) { psx_cd_write(&c, 0x1F801800, (uint8_t)bank),
    psx_cd_write(&c, 0x1F801800 + (uint32_t)reg, (uint8_t)v); }
static int get(int bank, int reg) { return psx_cd_write(&c, 0x1F801800, (uint8_t)bank),
    psx_cd_read(&c, 0x1F801800 + (uint32_t)reg); }
static int cause(void) { return get(1, 3) & 7; }
static int hsts(void) { return psx_cd_peek(&c, 0x1F801800); }

static void line(void *user, int level)
{
    (void)user;
    rises += level && !level_now;
    level_now = level;
}

static void reset(void)
{
    c.irq = line, c.user = &c;
    rises = level_now = 0;
    psx_cd_insert(&c, &disc);
    psx_cd_reset(&c);
    put(1, 2, 0x1F);
}

static uint8_t answer[16];
static int answers;
static int64_t waited;

/* Runs to the next interrupt, takes its answer and acknowledges it. */
static int hold(void)
{
    int64_t from = c.now;
    while (!cause()) {
        int64_t next = psx_cd_next(&c);
        if (next == INT64_MAX) return 0;
        psx_cd_run(&c, next);
    }
    waited = c.now - from;
    memset(answer, 0, sizeof answer);
    for (answers = 0; answers < 16 && hsts() & 0x20; answers++) answer[answers] = (uint8_t)get(1, 1);
    return cause();
}
static int wait(void)
{
    int n = hold();
    put(1, 3, 0x1F);
    return n;
}

static void send(int command, int count, const uint8_t *p)
{
    for (int i = 0; i < count; i++) put(0, 2, p[i]);
    put(0, 1, command);
}
#define SEND(command, ...) send(command, sizeof((uint8_t[]){0, __VA_ARGS__}) - 1, (uint8_t[]){0, __VA_ARGS__} + 1)
#define DO(cause, command, ...) (SEND(command, __VA_ARGS__), EQ(wait(), cause))

static void answered(int lineno, int count, const uint8_t *want)
{
    equal(lineno, "the length of the answer", answers, count);
    for (int i = 0; i < count; i++) equal(lineno, "a byte of the answer", answer[i], want[i]);
}
#define ANSWER(...) answered(__LINE__, sizeof((uint8_t[]){__VA_ARGS__}), (uint8_t[]){__VA_ARGS__})
#define FAILS(command, stat, code, ...) (SEND(command, __VA_ARGS__), EQ(wait(), 5), ANSWER(stat, code))

static void setloc(int lba)
{
    int at = lba + 150, m = at / 4500, s = at / 75 % 60, f = at % 75;
    DO(3, 0x02, (uint8_t)(m / 10 * 16 + m % 10), (uint8_t)(s / 10 * 16 + s % 10), (uint8_t)(f / 10 * 16 + f % 10));
}
static void start_read(int mode, int lba)
{
    DO(3, 0x0E, (uint8_t)mode);
    setloc(lba);
    DO(3, 0x06);
}
/* The sector in the CPU's window, from the time in its header; whole sectors only. */
static int sector_seen(void)
{
    put(0, 3, 0), put(0, 3, 0x80);
    uint32_t w = psx_cd_dma_read(&c);
    int s = w >> 8 & 0xFF, f = w >> 16 & 0xFF;
    return ((s >> 4) * 10 + (s & 15)) * 75 + (f >> 4) * 10 + (f & 15) - 150;
}

/* ---- tests ---- */

static void registers(void)
{
    memset(&c, 0, sizeof c);
    reset();
    EQ(hsts() & 0xFC, 0x18), EQ(psx_cd_next(&c), INT64_MAX);
    for (int bank = 0; bank < 4; bank++) EQ(get(bank, 0) & 3, bank), EQ(get(bank, 3), bank & 1 ? 0xE0 : 0xFF);
    for (int i = 0; i < 16; i++) EQ(hsts() >> 3 & 3, i ? 2 : 3), put(0, 2, i);
    EQ(hsts() >> 3 & 3, 0), put(0, 2, 0), EQ(hsts() >> 3 & 3, 2); /* the 17th */
    put(1, 3, 0x40), EQ(hsts() >> 3 & 3, 3);
    /* The answer: read past its end the bytes are 0, then the same 16 come again; the ready bit goes wrong. */
    SEND(0x19, 0x20);
    EQ(hsts() >> 7, 1), EQ(cause(), 0);
    while (!cause()) psx_cd_run(&c, 100);
    EQ(level_now, 1), EQ(rises, 1), EQ(hsts() >> 7, 0), EQ(hsts() >> 3 & 1, 1);
    static const int version[4] = {0x97, 0x01, 0x10, 0xC2};
    for (int round = 0; round < 2; round++)
        for (int i = 0; i < 16; i++) {
            EQ(hsts() >> 5 & 1, round || i != 4);
            EQ(psx_cd_peek(&c, 0x1F801801), i < 4 ? version[i] : 0), EQ(get(i & 3, 1), i < 4 ? version[i] : 0);
        }
    /* Parts of an interrupt can be acknowledged; the mask holds the line back */
    put(1, 3, 1), EQ(cause(), 2), EQ(level_now, 1);
    put(1, 2, 5), EQ(level_now, 0), put(1, 2, 7), EQ(level_now, 1), EQ(rises, 2);
    put(1, 3, 2), EQ(cause(), 0), EQ(level_now, 0), EQ(hsts() >> 5 & 1, 1);
    /* The sound map's request alone */
    put(1, 2, 0x1F), put(0, 3, 0x20), EQ(get(1, 3), 0xF0), EQ(level_now, 1), put(1, 3, 0x10), EQ(level_now, 0);
}

static void simple_commands(void)
{
    reset();
    DO(3, 0x01), ANSWER(0x02), NEAR(waited, 0x4A73, 0x3115B);
    DO(3, 0x0D, 7, 9), ANSWER(0x02), DO(3, 0x0E, 0xA0), ANSWER(0x02);
    DO(3, 0x0F), ANSWER(0x02, 0xA0, 0, 7, 9);
    DO(3, 0x13), ANSWER(0x02, 0x01, 0x03);
    DO(3, 0x14, 0), ANSWER(0x02, 0x00, 0x36);  /* 2600 + 150 = 36 s 50 */
    DO(3, 0x14, 1), ANSWER(0x02, 0x00, 0x02);
    DO(3, 0x14, 2), ANSWER(0x02, 0x00, 0x18);
    DO(3, 0x14, 3), ANSWER(0x02, 0x00, 0x28);  /* 28 s 50 */
    FAILS(0x14, 0x03, 0x10, 4), FAILS(0x14, 0x03, 0x10, 0x0A);
    DO(3, 0x0B), DO(3, 0x0C);
    DO(3, 0x1A), ANSWER(0x02), EQ(wait(), 2), ANSWER(0x02, 0, 0x20, 0, 'S', 'C', 'E', 'E');
    DO(3, 0x1D, 1, 2), EQ(wait(), 2), ANSWER(0x01, 0, 2, 0, 0, 0, 0, 0x00, 0x18, 0x00, 0);
    DO(3, 0x1D, 1, 0xA2), EQ(wait(), 2), ANSWER(0x01, 0, 0xA2, 0, 0, 0, 0, 0x00, 0x36, 0x50, 0);
    DO(3, 0x1D, 1, 0xA0), EQ(wait(), 2), ANSWER(0x41, 0, 0xA0, 0, 0, 0, 0, 0x01, 0x20, 0x00, 0);
    DO(3, 0x1E), ANSWER(0x02), EQ(wait(), 2), ANSWER(0x02);
    DO(3, 0x1D, 1, 9), EQ(wait(), 5), ANSWER(0x06, 4), EQ(wait(), 5), ANSWER(0x04, 0x40);
    DO(3, 0x01), ANSWER(0x00);
    /* A disc without data */
    PsxCdDisc other = disc;
    other.track[0].audio = 1, other.region = 'A';
    reset(), psx_cd_insert(&c, &other);
    DO(3, 0x1A), EQ(wait(), 5), ANSWER(0x0A, 0x90, 0, 0, 0, 0, 0, 0);
}

static void errors(void)
{
    static const uint8_t none[] = {0x00, 0x17, 0x18, 0x1F, 0x20, 0x4F, 0x60, 0xFF};
    static const uint8_t counts[0x20] = {[2] = 3, [0x0D] = 2, [0x0E] = 1, [0x12] = 1, [0x14] = 1, [0x1D] = 2};
    reset();
    for (int i = 0; i < 8; i++) FAILS(none[i], 0x03, 0x40);
    for (int n = 1; n < 0x1F; n++) { /* one parameter too many */
        if (n == 0x17 || n == 0x18 || n == 0x19 || n == 0x1C) continue;
        static const uint8_t p[4] = {1, 1, 1, 1};
        send(n, n == 3 ? 2 : counts[n] + 1, p), EQ(wait(), 5), ANSWER(0x03, 0x20);
        if (counts[n]) send(n, counts[n] - 1, p), EQ(wait(), 5), ANSWER(0x03, 0x20);
    }
    FAILS(0x02, 0x03, 0x10, 0x00, 0x60, 0x00), FAILS(0x02, 0x03, 0x10, 0x00, 0x02, 0x75),
        FAILS(0x02, 0x03, 0x10, 0x0A, 0x02, 0x00);
    FAILS(0x12, 0x03, 0x10, 0), FAILS(0x19, 0x03, 0x10, 0x0F), FAILS(0x07, 0x03, 0x20);
    FAILS(0x04, 0x03, 0x80), FAILS(0x05, 0x03, 0x80), FAILS(0x10, 0x03, 0x80);
    /* An unknown command leaves its parameters for the next one */
    FAILS(0x1F, 0x03, 0x40, 1), EQ(hsts() >> 3 & 1, 0), DO(3, 0x14), ANSWER(0x02, 0x00, 0x02);
    /* A command written too early replaces the one before, and there is one answer */
    SEND(0x01), psx_cd_run(&c, 1000), SEND(0x0F), EQ(wait(), 3), EQ(answers, 5), EQ(wait(), 0);
    /* After Init has cleared the busy bit, it is still deaf */
    SEND(0x0A);
    while (hsts() & 0x80) psx_cd_run(&c, 100);
    EQ(cause(), 0), SEND(0x0F), EQ(wait(), 3), ANSWER(0x02), EQ(wait(), 2), ANSWER(0x02), EQ(wait(), 0);
    /* A command with an interrupt waiting is taken after the acknowledge */
    SEND(0x01), EQ(hold(), 3), SEND(0x0F), psx_cd_run(&c, 10000000), EQ(cause(), 3), EQ(hsts() >> 7, 1);
    put(1, 3, 7), EQ(psx_cd_next(&c) >= 13547 && psx_cd_next(&c) <= 47417, 1), EQ(wait(), 3), EQ(answers, 5);
    /* The next command cancels an owed second answer, but not GetID's */
    DO(3, 0x08), DO(3, 0x01), EQ(wait(), 0);
    reset(), DO(3, 0x1A), SEND(0x0F), EQ(wait(), 2), EQ(answers, 8), EQ(wait(), 3), EQ(answers, 5);
}

static void reading(void)
{
    for (int twice = 0; twice < 2; twice++) {
        int period = twice ? 225792 : 451584;
        reset();
        start_read(twice * 0x80 | 0x20, 10), ANSWER(0x02);
        DO(3, 0x01), ANSWER(0x42), FAILS(0x10, 0x43, 0x80);
        for (int i = 0; i < 6; i++) {
            int64_t before = c.now;
            EQ(hold(), 1), ANSWER(0x22);
            if (i == 1) NEAR(c.now - before, period - 1, period);
            EQ(psx_cd_data_ready(&c), 0), EQ(hsts() >> 6 & 1, 0);
            put(0, 3, 0x80), EQ(psx_cd_data_ready(&c), 0x924 / 4), EQ(hsts() >> 6 & 1, 1);
            EQ(psx_cd_dma_read(&c), 0x02000200 + ((uint32_t)(0x10 + i) << 16)); /* 00:02:10 mode 2 */
            EQ(psx_cd_dma_read(&c), 0x00080201);
            put(0, 3, 0), put(1, 3, 7);
        }
        DO(3, 0x10), ANSWER(0x00, 0x02, 0x15, 0x02, 1, 2, 8, 0);
        DO(3, 0x11), ANSWER(0x01, 0x01, 0x00, 0x00, 0x15, 0x00, 0x02, 0x15);
        DO(3, 0x09), ANSWER(0x22), EQ(wait(), 2), ANSWER(0x02), NEAR(waited, (twice ? 0x10477A : 0x20EAEF),
            (twice ? 0x11B302 : 0x216E3C));
        EQ(wait(), 0);
        DO(3, 0x09), EQ(wait(), 2), NEAR(waited, 0x1D25, 0xC000);
        /* Without a new Setloc it goes on one sector before the last */
        DO(3, 0x1B), EQ(wait(), 1), EQ(sector_seen(), 14), EQ(wait(), 1), EQ(sector_seen(), 15);
        DO(3, 0x06), EQ(wait(), 1), EQ(sector_seen(), 16); /* already reading: no change */
        setloc(30), EQ(wait(), 1), EQ(sector_seen(), 17);  /* nor does Setloc alone */
        DO(3, 0x06), EQ(wait(), 1), EQ(sector_seen(), 30);
        DO(3, 0x08), ANSWER(0x02), EQ(wait(), 2), ANSWER(0x00), NEAR(waited, (twice ? 0x184476B : 0xC3BC41),
            (twice ? 0x192B306 : 0xDA554D));
        DO(3, 0x08), EQ(wait(), 2), DO(3, 0x07), ANSWER(0x00), EQ(wait(), 2), ANSWER(0x02);
    }
}

/* psx_cd_speed: data comes faster, but only when the last sector was read; XA keeps its speed */
static void hurry(void)
{
    enum { NORMAL = 225792, QUICK = NORMAL / 4 };
    for (int how = 0; how < 3; how++) { /* 0 reads all, 1 leaves the data, 2 XA */
        reset();
        psx_cd_speed(&c, 4), psx_cd_reset(&c), put(1, 2, 0x1F);
        start_read(0x80 | 0x20 | (how == 2) * 0x40, 10);
        for (int i = 0; i < 5; i++) {
            int64_t from = c.now;
            EQ(hold(), 1);
            if (i) NEAR(c.now - from, how ? NORMAL - 1 : QUICK - 1, how ? NORMAL : QUICK);
            EQ(sector_seen(), 10 + i);
            if (how != 1) while (psx_cd_data_ready(&c)) psx_cd_dma_read(&c);
            put(1, 3, 0x1F);
        }
        psx_cd_speed(&c, 1);
    }
    /* A command that is not answered yet, and an interrupt that is not acknowledged, hold the next sector back */
    reset();
    psx_cd_speed(&c, 16);
    start_read(0x80 | 0x20, 10);
    EQ(hold(), 1), EQ(sector_seen(), 10);
    while (psx_cd_data_ready(&c)) psx_cd_dma_read(&c);
    psx_cd_run(&c, 100000), EQ(c.head, 10), put(1, 3, 0x1F);
    SEND(0x10), EQ(wait(), 3), EQ(answer[2], 0x10), EQ(c.head, 10);
    psx_cd_speed(&c, 1);
}

static void data_port(void)
{
    reset(), start_read(0, 10), EQ(hold(), 1);
    EQ(get(0, 2), 0); /* nothing requested */
    put(0, 3, 0x80), EQ(psx_cd_data_ready(&c), 0x200);
    for (int i = 0; i < 0x800; i++) {
        EQ(psx_cd_peek(&c, 0x1F801802), (10 + (24 + i) * 3) & 0xFF), EQ(get(0, 2), (10 + (24 + i) * 3) & 0xFF);
        if (i == 5) put(0, 3, 0x80); /* in the middle: no effect */
    }
    EQ(hsts() >> 6 & 1, 0);
    for (int i = 0; i < 9; i++) EQ(get(0, 2), (10 + (24 + 0x7F8) * 3) & 0xFF);
    put(0, 3, 0x80), EQ(get(0, 2), (10 + 24 * 3) & 0xFF); /* the same sector again */
    put(0, 3, 0), EQ(psx_cd_data_ready(&c), 0);
    /* Mode 1 has no subheader; bit 4 is for Form 2, otherwise the window stays */
    put(1, 3, 7), start_read(0, MODE1), EQ(wait(), 1), put(0, 3, 0x80), EQ(get(0, 2), (MODE1 + 16 * 3) & 0xFF);
    put(0, 3, 0), start_read(0x10, FORM2), EQ(wait(), 1), ANSWER(0x22), put(0, 3, 0x80), EQ(psx_cd_data_ready(&c), 0x918 / 4);
    EQ(get(0, 2), (FORM2 + 24 * 3) & 0xFF), put(0, 3, 0);
    EQ(wait(), 1), ANSWER(0x2A), put(0, 3, 0x80), EQ(get(0, 2), (FORM2 + 24 * 3) & 0xFF);
    /* A bad sector: ReadS tells and goes on, ReadN tries for long */
    setloc(BAD), DO(3, 0x1B), EQ(wait(), 1), ANSWER(0x2E, 0x04), EQ(wait(), 1), ANSWER(0x2A);
    start_read(0, BAD), EQ(wait(), 5), ANSWER(0x06, 0x04), NEAR(waited / 33868800, 30, 51), DO(3, 0x01), ANSWER(0x00);
}

/* psx-spx, "Sector Buffer Test Cases": sector 0 is taken, the others wait for so many sectors. */
static void overrun(void)
{
    static const struct { int delay, seen[4]; } cases[] = {{0, {1, 2, 3, 4}}, {6, {1, 6, 7, 8}}, {11, {9, 11, 12, 13}}};
    for (int i = 0; i < 3; i++) {
        reset(), start_read(0x20, 0), EQ(wait(), 1), EQ(sector_seen(), 0);
        psx_cd_run(&c, cases[i].delay * 451584LL + (cases[i].delay ? 1000 : 0));
        for (int k = 0; k < 4; k++) EQ(wait(), 1), EQ(sector_seen(), cases[i].seen[k]);
    }
    /* "Sector Buffer VS GetlocL": the oldest sector first, then the newest header, then that sector */
    reset(), start_read(0x20, 0), EQ(wait(), 1), psx_cd_run(&c, 6 * 451584 + 1000);
    SEND(0x10), psx_cd_run(&c, 100000), EQ(wait(), 1), EQ(sector_seen(), 1), EQ(wait(), 3), EQ(answer[2], 0x06), EQ(wait(), 1),
        EQ(sector_seen(), 6);
    /* "VS Pause": the oldest sector, then nothing but Pause's answers */
    reset(), start_read(0x20, 0), EQ(wait(), 1), psx_cd_run(&c, 6 * 451584 + 1000);
    SEND(0x09), psx_cd_run(&c, 100000), EQ(wait(), 1), EQ(wait(), 3), ANSWER(0x22), EQ(wait(), 2), ANSWER(0x02), EQ(wait(), 0);
}

static void seeks(void)
{
    reset(), setloc(16), DO(3, 0x15), ANSWER(0x02), DO(3, 0x01), ANSWER(0x42);
    reset(), setloc(16), DO(3, 0x15), EQ(wait(), 2), ANSWER(0x02);
    int64_t near = waited;
    DO(3, 0x10), EQ(answer[2], 0x16), DO(3, 0x06), EQ(wait(), 1), DO(3, 0x10), EQ(answer[2], 0x16);
    setloc(1000), DO(3, 0x15), FAILS(0x09, 0x43, 0x80), EQ(wait(), 0), EQ(c.head, 1000); /* the seek goes on */
    setloc(16), DO(3, 0x15), EQ(wait(), 2), EQ(waited > near, 1);
    /* SeekP finds audio tracks, SeekL only with Setmode bit 0 */
    setloc(AUDIO + 80), DO(3, 0x16), EQ(wait(), 2), DO(3, 0x11), ANSWER(0x02, 0x01, 0x00, 0x01, 0x05, 0x00, 0x19, 0x05);
    FAILS(0x10, 0x03, 0x80);
    setloc(AUDIO - 8), DO(3, 0x16), EQ(wait(), 2), DO(3, 0x11), ANSWER(0x02, 0x00, 0x00, 0x00, 0x07, 0x00, 0x17, 0x67);
    setloc(-150 + 142), DO(3, 0x16), EQ(wait(), 2), DO(3, 0x11), ANSWER(0x01, 0x00, 0x00, 0x00, 0x07, 0x00, 0x01, 0x67);
    setloc(OUT + 76), DO(3, 0x16), EQ(wait(), 2), DO(3, 0x11), ANSWER(0xAA, 0x01, 0x00, 0x01, 0x01, 0x00, 0x37, 0x51);
    setloc(AUDIO), DO(3, 0x0E, 1), DO(3, 0x15), EQ(wait(), 2), DO(3, 0x0E, 0);
    setloc(AUDIO), DO(3, 0x15), EQ(wait(), 5), ANSWER(0x06, 0x04), NEAR(waited / 3386880, 37, 85);
    start_read(0, AUDIO), EQ(wait(), 5), ANSWER(0x06, 0x04), DO(3, 0x01), ANSWER(0x00);
    DO(3, 0x0A), EQ(wait(), 2), ANSWER(0x02);
    setloc(74 * 4500), DO(3, 0x16), EQ(wait(), 5), ANSWER(0x06, 0x10);
    DO(3, 0x0A), EQ(wait(), 2), DO(3, 0x12, 1), EQ(wait(), 2), ANSWER(0x02);
    DO(3, 0x12, 2), EQ(wait(), 5), ANSWER(0x06, 0x40), EQ(wait(), 5), ANSWER(0x06, 0x40), EQ(wait(), 0);
    reset(), start_read(0, 0), EQ(wait(), 1), FAILS(0x12, 0x23, 0x80, 1);
}

static void init_and_shell(void)
{
    reset(), DO(3, 0x0E, 0xC8), start_read(0xC8, 5);
    DO(3, 0x0A), NEAR(waited, 69456, 200000), EQ(wait(), 2), ANSWER(0x02), NEAR(waited, 138448, 600632), EQ(wait(), 0);
    DO(3, 0x0F), EQ(answer[1], 0x20);
    DO(3, 0x0A), DO(3, 0x0A), EQ(wait(), 2), EQ(wait(), 0);
    DO(3, 0x0D, 1, 2), DO(3, 0x1C, 1, 2, 3), psx_cd_run(&c, 0x400000), DO(3, 0x01), ANSWER(0x02), DO(3, 0x0F), EQ(answer[3], 0);

    /* The shell opens while it reads, a disc comes in, and the console watches with Nop */
    reset(), start_read(0, 5), EQ(wait(), 1), psx_cd_shell(&c, 1), EQ(wait(), 5), ANSWER(0x16, 0x08);
    psx_cd_run(&c, 34000000), DO(3, 0x01), ANSWER(0x10), DO(3, 0x01), ANSWER(0x10);
    FAILS(0x02, 0x11, 0x80, 0xFF, 0xFF, 0xFF), FAILS(0x06, 0x11, 0x80), FAILS(0x1A, 0x11, 0x80), DO(3, 0x0E, 0x80);
    DO(3, 0x0A), EQ(wait(), 2), ANSWER(0x10), EQ(waited < 33869, 1);
    psx_cd_insert(&c, 0), psx_cd_shell(&c, 0), EQ(wait(), 0);
    DO(3, 0x0F), EQ(answer[0], 0x10), DO(3, 0x01), ANSWER(0x10), DO(3, 0x01), ANSWER(0x00);
    DO(3, 0x1A), EQ(wait(), 5), ANSWER(0x08, 0x40, 0, 0, 0, 0, 0, 0), FAILS(0x13, 0x01, 0x80), FAILS(0x07, 0x01, 0x80);
    psx_cd_shell(&c, 1), psx_cd_insert(&c, &disc), EQ(wait(), 0), psx_cd_shell(&c, 0), DO(3, 0x01), ANSWER(0x10);
    FAILS(0x1A, 0x01, 0x80), FAILS(0x06, 0x01, 0x40), psx_cd_run(&c, 34000000), FAILS(0x1A, 0x03, 0x80);
    psx_cd_run(&c, 68000000), DO(3, 0x1A), EQ(wait(), 2), EQ(answers, 8);
    /* The decoder's reset: no answer, everything as after power on */
    DO(3, 0x0D, 1, 2), SEND(0x01), put(1, 3, 0x80), EQ(get(0, 3), 0xE0), EQ(wait(), 0), put(1, 2, 0x1F), DO(3, 0x0F),
        EQ(answer[3], 0);
}

/* ---- sound ---- */

static int16_t out[2];
static void sample(int n)
{
    while (n-- > 0) psx_cd_run(&c, 768), psx_cd_audio(&c, out);
}
/* The same, and takes every interrupt; counts those of one kind. */
static int listen(int n, int kind)
{
    int count = 0;
    while (n-- > 0) {
        sample(1);
        if (cause()) count += hold() == kind, put(1, 3, 7);
    }
    return count;
}

static void playing(void)
{
    reset(), DO(3, 0x03, 2), ANSWER(0x02), DO(3, 0x01), ANSWER(0x42), FAILS(0x04, 0x43, 0x80);
    EQ(listen(588 * 20, 1), 0), DO(3, 0x01), ANSWER(0x82), FAILS(0x10, 0x83, 0x80);
    /* Reports: absolute time at 00, 20, 40, 60, time in the track at the others; the peak of one side */
    reset(), DO(3, 0x0E, 4), setloc(AUDIO), DO(3, 0x03);
    EQ(wait(), 1), ANSWER(0x82, 0x02, 0x01, 0x00, 0x18, 0x00, 0xB0, 0x04);       /* left, 1200 */
    EQ(wait(), 1), ANSWER(0x82, 0x02, 0x01, 0x00, 0x80, 0x10, 0xBA, 0x04), NEAR(waited, 4515839, 4515841);
    EQ(wait(), 1), ANSWER(0x82, 0x02, 0x01, 0x00, 0x18, 0x20, 0xC4, 0x04);
    for (int i = 0; i < 5; i++) EQ(wait(), 1);
    ANSWER(0x82, 0x02, 0x01, 0x00, 0x80, 0x70, 0xF6, 0x04);
    EQ(wait(), 1), ANSWER(0x82, 0x02, 0x01, 0x00, 0x19, 0x00, 0xF6, 0x89); /* right: 2 * 1275, and the bit */
    /* Forward and Backward: a report for each sector, 10 sectors apart */
    DO(3, 0x04), EQ(wait(), 1), EQ(wait(), 1);
    int before = c.head;
    EQ(wait(), 1), EQ(c.head, before + 10), DO(3, 0x05), EQ(wait(), 1), EQ(wait(), 1), before = c.head, EQ(wait(), 1),
        EQ(c.head, before - 10);
    DO(3, 0x03), before = c.next, psx_cd_run(&c, 451584 * 3), EQ(c.head - before <= 3, 1);
    DO(3, 0x09), EQ(wait(), 2), ANSWER(0x02);
    before = c.next, DO(3, 0x03), psx_cd_run(&c, 330000 + 460000), EQ(c.head, before); /* goes on where it was */

    /* Autopause at the end of the track, and again at once */
    reset(), DO(3, 0x0E, 2), setloc(LAST - 5), DO(3, 0x03), EQ(wait(), 4), ANSWER(0x02), EQ(c.head, LAST - 1);
    DO(3, 0x11), EQ(answer[0], 0x02), DO(3, 0x03), EQ(wait(), 4), EQ(c.head, LAST - 1);
    DO(3, 0x03, 0x99), psx_cd_run(&c, 1000000), EQ(c.playing, 3); /* no such track: the last */
    /* Without it the disc plays to its end */
    reset(), setloc(LAST - 5), DO(3, 0x03), EQ(wait(), 4), ANSWER(0x00), EQ(waited / 451584 >= 605, 1), DO(3, 0x01), ANSWER(0x00);
    /* A data track is silent */
    reset(), DO(3, 0x03, 1), sample(3000), EQ(c.playing, 1), EQ(out[0], 0), EQ(out[1], 0);
    /* Read with Setmode bit 0 plays an audio track and sends no data */
    reset(), start_read(1, AUDIO), EQ(listen(588 * 8, 1), 0), DO(3, 0x01), ANSWER(0x22), EQ(out[0] > 1000, 1);
}

static void volumes(int l_to_l, int l_to_r, int r_to_r, int r_to_l)
{
    put(2, 2, l_to_l), put(2, 3, l_to_r), put(3, 1, r_to_r), put(3, 2, r_to_l), put(3, 3, 0x20);
}

/* Fills the queue with a level that does not move, and lets the filters settle. */
static void constant(int kind, int l, int r)
{
    c.sounds = 1, c.sound_first = 0;
    PsxCdSound *s = &c.sound[0];
    s->kind = (uint8_t)kind, s->stereo = 1, s->emphasis = 0, s->count = 4000, s->next = 0;
    for (int i = 0; i < 4000; i += 2) s->sample[i] = (int16_t)l, s->sample[i + 1] = (int16_t)r;
    for (int i = 0; i < 100; i++) psx_cd_audio(&c, out);
}

static void output(void)
{
    /* psx-spx: a level of 7FFFh comes out as 30292 (CD audio), 29670-29729 (XA), and at most as 31870 */
    reset(), constant(2, 0x7FFF, 0), EQ(out[0], 30292), EQ(out[1], 0);
    constant(0, 0, 0x7FFF), EQ(out[0], 0), NEAR(out[1], 29670, 29729);
    volumes(0xFF, 0, 0xFF, 0), constant(2, 0x7FFF, 0x7FFF), EQ(out[0], 31870), constant(0, 0x7FFF, -0x8000), EQ(out[0], 31870),
        NEAR(out[1], -31880, -31870);
    volumes(0x40, 0x40, 0x40, 0x40), constant(2, 0x7FFF, 0), NEAR(out[0], 15140, 15150), EQ(out[1], out[0]);
    volumes(0x80, 0x80, 0x80, 0x80), constant(2, 0x7FFF, 0x7FFF), EQ(out[0], 31870);
    volumes(0xFF, 0xFF, 0xFF, 0xFF), constant(2, 0x7FFF, 0x7FFF), EQ(out[0] < -1000, 1); /* wraps around */
    volumes(0, 0x80, 0, 0), constant(2, 0x4000, 0x7FFF), EQ(out[0], 0), NEAR(out[1], 15140, 15150);
    volumes(0, 0, 0, 0x80), constant(2, 0x4000, 0x7FFF), EQ(out[0], 30292), EQ(out[1], 0);
    /* The registers count only when they are applied */
    put(2, 2, 0x80), constant(2, 0x4000, 0), EQ(out[0], 0), put(3, 3, 0x20), constant(2, 0x4000, 0), NEAR(out[0], 15140, 15150);
    /* Mute is for both kinds, ADPCTL bit 0 for XA only */
    volumes(0x80, 0, 0x80, 0), put(3, 3, 1), constant(0, 0x4000, 0), EQ(out[0], 0), constant(2, 0x4000, 0),
        NEAR(out[0], 15140, 15150);
    put(3, 3, 0), DO(3, 0x0B), constant(2, 0x4000, 0), EQ(out[0], 0), DO(3, 0x0C), constant(0, 0x4000, 0),
        NEAR(out[0], 14800, 14900);
    /* One sample of 4000h: the middle of the filter is 15 samples behind */
    reset(), c.sounds = 1, c.sound[0].kind = 2, c.sound[0].stereo = 0, c.sound[0].count = 1, c.sound[0].next = 0,
        c.sound[0].sample[0] = 0x4000;
    int best = 0, at = 0;
    for (int i = 0; i < 60; i++) {
        psx_cd_audio(&c, out);
        if (out[0] > best) best = out[0], at = i;
    }
    NEAR(at, 14, 17), EQ(best > 0x1000, 1), EQ(out[0], 0);
}

/* The samples of the block that the next sectors bring. */
static void decoded(int lineno, int from, int step, int count, const int *want)
{
    for (int i = 0; i < count; i++) equal(lineno, "a decoded sample", c.sound[c.sound_first].sample[from + i * step], want[i]);
}
#define DECODED(from, step, ...) decoded(__LINE__, from, step, sizeof((int[]){__VA_ARGS__}) / sizeof(int), (int[]){__VA_ARGS__})

/* All 18 groups: the header of every unit, and all the data bytes of one pair of units. */
static void xa_sector(int info, int header, int bytes)
{
    memset(special, 0, sizeof special);
    special[0] = 1, special[2] = 0x64, special[3] = (uint8_t)info;
    for (int g = 0; g < 18; g++) memset(special + 8 + g * 128, header, 16), memset(special + 24 + g * 128, bytes, 112);
}
static void take_xa(int lba)
{
    reset(), start_read(0x60, lba);
    while (!c.sounds) psx_cd_run(&c, 1000);
}

static void xa_decoding(void)
{
    /* Filter 0: the nibble times 1000h, shifted. Low nibbles are units 0, 2.. (left), high ones 1, 3.. (right) */
    xa_sector(1, 0x00, 0x81), take_xa(XA);
    EQ(c.sounds, 1), EQ(c.sound[0].count, 4032), EQ(hsts() >> 2 & 1, 1), DECODED(0, 1, 4096, -32768, 4096, -32768);
    xa_sector(0, 0x0C, 0xF7), take_xa(XA), DECODED(26, 1, 7, 7, -1, -1), DECODED(54, 1, -1, -1, 7);
    xa_sector(0, 0x0D, 0x8F), take_xa(XA), DECODED(0, 1, -64, -64); /* shift 13-15: only the sign */
    xa_sector(0, 0x0F, 0x77), take_xa(XA), DECODED(0, 1, 0, 0);
    /* 8 bits: the byte times 100h */
    xa_sector(0x10, 0x00, 0x81), take_xa(XA), EQ(c.sound[0].count, 2016), DECODED(0, 1, -32512, -32512);
    xa_sector(0x10, 0x08, 0x7F), take_xa(XA), DECODED(0, 1, 127, 127);
    /* Filter 1, first data word 1000h, then 0: s = 40000h, then old * 60 >> 6: 3C000h, 38400h, 34BC0h, 31704h.. */
    xa_sector(0, 0x10, 0), special[24] = 0x01, take_xa(XA), DECODED(0, 1, 4096, 3840, 3600, 3375, 3164, 2966);
    /* Filter 2 and 3: t + (old * f0 >> 6) + (older * f1 >> 6), six bits below the sample */
    xa_sector(0, 0x20, 0), special[24] = 0x01, take_xa(XA), DECODED(0, 1, 4096, 7360, 9897, 11803, 13168);
    xa_sector(0, 0x30, 0), special[24] = 0x01, take_xa(XA), DECODED(0, 1, 4096, 6272, 6084, 3926, 783);
    /* The limit has six bits more too */
    xa_sector(0, 0x10, 0x77), take_xa(XA), DECODED(0, 1, 28672, 32767, 32767);
    /* A header whose copies differ: the one of the block before */
    xa_sector(0, 0x0C, 0x11), special[8 + 1] = 0x00, take_xa(XA), DECODED(28, 1, 1, 1);
    xa_sector(0x10, 0x08, 0x11), special[8 + 1] = 0, special[8 + 5] = 3, take_xa(XA), DECODED(28, 1, 17); /* two are left */
    xa_sector(0x10, 0x08, 0x11), special[8 + 1] = special[8 + 5] = 0, take_xa(XA), DECODED(28, 1, 17);    /* two pairs */
}

static void xa_delivery(void)
{
    xa_sector(1, 0x02, 0x44);
    /* On: no INT1 for them. Every eighth sector at double speed has just the sound for eight sectors */
    reset(), start_read(0xE8, XA), DO(3, 0x0D, 1, 2);
    EQ(listen(588 * 4, 1), 0), EQ(hsts() >> 2 & 1, 1), DO(3, 0x10), EQ(answer[6], 0x64);
    int gaps = 0, full = 0, dents = 0;
    reset(), DO(3, 0x0E, 0x48), DO(3, 0x0D, 1, 1), setloc(XA), DO(3, 0x1B); /* single speed, one of four */
    while (!c.sounds) sample(1);
    for (int i = 0; i < 2352 * 8; i++) sample(1), gaps += !c.sounds, full += c.sounds > 1, dents += i > 100 &&
        (out[0] < 3700 || out[0] > 3740);
    EQ(gaps, 0), EQ(full <= 16, 1), EQ(dents, 0), NEAR(out[0], 3700, 3740), EQ(out[1], out[0]);
    /* Without the filter all of them play; with the wrong channel none does, and none is delivered */
    reset(), DO(3, 0x0D, 9, 1), start_read(0x48, XA), EQ(listen(588 * 8, 1), 0), EQ(c.sounds, 0);
    /* The filter alone hides them; both off: they are data */
    reset(), DO(3, 0x0D, 1, 1), start_read(0x08, XA), EQ(listen(588 * 8, 1), 0), EQ(c.sounds, 0);
    reset(), start_read(0, XA), EQ(listen(588 * 8, 1) > 5, 1), EQ(c.sounds, 0);
    /* Not in real time (bit 6): data, whatever the filter says */
    special[2] = 0x24, reset(), start_read(0x48, XA), EQ(listen(588 * 8, 1) > 5, 1), EQ(c.sounds, 0);
    /* 18,900 Hz mono lasts 9408 samples */
    xa_sector(4, 0x02, 0x44), take_xa(XA), DO(3, 0x09);
    int length = 0;
    c.sounds = 1;
    for (; c.sounds; length++) psx_cd_audio(&c, out);
    NEAR(length, 9408, 9411); /* and up to three until the first one is taken */
    /* Emphasis lowers nothing that stands still: 90 - 54 + 220 = 256 */
    xa_sector(0x41, 0x02, 0x44), take_xa(XA);
    for (int i = 0; i < 2000; i++) psx_cd_audio(&c, out);
    NEAR(out[0], 3680, 3800);
}

/* ---- any history, cut in any way, gives the same ---- */

static uint32_t seed = 1;
static uint32_t dice(uint32_t n) { return seed = seed * 1103515245 + 12345, (seed >> 16) % n; }

static void anything(void)
{
    static const uint8_t often[] = {1, 2, 3, 4, 5, 6, 6, 8, 9, 0x0A, 0x0E, 0x10, 0x11, 0x14, 0x15, 0x16, 0x1A, 0x1B, 0x1B, 0x1E};
    static const int regs[] = {0x01, 0x02, 0x03, 0x12, 0x13, 0x22, 0x23, 0x31, 0x32, 0x33, 0x11, 0x21};
    for (int history = 0; history < 40; history++) {
        xa_sector((int)dice(256) & 0x55, 0x12, (int)dice(256));
        reset();
        c.irq = 0, twin = c;
        for (int i = 0; i < 3000; i++) {
            uint32_t what = dice(20);
            if (what < 9) {
                int64_t cycles = dice(4) ? dice(3000) * 100 : dice(300), left = cycles;
                psx_cd_run(&c, cycles);
                while (left > 0) {
                    int64_t part = 1 + dice(60000), next = psx_cd_next(&twin);
                    if (part > left) part = left;
                    int quiet = part < next;
                    uint8_t flags = twin.flags;
                    int64_t sector_at = twin.sector_at;
                    psx_cd_run(&twin, part), left -= part;
                    if (quiet && (twin.flags != flags || twin.sector_at != sector_at)) EQ(0, 1);
                }
                int16_t second_out[2];
                psx_cd_audio(&c, out), psx_cd_audio(&twin, second_out);
                if (out[0] != second_out[0] || out[1] != second_out[1]) EQ(0, 1);
            } else {
                PsxCd *both[2] = {&c, &twin};
                int bank = (int)dice(4), reg = (int)dice(4), v = (int)dice(256),
                    command = often[dice(sizeof often)], lba = (int)dice(1700);
                int any = regs[dice(12)], shell = dice(100) == 0;
                for (int k = 0; k < 2; k++) {
                    PsxCd *d = both[k];
#define W(bank, reg, v) (psx_cd_write(d, 0, bank), psx_cd_write(d, reg, (uint8_t)(v)))
                    if (what < 13) {
                        if (command == 2) W(0, 2, 0), W(0, 2, (lba / 75 + 2) / 10 * 16 + (lba / 75 + 2) % 10),
                            W(0, 2, lba % 75 / 10 * 16 + lba % 75 % 10);
                        if (command == 0x14) W(0, 2, 1);
                        if (command == 0x0E) W(0, 2, v);
                        W(0, 1, command);
                    } else if (what < 16) {
                        W(1, 3, 0x1F);
                    } else if (what < 17) {
                        W(0, 3, 0x80), psx_cd_dma_read(d);
                    } else if (what < 18) {
                        psx_cd_write(d, 0, (uint8_t)bank), psx_cd_read(d, (uint32_t)reg);
                    } else if (what < 19) {
                        if (any != 0x13 || v < 0x80) W((uint8_t)(any >> 4), any & 3, v);
                    } else if (shell) {
                        psx_cd_shell(d, !d->open);
                    }
                }
            }
            if (c.sounds > PSX_CD_SOUNDS || psx_cd_next(&c) < 1) EQ(0, 1);
            if (faults > 20) return;
        }
        EQ(memcmp(&c, &twin, sizeof c), 0);
    }
}

int main(void)
{
    disc.tracks = 3, disc.end = OUT, disc.region = 'E', disc.read = read_disc;
    disc.track[1].start = AUDIO, disc.track[1].pregap = 150, disc.track[1].audio = 1;
    disc.track[2].start = LAST, disc.track[2].audio = 1;
    registers();
    simple_commands();
    errors();
    reading();
    hurry();
    data_port();
    overrun();
    seeks();
    init_and_shell();
    playing();
    output();
    xa_decoding();
    xa_delivery();
    anything();
    printf("cd: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
