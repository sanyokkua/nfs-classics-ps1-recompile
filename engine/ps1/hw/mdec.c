/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "mdec.h"
#include <string.h>

/* CPU cycles to transform one 8x8 block. Not documented. The unit is said to do 9000 macroblocks of six blocks a second:
 * 33868800 / 9000 / 6. To be fitted by measuring. */
enum { BLOCK_CYCLES = 627 };

/* Where neither the documentation nor a measurement decides: the choice made, 1 or 0. */
enum {
    RAW_IS_MADE_ODD = 1,       /* scale 0: coefficients are made odd like the others */
    ODD_BEFORE_LIMIT = 1,      /* the lowest coefficient is -2048 halves; 0: -2047 */
    NINE_BITS = 1,             /* a transformed value keeps 9 bits before it is limited to 8; 0: no wrap */
    RESET_CLEARS_TABLES = 0    /* control bit 31 */
};

enum { NONE, DECODE, SET_QUANT, SET_SCALE };
enum { CR = 4, CB = 5, MONO = 4 };
enum { END_CODE = 0xFE00 };

/* Output buffer, measured at 15 bits; one of the words left is already in the output register. */
enum {
    ROOM_AT = 17,      /* the next block follows when this many words are left */
    ROOM_FOR = 49,     /* or, for small blocks, while it makes no more than this */
    COLOUR_FREE = 9,   /* the last block no longer needs Cr and Cb when no more than this is left before it */
    REQUEST_ABOVE = 25 /* the data-out request ends here when no block follows */
};

/* ---- arithmetic ---- */

