/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "gte.h"

enum { /* data registers */
    VXY0 = 0, RGBC = 6, OTZ = 7, IR0 = 8, IR1 = 9, IR2 = 10, IR3 = 11, SXY0 = 12, SXY1 = 13, SXY2 = 14, SXYP = 15,
    SZ0 = 16, SZ1 = 17, SZ2 = 18, SZ3 = 19, RGB0 = 20, RGB1 = 21, RGB2 = 22, MAC0 = 24, MAC1 = 25,
    IRGB = 28, ORGB = 29, LZCS = 30, LZCR = 31
};
enum { /* control registers */
    RT = 0, TR = 5, LLM = 8, BK = 13, LCM = 16, FC = 21, OFX = 24, OFY = 25, H = 26, DQA = 27, DQB = 28,
    ZSF3 = 29, ZSF4 = 30, FLAG = 31
};

/* FLAG bits; those of vector element i (0-2) are the element-0 bit shifted right by i. */
#define F_MAC_POS (1u << 30)
#define F_MAC_NEG (1u << 27)
#define F_IR (1u << 24)
#define F_COLOR (1u << 21)
#define F_Z (1u << 18)
#define F_DIVIDE (1u << 17)
#define F_MAC0_POS (1u << 16)
#define F_MAC0_NEG (1u << 15)
#define F_SXY (1u << 14)
#define F_IR0 (1u << 12)
#define F_ERROR_MASK 0x7F87E000u /* bits 30-23 and 18-13 */
#define F_WRITABLE 0x7FFFF000u

typedef struct { int32_t m[3][3]; } Matrix;
typedef struct { int32_t e[3]; } Vector;

static int32_t lo16(uint32_t v) { return (int16_t)(v & 0xFFFF); }
static int32_t hi16(uint32_t v) { return (int16_t)(v >> 16); }
static int32_t ctrl(const PsxGte *g, int reg) { return (int32_t)g->ctrl[reg]; }
static int32_t ir(const PsxGte *g, int i) { return (int32_t)g->data[IR0 + i]; }

/* ---- registers ---- */

static uint32_t with_error_bit(uint32_t flag)
{
    flag &= F_WRITABLE;
    return flag & F_ERROR_MASK ? flag | 1u << 31 : flag;
}

uint32_t psx_gte_read_data(const PsxGte *g, int reg)
{
    uint32_t v = g->data[reg];
    switch (reg) {
    case SXYP:
        return g->data[SXY2];
    case IRGB:
    case ORGB: /* IR1-IR3 as 5-bit colours */
        v = 0;
        for (int i = 0; i < 3; i++) {
            int32_t c = ir(g, 1 + i);
            v |= (uint32_t)(c < 0 ? 0 : c > 0xFFF ? 0x1F : c >> 7) << (5 * i);
        }
        return v;
    case LZCR: /* leading bits equal to the sign bit */
        v = g->data[LZCS];
        if (v >> 31) v = ~v;
        return v ? (uint32_t)__builtin_clz(v) : 32;
    default:
        return v;
    }
}

uint32_t psx_gte_read_ctrl(const PsxGte *g, int reg) { return g->ctrl[reg]; }

void psx_gte_write_data(PsxGte *g, int reg, uint32_t v)
{
    switch (reg) {
    case 1: case 3: case 5: /* VZ0-VZ2 */
    case IR0: case IR1: case IR2: case IR3:
        g->data[reg] = (uint32_t)lo16(v);
        break;
    case OTZ: case SZ0: case SZ1: case SZ2: case SZ3:
        g->data[reg] = v & 0xFFFF;
        break;
    case SXYP: /* the only register that pushes the FIFO */
        g->data[SXY0] = g->data[SXY1];
        g->data[SXY1] = g->data[SXY2];
        g->data[SXY2] = v;
        break;
    case IRGB:
        for (int i = 0; i < 3; i++) g->data[IR1 + i] = (v >> (5 * i) & 0x1F) << 7;
        break;
    case ORGB: case LZCR: /* read-only */
        break;
    default:
        g->data[reg] = v;
    }
}

void psx_gte_write_ctrl(PsxGte *g, int reg, uint32_t v)
{
    switch (reg) {
    case RT + 4: case LLM + 4: case LCM + 4: case DQA: case ZSF3: case ZSF4:
    case H: /* unsigned in the projection, but the read path sign-extends it all the same */
        g->ctrl[reg] = (uint32_t)lo16(v);
        break;
    case FLAG:
        g->ctrl[reg] = with_error_bit(v);
        break;
    default:
        g->ctrl[reg] = v;
    }
}