/* Position (row * 8 + column) of the coefficient with a given index. */
static const uint8_t position[64] = {
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

static int limit(int v, int low, int high) { return v < low ? low : v > high ? high : v; }

/* A coefficient in halves. Even values go one step towards 0, as in MPEG-1. */
static int16_t coefficient(int halves, int make_odd)
{
    if (!ODD_BEFORE_LIMIT) halves = limit(halves, -2048, 2047);
    if (make_odd && !(halves & 1)) halves -= (halves > 0) - (halves < 0);
    return (int16_t)limit(halves, -2048, 2047);
}

/* Takes one code. b->whole is set by the last one of a block. */
static void take_code(PsxMdecBlock *b, const uint8_t *quant, uint16_t code)
{
    int level = ((code & 0x3FF) ^ 0x200) - 0x200, product;
    if (!b->begun) {
        if (code == END_CODE) return; /* padding between blocks */
        memset(b->coef, 0, sizeof b->coef);
        b->begun = 1;
        b->k = 0;
        b->scale = (uint8_t)(code >> 10);
        product = level * quant[0] * 8; /* the first one is not multiplied by the scale */
    } else {
        int k = b->k + (code >> 10) + 1;
        if (k > 63) { /* the end code, or a run too long */
            b->whole = 1;
            return;
        }
        b->k = (uint8_t)k;
        product = level * quant[k] * b->scale;
    }
    if (b->scale) b->coef[position[b->k]] = coefficient(product >> 2, 1);
    else b->coef[b->k] = coefficient(level * 4, RAW_IS_MADE_ODD);
    b->whole = b->k == 63; /* needs no end code */
}

/* The inverse transform: columns first, then rows. The hardware uses 13 bits of the matrix, then 12, and cuts every
 * product before the sum; all shifts round down. Found by fitting to published output of the hardware, which this
 * reproduces without a wrong bit. */
static void transform(const int16_t *scale, const int16_t *coef, int8_t *pixels)
{
    int32_t half[8][8], sum[8][8] = {{0}}; /* half: by row of pixels, then horizontal frequency */
    for (int v = 0; v < 8; v++) {
        const int16_t *c = coef + v * 8;
        int any = 0;
        for (int u = 0; u < 8; u++) any |= c[u];
        if (!any) continue;
        for (int y = 0; y < 8; y++) {
            int32_t s = scale[v * 8 + y] >> 3;
            for (int u = 0; u < 8; u++) sum[y][u] += c[u] * s >> 7;
        }
    }
    for (int y = 0; y < 8; y++)
        for (int u = 0; u < 8; u++) half[y][u] = sum[y][u] >> 4;

    for (int y = 0; y < 8; y++) {
        int32_t line[8] = {0};
        for (int u = 0; u < 8; u++) {
            int32_t h = half[y][u];
            for (int x = 0; x < 8; x++) line[x] += h * (scale[u * 8 + x] >> 4) >> 7;
        }
        for (int x = 0; x < 8; x++) {
            int32_t p = (line[x] + 128) >> 8;
            if (NINE_BITS) p = ((p & 0x1FF) ^ 0x100) - 0x100;
            p = p < -128 ? -128 : p;
            pixels[y * 8 + x] = (int8_t)(p > 127 ? 127 : p);
        }
    }
}

static int monochrome(const PsxMdec *m) { return !(m->format & 8); }
static int block_words(const PsxMdec *m) { return (const int[]){8, 16, 48, 32}[m->format >> 2]; }

static void pack_mono(const PsxMdec *m, const int8_t *pixels, uint32_t *out)
{
    int eight = m->format >> 2, flip = m->format & 2 ? 0 : 0x80, words = eight ? 16 : 8;
    for (int w = 0; w < words; w++) {
        uint32_t word = 0;
        if (eight)
            for (int i = 0; i < 4; i++) word |= (uint32_t)((pixels[w * 4 + i] ^ flip) & 0xFF) << i * 8;
        else
            for (int i = 0; i < 8; i++) {
                int p = pixels[w * 8 + i] + 8; /* rounds to 4 bits */
                word |= (uint32_t)(((p > 127 ? 127 : p) ^ flip) >> 4 & 15) << i * 4;
            }
        out[w] = word;
    }
}

/* Luminance block n (0-3) with its quarter of the colour blocks. The products are cut to 3 fraction bits; the sum is
 * rounded once, to 8 or to 5 bits. */
static void pack_colour(const PsxMdec *m, int8_t colour[2][64], const int8_t *pixels, int n, uint32_t *out)
{
    int32_t rgb[3][64];
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            int at = (y / 2 + (n >> 1) * 4) * 8 + x / 2 + (n & 1) * 4, i = y * 8 + x;
            int32_t cr = colour[0][at], cb = colour[1][at], p = pixels[i] * 8;
            rgb[0][i] = p + (359 * cr >> 5);
            rgb[1][i] = p + (-88 * cb >> 5) + (-183 * cr >> 5);
            rgb[2][i] = p + (454 * cb >> 5);
        }
    int deep = m->format >> 2 == 2;
    int32_t drop = deep ? 3 : 6, top = deep ? 127 : 15, half = 1 << (drop - 1), flip = m->format & 2 ? 0 : top + 1;
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < 64; i++) {
            int32_t v = (rgb[c][i] + half) >> drop;
            v = v < -top - 1 ? -top - 1 : v;
            rgb[c][i] = ((v > top ? top : v) ^ flip) & (top * 2 + 1);
        }
    if (deep) {
        uint8_t bytes[192];
        for (int i = 0; i < 64; i++)
            for (int c = 0; c < 3; c++) bytes[i * 3 + c] = (uint8_t)rgb[c][i];
        for (int w = 0; w < 48; w++)
            out[w] = bytes[w * 4] | (uint32_t)bytes[w * 4 + 1] << 8 | (uint32_t)bytes[w * 4 + 2] << 16 |
                     (uint32_t)bytes[w * 4 + 3] << 24;
        return;
    }
    uint32_t mask = m->format & 1 ? 0x80008000u : 0, dot[64];
    for (int i = 0; i < 64; i++) dot[i] = (uint32_t)(rgb[0][i] | rgb[1][i] << 5 | rgb[2][i] << 10);
    for (int w = 0; w < 32; w++) out[w] = dot[w * 2] | dot[w * 2 + 1] << 16 | mask;
}

static void pack(const PsxMdec *m, int8_t colour[2][64], const int8_t *pixels, int n, uint32_t *out)
{
    if (monochrome(m)) pack_mono(m, pixels, out);
    else pack_colour(m, colour, pixels, n, out);
}

static int is_colour_block(const PsxMdec *m, int number) { return !monochrome(m) && number >= CR; }

/* Cr, Cb, Y1, Y2, Y3, Y4 */
static int next_number(const PsxMdec *m, int number)
{
    if (monochrome(m)) return MONO;
    return number == CB ? 0 : number == 3 ? CR : number + 1;
}

/* ---- the way through the unit ----
 * Input buffer -> the block being read -> the block being transformed -> output buffer, all at the same time. */

static void read_codes(PsxMdec *m)
{
    const uint8_t *quant = m->quant[is_colour_block(m, m->reading_number)];
    while (m->in_ready && !m->reading.whole) {
        uint32_t word = m->in[m->in_half >> 1];
        take_code(&m->reading, quant, (uint16_t)(m->in_half & 1 ? word >> 16 : word));
        if (++m->in_half == m->in_count * 2) m->in_count = m->in_half = m->in_ready = 0;
    }
}

/* Hands the finished block on. Returns 0 if it has to wait for room. */
static int deliver(PsxMdec *m)
{
    int words = block_words(m), n = m->working_number;
    if (is_colour_block(m, n)) {
        if (m->out_count > words + COLOUR_FREE) return 0;
        memcpy(m->colour[n - CR], m->pixels, sizeof m->pixels);
    } else {
        uint32_t block[48];
        if (m->out_count > ROOM_AT && m->out_count + words > ROOM_FOR) return 0;
        pack(m, m->colour, m->pixels, n, block);
        for (int i = 0; i < words; i++) m->out[(m->out_first + m->out_count + i) % PSX_MDEC_OUT] = block[i];
        m->out_count = (uint8_t)(m->out_count + words);
    }
    m->working = 0;
    return 1;
}

static void start(PsxMdec *m, uint32_t word)
{
    static const PsxMdecBlock empty;
    int command = (int)(word >> 29);
    m->format = word >> 25 & 15;
    m->command = NONE;
    m->count = (uint16_t)word;
    m->place = 0;
    m->reading = empty;
    m->reading_number = CR; /* also MONO */
    m->left = command == DECODE ? word & 0xFFFF : command == SET_QUANT ? (word & 1 ? 32 : 16) : command == SET_SCALE ? 32 : 0;
    if (command < DECODE || command > SET_SCALE) return;
    m->count = (uint16_t)(m->left - 1);
    if (m->left) m->command = (uint8_t)command;
}

/* Everything that takes no time. */
static void settle(PsxMdec *m)
{
    while (m->command == DECODE) {
        read_codes(m);
        if (m->working && (m->wait || !deliver(m))) return;
        if (m->reading.whole) {
            transform(m->scale, m->reading.coef, m->pixels);
            m->working = 1;
            m->working_number = m->reading_number;
            m->wait = BLOCK_CYCLES;
            m->reading_number = (uint8_t)next_number(m, m->reading_number);
            m->reading.begun = m->reading.whole = 0;
            continue;
        }
        /* All codes are used: a block without its end is dropped. The command lasts until the output is read. */
        if (m->left || m->in_ready || m->out_count) return;
        m->command = NONE;
        if (m->is_held) {
            m->is_held = 0;
            start(m, m->held);
        }
    }
}

void psx_mdec_run(PsxMdec *m, int64_t cycles)
{
    while (cycles > 0 && m->working && m->wait) {
        int32_t step = cycles < m->wait ? (int32_t)cycles : m->wait;
        m->wait -= step;
        cycles -= step;
        settle(m);
    }
}

/* ---- registers ---- */

void psx_mdec_reset(PsxMdec *m)
{
    memset(m, 0, sizeof *m);
    m->reading_number = CR;
}