/* ---- arithmetic with FLAG ---- */

static int32_t limit(PsxGte *g, int64_t v, int32_t min, int32_t max, uint32_t flag)
{
    if (v >= min && v <= max) return (int32_t)v;
    g->ctrl[FLAG] |= flag;
    return v < min ? min : max;
}

/* The adder behind MAC1-MAC3 is 44 bits wide: every sum that leaves it is flagged and wraps. */
static int64_t sum44(PsxGte *g, int i, int64_t v)
{
    if (v >= INT64_C(1) << 43) g->ctrl[FLAG] |= F_MAC_POS >> i;
    if (v < -(INT64_C(1) << 43)) g->ctrl[FLAG] |= F_MAC_NEG >> i;
    return (int64_t)((uint64_t)v << 20) >> 20;
}

/* MAC0 keeps 32 bits, but what is derived from it (SX, SY, IR0, OTZ) is limited from the full sum returned here. */
static int64_t set_mac0(PsxGte *g, int64_t v)
{
    if (v > INT32_MAX) g->ctrl[FLAG] |= F_MAC0_POS;
    if (v < INT32_MIN) g->ctrl[FLAG] |= F_MAC0_NEG;
    g->data[MAC0] = (uint32_t)v;
    return v;
}

/* IR is limited from the 32 bits that MAC keeps, not from the wider sum. */
static void set_ir(PsxGte *g, int i, int32_t mac, int lm)
{
    g->data[IR1 + i] = (uint32_t)limit(g, mac, lm ? 0 : -0x8000, 0x7FFF, F_IR >> i);
}

static void set_mac_ir(PsxGte *g, int i, int64_t sum, int sf, int lm)
{
    g->data[MAC1 + i] = (uint32_t)(sum >> sf);
    set_ir(g, i, (int32_t)g->data[MAC1 + i], lm);
}

/* ---- matrix times vector ---- */

static Matrix matrix(const PsxGte *g, int base)
{
    const uint32_t *c = g->ctrl + base;
    return (Matrix){{{lo16(c[0]), hi16(c[0]), lo16(c[1])},
                     {hi16(c[1]), lo16(c[2]), hi16(c[2])},
                     {lo16(c[3]), hi16(c[3]), lo16(c[4])}}};
}

/* What the multiplier inputs carry when MVMVA selects the matrix that does not exist. */
static Matrix matrix_3(const PsxGte *g)
{
    int32_t r = (int32_t)(g->data[RGBC] & 0xFF) << 4, rt13 = lo16(g->ctrl[RT + 1]), rt22 = lo16(g->ctrl[RT + 2]);
    return (Matrix){{{-r, r, ir(g, 0)}, {rt13, rt13, rt13}, {rt22, rt22, rt22}}};
}

static Vector vertex(const PsxGte *g, int n)
{
    uint32_t xy = g->data[VXY0 + 2 * n];
    return (Vector){{lo16(xy), hi16(xy), (int32_t)g->data[VXY0 + 2 * n + 1]}};
}

static Vector ir_vector(const PsxGte *g) { return (Vector){{ir(g, 1), ir(g, 2), ir(g, 3)}}; }

/* Row i of T * 1000h + M * V; base is the control register of T, 0 for none. */
static int64_t row(PsxGte *g, int i, const Matrix *m, const Vector *v, int base)
{
    int64_t sum = base ? (int64_t)ctrl(g, base + i) * 0x1000 : 0;
    for (int k = 0; k < 3; k++) sum = sum44(g, i, sum + (int64_t)m->m[i][k] * v->e[k]);
    return sum;
}

static void transform(PsxGte *g, Matrix m, Vector v, int base, int sf, int lm)
{
    for (int i = 0; i < 3; i++) set_mac_ir(g, i, row(g, i, &m, &v, base), sf, lm);
}