static void take_table_word(PsxMdec *m, uint32_t word)
{
    if (m->command == SET_QUANT) {
        for (int i = 0; i < 4; i++, m->place++) m->quant[m->place >> 6][m->place & 63] = (uint8_t)(word >> i * 8);
    } else {
        for (int i = 0; i < 2; i++, m->place++) m->scale[m->place] = (int16_t)(uint16_t)(word >> i * 16);
    }
    if (!m->left) m->command = NONE;
}

void psx_mdec_command(PsxMdec *m, uint32_t word)
{
    if (!psx_mdec_can_take(m)) return;
    if (m->command == NONE) {
        start(m, word);
        return;
    }
    if (!m->left) { /* still busy with the last command; words that do nothing (padding) are not worth keeping */
        int command = (int)(word >> 29);
        if (command < DECODE || command > SET_SCALE) return;
        m->held = word;
        m->is_held = 1;
        return;
    }
    m->left--;
    m->count--;
    if (m->command != DECODE) {
        take_table_word(m, word);
        return;
    }
    m->in[m->in_count++] = word;
    if (m->in_count < PSX_MDEC_IN && m->left) return;
    m->in_ready = 1;
    settle(m);
}

void psx_mdec_control(PsxMdec *m, uint32_t word)
{
    if (word >> 31) {
        PsxMdec old = *m;
        psx_mdec_reset(m);
        if (!RESET_CLEARS_TABLES) {
            memcpy(m->quant, old.quant, sizeof m->quant);
            memcpy(m->scale, old.scale, sizeof m->scale);
        }
    }
    m->enable = word >> 29 & 3;
}

uint32_t psx_mdec_read(PsxMdec *m)
{
    if (!m->out_count) return 0;
    uint32_t word = m->out[m->out_first];
    m->out_first = (uint8_t)((m->out_first + 1) % PSX_MDEC_OUT);
    m->out_count--;
    settle(m);
    return word;
}

uint32_t psx_mdec_status(const PsxMdec *m)
{
    int last = !m->left && !m->in_ready && !m->working; /* no more output will come */
    int follows = m->working && !m->wait && !is_colour_block(m, m->working_number);
    int out_request = m->out_count > REQUEST_ABOVE || (m->out_count && follows) || (m->out_count > 1 && last);
    int in_request = m->command != NONE && m->left && !m->in_ready;
    unsigned block = m->working ? m->working_number : m->reading_number;
    return (uint32_t)!m->out_count << 31 | (uint32_t)m->in_ready << 30 | (uint32_t)(m->command != NONE) << 29 |
           (uint32_t)(in_request && m->enable & 2) << 28 | (uint32_t)(out_request && m->enable & 1) << 27 |
           (uint32_t)m->format << 23 | block << 16 | m->count;
}

int psx_mdec_can_take(const PsxMdec *m)
{
    if (m->command == NONE) return 1;
    if (!m->left) return !m->is_held;
    if (m->command != DECODE) return (int)m->left;
    if (m->in_ready) return 0;
    uint32_t room = (uint32_t)(PSX_MDEC_IN - m->in_count);
    return (int)(m->left < room ? m->left : room);
}

int psx_mdec_has(const PsxMdec *m) { return m->out_count; }

/* ---- without time ---- */

int psx_mdec_decode(PsxMdec *m, const uint16_t *codes, int count, uint32_t *out, int most)
{
    PsxMdecBlock b = {.begun = 0};
    int8_t colour[2][64], pixels[4][64];
    int words = block_words(m), blocks = monochrome(m) ? 1 : 4, number = CR, written = 0;
    for (int i = 0; i < count && written + words * blocks <= most; i++) {
        int is_colour = is_colour_block(m, number);
        take_code(&b, m->quant[is_colour], codes[i]);
        if (!b.whole) continue;
        transform(m->scale, b.coef, is_colour ? colour[number - CR] : pixels[number & 3]);
        b.begun = b.whole = 0;
        number = next_number(m, number);
        if (number != CR) continue;
        for (int n = 0; n < blocks; n++, written += words) pack(m, colour, pixels[n], n, out + written);
    }
    return written;
}