static void mvmva(PsxGte *g, uint32_t op, int sf, int lm)
{
    static const int matrices[3] = {RT, LLM, LCM}, vectors[4] = {TR, BK, FC, 0};
    int mx = op >> 17 & 3, vx = op >> 15 & 3, base = vectors[op >> 13 & 3];
    Matrix m = mx == 3 ? matrix_3(g) : matrix(g, matrices[mx]);
    Vector v = vx == 3 ? ir_vector(g) : vertex(g, vx);
    if (base != FC) {
        transform(g, m, v, base, sf, lm);
        return;
    }
    /* Hardware fault: with the far colour the sum restarts after the first product; only its flags remain. */
    for (int i = 0; i < 3; i++) {
        int64_t lost = sum44(g, i, (int64_t)ctrl(g, FC + i) * 0x1000 + (int64_t)m.m[i][0] * v.e[0]);
        set_ir(g, i, (int32_t)(lost >> sf), 0);
        m.m[i][0] = 0;
    }
    transform(g, m, v, 0, sf, lm);
}

/* ---- projection ---- */

/* h / sz as 1.16, by the hardware's table-seeded Newton-Raphson steps, whose small errors are visible. */
static uint32_t divide(PsxGte *g, uint32_t h, uint32_t sz)
{
    if (h >= sz * 2) {
        g->ctrl[FLAG] |= F_DIVIDE;
        return 0x1FFFF;
    }
    int z = __builtin_clz(sz) - 16;
    uint32_t n = h << z, d = sz << z;
    uint32_t u = (0x40000 / (((d - 0x7FC0) >> 7) + 0x100) + 1) / 2; /* the reciprocal table's formula */
    if (u < 0x101) u = 0x101;
    d = (0x2000080 - d * u) >> 8;
    d = (0x80 + d * u) >> 8;
    uint64_t q = ((uint64_t)n * d + 0x8000) >> 16;
    return q > 0x1FFFF ? 0x1FFFF : (uint32_t)q;
}

/* What the hardware kept of sum >> shift, with the fraction it cut off; a limited or wrapped value has none. */
static double unrounded(int32_t kept, int64_t sum, int shift)
{
    return sum >> shift == kept ? (double)sum / (double)(1 << shift) : kept;
}

/* A picture position without the hardware's rounding of depth and quotient. That puts a near point up to a tenth of a
 * pixel off, which shows as wobble in an enlarged picture. */
static float pixels(double camera, double quotient, int32_t offset)
{
    double p = camera * quotient + offset / 65536.0;
    return (float)(p < -1024 ? -1024 : p > 1023 ? 1023 : p);
}

static void project(PsxGte *g, int n, int sf, int lm, int last)
{
    Matrix m = matrix(g, RT);
    Vector v = vertex(g, n);
    int64_t xy[2];
    for (int i = 0; i < 2; i++) set_mac_ir(g, i, xy[i] = row(g, i, &m, &v, TR), sf, lm);

    /* IR3's flag watches the depth in whole units with lm=0, whatever sf and lm do to the stored value. */
    int64_t sum = row(g, 2, &m, &v, TR);
    int32_t depth = (int32_t)(sum >> 12);
    uint32_t flag = g->ctrl[FLAG];
    set_mac_ir(g, 2, sum, sf, lm);
    g->ctrl[FLAG] = flag;
    limit(g, depth, -0x8000, 0x7FFF, F_IR >> 2);

    uint32_t sz = (uint32_t)limit(g, depth, 0, 0xFFFF, F_Z);
    g->data[SZ0] = g->data[SZ1];
    g->data[SZ1] = g->data[SZ2];
    g->data[SZ2] = g->data[SZ3];
    g->data[SZ3] = sz;

    int64_t q = divide(g, g->ctrl[H] & 0xFFFF, sz);
    int64_t dx = ir(g, 1) * q;
    if (g->wide) dx = (dx * g->wide) >> 16;
    int64_t x = set_mac0(g, dx + ctrl(g, OFX));
    int64_t y = set_mac0(g, ir(g, 2) * q + ctrl(g, OFY));
    uint32_t sx = (uint32_t)limit(g, x >> 16, -0x400, 0x3FF, F_SXY);
    uint32_t sy = (uint32_t)limit(g, y >> 16, -0x400, 0x3FF, F_SXY >> 1);
    psx_gte_write_data(g, SXYP, (sx & 0xFFFF) | sy << 16);
    if (g->precise) {
        double z = unrounded((int32_t)sz, sum, 12), h = g->ctrl[H] & 0xFFFF, wide = g->wide ? g->wide / 65536.0 : 1;
        double quotient = h < (double)sz * 2 ? h / z : 0x1FFFF / 65536.0;
        g->precise(g->data[SXY2], pixels(unrounded(ir(g, 1), xy[0], sf) * wide, quotient, ctrl(g, OFX)),
                   pixels(unrounded(ir(g, 2), xy[1], sf), quotient, ctrl(g, OFY)), (float)z);
    }

    if (last) {
        int64_t cue = set_mac0(g, q * ctrl(g, DQA) + ctrl(g, DQB));
        g->data[IR0] = (uint32_t)limit(g, cue >> 12, 0, 0x1000, F_IR0);
    }
}

static void nclip(PsxGte *g)
{
    int64_t x[3], y[3];
    for (int i = 0; i < 3; i++) {
        x[i] = lo16(g->data[SXY0 + i]);
        y[i] = hi16(g->data[SXY0 + i]);
    }
    set_mac0(g, x[0] * (y[1] - y[2]) + x[1] * (y[2] - y[0]) + x[2] * (y[0] - y[1]));
}

static void average_z(PsxGte *g, int first, int scale)
{
    int64_t z = 0;
    for (int r = first; r <= SZ3; r++) z += g->data[r];
    g->data[OTZ] = (uint32_t)limit(g, set_mac0(g, z * ctrl(g, scale)) >> 12, 0, 0xFFFF, F_Z);
}

/* ---- colours; c holds the three sums before the final shift ---- */

typedef struct { int64_t e[3]; } Color;

static int32_t channel(uint32_t rgb, int i) { return (int32_t)(rgb >> (8 * i) & 0xFF); }

/* MAC and IR take the colour, and MAC / 16 with RGBC's code byte enters the colour FIFO. */
static void store_color(PsxGte *g, Color c, int sf, int lm)
{
    uint32_t rgb = g->data[RGBC] & 0xFF000000u;
    for (int i = 0; i < 3; i++) {
        set_mac_ir(g, i, c.e[i], sf, lm);
        rgb |= (uint32_t)limit(g, (int32_t)g->data[MAC1 + i] >> 4, 0, 0xFF, F_COLOR >> i) << (8 * i);
    }
    g->data[RGB0] = g->data[RGB1];
    g->data[RGB1] = g->data[RGB2];
    g->data[RGB2] = rgb;
}

/* Moves c toward the far colour by IR0. The difference passes through IR, always limited as with lm=0. */
static Color depth_cue(PsxGte *g, Color c, int sf)
{
    for (int i = 0; i < 3; i++) {
        int64_t diff = sum44(g, i, (int64_t)ctrl(g, FC + i) * 0x1000 - c.e[i]);
        set_ir(g, i, (int32_t)(diff >> sf), 0);
        c.e[i] += (int64_t)ir(g, 1 + i) * ir(g, 0); /* far below 44 bits */
    }
    return c;
}

static Color plain_color(uint32_t rgb)
{
    Color c;
    for (int i = 0; i < 3; i++) c.e[i] = (int64_t)channel(rgb, i) << 16;
    return c;
}

static Color lit_color(const PsxGte *g) /* RGBC * IR */
{
    Color c;
    for (int i = 0; i < 3; i++) c.e[i] = (int64_t)channel(g->data[RGBC], i) * ir(g, 1 + i) * 16;
    return c;
}

static void light(PsxGte *g, int n, int sf, int lm) { transform(g, matrix(g, LLM), vertex(g, n), 0, sf, lm); }
static void ambient(PsxGte *g, int sf, int lm) { transform(g, matrix(g, LCM), ir_vector(g), BK, sf, lm); }

static void push_normal_color(PsxGte *g, int n, int sf, int lm) /* NCS */
{
    light(g, n, sf, lm);
    ambient(g, sf, lm);
    Color c;
    for (int i = 0; i < 3; i++) c.e[i] = (int32_t)g->data[MAC1 + i];
    store_color(g, c, 0, lm);
}

static void push_lit_color(PsxGte *g, int cue, int sf, int lm) /* CC, CDP and the ends of NCCS, NCDS */
{
    ambient(g, sf, lm);
    Color c = lit_color(g);
    store_color(g, cue ? depth_cue(g, c, sf) : c, sf, lm);
}

static void cross_product(PsxGte *g, int sf, int lm)
{
    Matrix m = matrix(g, RT);
    Vector v = ir_vector(g);
    for (int i = 0; i < 3; i++) {
        int a = (i + 1) % 3, b = (i + 2) % 3;
        set_mac_ir(g, i, (int64_t)v.e[b] * m.m[a][a] - (int64_t)v.e[a] * m.m[b][b], sf, lm);
    }
}

static void interpolate(PsxGte *g, int base, int sf, int lm) /* GPF, GPL */
{
    Color c;
    for (int i = 0; i < 3; i++) {
        int64_t start = base ? (int64_t)(int32_t)g->data[MAC1 + i] * (1 << sf) : 0;
        c.e[i] = sum44(g, i, start + (int64_t)ir(g, 1 + i) * ir(g, 0));
    }
    store_color(g, c, sf, lm);
}

static int run(PsxGte *g, uint32_t op)
{
    int sf = op >> 19 & 1 ? 12 : 0, lm = op >> 10 & 1;
    switch (op & 0x3F) {
    case 0x00: /* not an official command, but the hardware runs RTPS, one cycle slower */
    case 0x01: /* RTPS */
        project(g, 0, sf, lm, 1);
        return op & 1 ? 15 : 16;
    case 0x06: /* NCLIP */
        nclip(g);
        return 8;
    case 0x0C: /* OP */
        cross_product(g, sf, lm);
        return 6;
    case 0x10: /* DPCS */
        store_color(g, depth_cue(g, plain_color(g->data[RGBC]), sf), sf, lm);
        return 8;
    case 0x11: { /* INTPL */
        Color c;
        for (int i = 0; i < 3; i++) c.e[i] = (int64_t)ir(g, 1 + i) * 0x1000;
        store_color(g, depth_cue(g, c, sf), sf, lm);
        return 8;
    }
    case 0x12: /* MVMVA */
        mvmva(g, op, sf, lm);
        return 8;
    case 0x13: /* NCDS */
        light(g, 0, sf, lm);
        push_lit_color(g, 1, sf, lm);
        return 19;
    case 0x14: /* CDP */
        push_lit_color(g, 1, sf, lm);
        return 13;
    case 0x16: /* NCDT */
        for (int n = 0; n < 3; n++) light(g, n, sf, lm), push_lit_color(g, 1, sf, lm);
        return 44;
    case 0x1B: /* NCCS */
        light(g, 0, sf, lm);
        push_lit_color(g, 0, sf, lm);
        return 17;
    case 0x1C: /* CC */
        push_lit_color(g, 0, sf, lm);
        return 11;
    case 0x1E: /* NCS */
        push_normal_color(g, 0, sf, lm);
        return 14;
    case 0x20: /* NCT */
        for (int n = 0; n < 3; n++) push_normal_color(g, n, sf, lm);
        return 30;
    case 0x28: /* SQR */
        for (int i = 0; i < 3; i++) set_mac_ir(g, i, (int64_t)ir(g, 1 + i) * ir(g, 1 + i), sf, lm);
        return 5;
    case 0x29: /* DCPL */
        store_color(g, depth_cue(g, lit_color(g), sf), sf, lm);
        return 8;
    case 0x2A: /* DPCT: each pass takes the oldest colour and pushes the result */
        for (int n = 0; n < 3; n++) store_color(g, depth_cue(g, plain_color(g->data[RGB0]), sf), sf, lm);
        return 17;
    case 0x2D: /* AVSZ3 */
        average_z(g, SZ1, ZSF3);
        return 5;
    case 0x2E: /* AVSZ4 */
        average_z(g, SZ0, ZSF4);
        return 6;
    case 0x30: /* RTPT */
        for (int n = 0; n < 3; n++) project(g, n, sf, lm, n == 2);
        return 23;
    case 0x3D: /* GPF */
        interpolate(g, 0, sf, lm);
        return 5;
    case 0x3E: /* GPL */
        interpolate(g, 1, sf, lm);
        return 5;
    case 0x3F: /* NCCT */
        for (int n = 0; n < 3; n++) light(g, n, sf, lm), push_lit_color(g, 0, sf, lm);
        return 39;
    default:
        return 0;
    }
}

int psx_gte_command(PsxGte *g, uint32_t op)
{
    g->ctrl[FLAG] = 0;
    int cycles = run(g, op);
    g->ctrl[FLAG] = with_error_bit(g->ctrl[FLAG]);
    return cycles;
}
