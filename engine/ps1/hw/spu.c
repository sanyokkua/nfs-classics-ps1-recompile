/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "spu.h"
#include <string.h>

/* Where the documents disagree or are silent: the choice made. */
enum {
    PITCH_LIMIT = 0x3FFF,      /* older text: 4000h */
    PITCH_IGNORES_BIT0 = 1,    /* of the modulating voice */
    XA_ROUNDING = 0,           /* 1: the decoder rounds the prediction as the CD drive's does */
    SHIFT_13_IS_9 = 0,         /* 1: block shifts 13-15 act like 9, as in the CD drive; 0: only the sign is left */
    SLOW_FROM = 0x6000,        /* an exponential increase slows down from this level; older text: 6001h */
    END_CUTS_AT_ONCE = 1,      /* a block that ends the note silences the sample in which its last halfword is read */
    CD_REVERB_NEEDS_INPUT = 1, /* ATTR bit 2 does nothing without bit 0 */
    ALWAYS_COMPARED = 1,       /* the waiting transfer address causes interrupts; 0: only the halfwords moved */
    WRITE_REQUEST = 0x0200,    /* status bits; older text has these two the other way round */
    READ_REQUEST = 0x0100
};
#ifndef PSX_SPU_FITTED
/* As measured on the console by the development version of psx-spx. */
enum {
    GUARD = 1,                 /* bits more than the result that every product keeps until the sum is made; 0: none */
    WEIGHT_CUT = 1,            /* the products of the interpolation too; 0: the whole sum is cut once */
    DECODER_GUARD = 1,         /* the same for the two products of the decoder's prediction */
    KEY_LOOK = 2,              /* key on and off are looked at every so many samples (a power of 2) */
    KEY_SERVICE = 2,           /* samples from that look to the first read of the new note */
    KEY_SILENT = 4,            /* samples from there to the attack */
    KEY_SKIPS = 1,             /* the last of them already moves on by the pitch: the first sample heard is made of 2-5 */
    READ_AHEAD = 8,            /* a voice reads four more samples when it has no more than these left; 11 at most */
    END_WITH_NEXT = 0,         /* 1: it silences the note only when the next block would be entered, 4 samples later */
    STATUS_LATE = 0,           /* bytes that the capture half in the status lags behind */
};
#else
/* Fitted to the output of the emulated chip that the first ports used, for a port whose sound must stay the same to the
 * sample: a key acts at once, voices read further ahead, sums are cut in other places. */
enum { GUARD = 0, WEIGHT_CUT = 0, DECODER_GUARD = 0, KEY_LOOK = 1, KEY_SERVICE = 1, KEY_SILENT = 4, KEY_SKIPS = 0, READ_AHEAD = 10,
       END_WITH_NEXT = 1, STATUS_LATE = 2 };
#endif

enum { OFF, ATTACK, DECAY, SUSTAIN, RELEASE };

/* Registers, by the low bits of the address */
enum {
    VOLL = 0x0, PITCH = 0x4, SSA = 0x6, ADSR1 = 0x8, ADSR2 = 0xA, ENVX = 0xC, LSAX = 0xE,
    MVOLL = 0x180, EVOLL = 0x184, KON = 0x188, KOF = 0x18C, PMON = 0x190, NON = 0x194, EON = 0x198, ENDX = 0x19C,
    ESA = 0x1A2, IRQA = 0x1A4, TSA = 0x1A6, DATA = 0x1A8, ATTR = 0x1AA, RAM_CTRL = 0x1AC, STATX = 0x1AE,
    AVOLL = 0x1B0, MVOLXL = 0x1B8, REVERB = 0x1C0, VOLXL = 0x200, VOLXL_END = 0x260
};
#define REG(a) s->reg[(a) >> 1]
#define BOTH(a) (REG(a) | (uint32_t)REG((a) + 2) << 16) /* one bit for each voice */

/* ATTR */
enum { CD_ON = 0x0001, CD_REVERB = 0x0004, REVERB_ON = 0x0080, IRQ_ON = 0x0040, UNMUTE = 0x4000, ENABLE = 0x8000 };
#define MODE(attr) ((attr) >> 4 & 3)
enum { STOP, MANUAL_WRITE, DMA_WRITE, DMA_READ };

/* The second byte of a block, here in the upper half of its first halfword */
enum { LOOP_END = 0x0100, LOOP_REPEAT = 0x0200, LOOP_START = 0x0400 };

/* ---- arithmetic ---- */

static int limit(int v) { return v < -0x8000 ? -0x8000 : v > 0x7FFF ? 0x7FFF : v; }
static int product(int a, int b) { return a * b >> (15 - GUARD); }
static int saturate(int sum) { return limit(sum >> GUARD); }

/* The weights of the interpolation, measured on the hardware: the table of psx-spx, "4-Point Gaussian Interpolation", in
 * the order in which it is used. Row i has its entries FFh - i, 1FFh - i, 100h + i and i, for the oldest of the four
 * samples up to the newest. */
static const int16_t weight[256][4] = {
    {0x12C7, 0x59B3, 0x1307, -0x0001}, {0x1288, 0x59B2, 0x1347, -0x0001}, {0x1249, 0x59B0, 0x1388, -0x0001},
    {0x120B, 0x59AD, 0x13C9, -0x0001}, {0x11CD, 0x59A9, 0x140B, -0x0001}, {0x118F, 0x59A4, 0x144D, -0x0001},
    {0x1153, 0x599E, 0x1490, -0x0001}, {0x1116, 0x5997, 0x14D4, -0x0001}, {0x10DB, 0x598F, 0x1517, -0x0001},
    {0x109F, 0x5986, 0x155C, -0x0001}, {0x1065, 0x597C, 0x15A0, -0x0001}, {0x102A, 0x5971, 0x15E6, -0x0001},
    {0x0FF1, 0x5965, 0x162C, -0x0001}, {0x0FB7, 0x5958, 0x1672, -0x0001}, {0x0F7F, 0x5949, 0x16B9, -0x0001},
    {0x0F46, 0x593A, 0x1700, -0x0001}, {0x0F0F, 0x592A, 0x1747, 0x0000}, {0x0ED7, 0x5919, 0x1790, 0x0000},
    {0x0EA1, 0x5907, 0x17D8, 0x0000}, {0x0E6B, 0x58F4, 0x1821, 0x0000}, {0x0E35, 0x58E0, 0x186B, 0x0000},
    {0x0E00, 0x58CB, 0x18B5, 0x0000}, {0x0DCB, 0x58B5, 0x1900, 0x0000}, {0x0D97, 0x589E, 0x194B, 0x0001},
    {0x0D63, 0x5886, 0x1996, 0x0001}, {0x0D30, 0x586D, 0x19E2, 0x0001}, {0x0CFD, 0x5853, 0x1A2E, 0x0001},
    {0x0CCB, 0x5838, 0x1A7B, 0x0002}, {0x0C99, 0x581C, 0x1AC8, 0x0002}, {0x0C68, 0x57FF, 0x1B16, 0x0002},
    {0x0C38, 0x57E2, 0x1B64, 0x0003}, {0x0C07, 0x57C3, 0x1BB3, 0x0003}, {0x0BD8, 0x57A3, 0x1C02, 0x0003},
    {0x0BA9, 0x5782, 0x1C51, 0x0004}, {0x0B7A, 0x5761, 0x1CA1, 0x0004}, {0x0B4C, 0x573E, 0x1CF1, 0x0005},
    {0x0B1E, 0x571B, 0x1D42, 0x0005}, {0x0AF1, 0x56F6, 0x1D93, 0x0006}, {0x0AC4, 0x56D1, 0x1DE5, 0x0007},
    {0x0A98, 0x56AB, 0x1E37, 0x0007}, {0x0A6C, 0x5684, 0x1E89, 0x0008}, {0x0A40, 0x565B, 0x1EDC, 0x0009},
    {0x0A16, 0x5632, 0x1F2F, 0x0009}, {0x09EB, 0x5609, 0x1F82, 0x000A}, {0x09C1, 0x55DE, 0x1FD6, 0x000B},
    {0x0998, 0x55B2, 0x202A, 0x000C}, {0x096F, 0x5585, 0x207F, 0x000D}, {0x0946, 0x5558, 0x20D4, 0x000E},
    {0x091E, 0x5529, 0x2129, 0x000F}, {0x08F7, 0x54FA, 0x217F, 0x0010}, {0x08D0, 0x54CA, 0x21D5, 0x0011},
    {0x08A9, 0x5499, 0x222C, 0x0012}, {0x0883, 0x5467, 0x2282, 0x0013}, {0x085D, 0x5434, 0x22DA, 0x0015},
    {0x0838, 0x5401, 0x2331, 0x0016}, {0x0813, 0x53CC, 0x2389, 0x0018}, {0x07EF, 0x5397, 0x23E1, 0x0019},
    {0x07CB, 0x5361, 0x2439, 0x001B}, {0x07A7, 0x532A, 0x2492, 0x001C}, {0x0784, 0x52F3, 0x24EB, 0x001E},
    {0x0762, 0x52BA, 0x2545, 0x0020}, {0x0740, 0x5281, 0x259E, 0x0021}, {0x071E, 0x5247, 0x25F8, 0x0023},
    {0x06FD, 0x520C, 0x2653, 0x0025}, {0x06DC, 0x51D0, 0x26AD, 0x0027}, {0x06BB, 0x5194, 0x2708, 0x0029},
    {0x069B, 0x5156, 0x2763, 0x002C}, {0x067C, 0x5118, 0x27BE, 0x002E}, {0x065C, 0x50DA, 0x281A, 0x0030},
    {0x063E, 0x509A, 0x2876, 0x0033}, {0x061F, 0x505A, 0x28D2, 0x0035}, {0x0601, 0x5019, 0x292E, 0x0038},
    {0x05E4, 0x4FD7, 0x298B, 0x003A}, {0x05C7, 0x4F95, 0x29E7, 0x003D}, {0x05AA, 0x4F52, 0x2A44, 0x0040},
    {0x058E, 0x4F0E, 0x2AA1, 0x0043}, {0x0572, 0x4EC9, 0x2AFF, 0x0046}, {0x0556, 0x4E84, 0x2B5C, 0x0049},
    {0x053B, 0x4E3E, 0x2BBA, 0x004D}, {0x0520, 0x4DF7, 0x2C18, 0x0050}, {0x0506, 0x4DB0, 0x2C76, 0x0054},
    {0x04EC, 0x4D68, 0x2CD4, 0x0057}, {0x04D2, 0x4D20, 0x2D33, 0x005B}, {0x04B9, 0x4CD7, 0x2D91, 0x005F},
    {0x04A0, 0x4C8D, 0x2DF0, 0x0063}, {0x0488, 0x4C42, 0x2E4F, 0x0067}, {0x0470, 0x4BF7, 0x2EAE, 0x006B},
    {0x0458, 0x4BAC, 0x2F0D, 0x006F}, {0x0441, 0x4B5F, 0x2F6C, 0x0074}, {0x042A, 0x4B13, 0x2FCC, 0x0078},
    {0x0413, 0x4AC5, 0x302B, 0x007D}, {0x03FC, 0x4A77, 0x308B, 0x0082}, {0x03E7, 0x4A29, 0x30EA, 0x0087},
    {0x03D1, 0x49D9, 0x314A, 0x008C}, {0x03BC, 0x498A, 0x31AA, 0x0091}, {0x03A7, 0x493A, 0x3209, 0x0096},
    {0x0392, 0x48E9, 0x3269, 0x009C}, {0x037E, 0x4898, 0x32C9, 0x00A1}, {0x036A, 0x4846, 0x3329, 0x00A7},
    {0x0356, 0x47F4, 0x3389, 0x00AD}, {0x0343, 0x47A1, 0x33E9, 0x00B3}, {0x0330, 0x474E, 0x3449, 0x00BA},
    {0x031D, 0x46FA, 0x34A9, 0x00C0}, {0x030B, 0x46A6, 0x3509, 0x00C7}, {0x02F9, 0x4651, 0x3569, 0x00CD},
    {0x02E7, 0x45FC, 0x35C9, 0x00D4}, {0x02D6, 0x45A6, 0x3629, 0x00DB}, {0x02C4, 0x4550, 0x3689, 0x00E3},
    {0x02B4, 0x44FA, 0x36E8, 0x00EA}, {0x02A3, 0x44A3, 0x3748, 0x00F2}, {0x0293, 0x444C, 0x37A8, 0x00FA},
    {0x0283, 0x43F4, 0x3807, 0x0101}, {0x0273, 0x439C, 0x3867, 0x010A}, {0x0264, 0x4344, 0x38C6, 0x0112},
    {0x0255, 0x42EB, 0x3926, 0x011B}, {0x0246, 0x4292, 0x3985, 0x0123}, {0x0237, 0x4239, 0x39E4, 0x012C},
    {0x0229, 0x41DF, 0x3A43, 0x0135}, {0x021B, 0x4185, 0x3AA2, 0x013F}, {0x020D, 0x412A, 0x3B00, 0x0148},
    {0x0200, 0x40D0, 0x3B5F, 0x0152}, {0x01F2, 0x4074, 0x3BBD, 0x015C}, {0x01E5, 0x4019, 0x3C1B, 0x0166},
    {0x01D9, 0x3FBD, 0x3C79, 0x0171}, {0x01CC, 0x3F62, 0x3CD7, 0x017B}, {0x01C0, 0x3F05, 0x3D35, 0x0186},
    {0x01B4, 0x3EA9, 0x3D92, 0x0191}, {0x01A8, 0x3E4C, 0x3DEF, 0x019C}, {0x019C, 0x3DEF, 0x3E4C, 0x01A8},
    {0x0191, 0x3D92, 0x3EA9, 0x01B4}, {0x0186, 0x3D35, 0x3F05, 0x01C0}, {0x017B, 0x3CD7, 0x3F62, 0x01CC},
    {0x0171, 0x3C79, 0x3FBD, 0x01D9}, {0x0166, 0x3C1B, 0x4019, 0x01E5}, {0x015C, 0x3BBD, 0x4074, 0x01F2},
    {0x0152, 0x3B5F, 0x40D0, 0x0200}, {0x0148, 0x3B00, 0x412A, 0x020D}, {0x013F, 0x3AA2, 0x4185, 0x021B},
    {0x0135, 0x3A43, 0x41DF, 0x0229}, {0x012C, 0x39E4, 0x4239, 0x0237}, {0x0123, 0x3985, 0x4292, 0x0246},
    {0x011B, 0x3926, 0x42EB, 0x0255}, {0x0112, 0x38C6, 0x4344, 0x0264}, {0x010A, 0x3867, 0x439C, 0x0273},
    {0x0101, 0x3807, 0x43F4, 0x0283}, {0x00FA, 0x37A8, 0x444C, 0x0293}, {0x00F2, 0x3748, 0x44A3, 0x02A3},
    {0x00EA, 0x36E8, 0x44FA, 0x02B4}, {0x00E3, 0x3689, 0x4550, 0x02C4}, {0x00DB, 0x3629, 0x45A6, 0x02D6},
    {0x00D4, 0x35C9, 0x45FC, 0x02E7}, {0x00CD, 0x3569, 0x4651, 0x02F9}, {0x00C7, 0x3509, 0x46A6, 0x030B},
    {0x00C0, 0x34A9, 0x46FA, 0x031D}, {0x00BA, 0x3449, 0x474E, 0x0330}, {0x00B3, 0x33E9, 0x47A1, 0x0343},
    {0x00AD, 0x3389, 0x47F4, 0x0356}, {0x00A7, 0x3329, 0x4846, 0x036A}, {0x00A1, 0x32C9, 0x4898, 0x037E},
    {0x009C, 0x3269, 0x48E9, 0x0392}, {0x0096, 0x3209, 0x493A, 0x03A7}, {0x0091, 0x31AA, 0x498A, 0x03BC},
    {0x008C, 0x314A, 0x49D9, 0x03D1}, {0x0087, 0x30EA, 0x4A29, 0x03E7}, {0x0082, 0x308B, 0x4A77, 0x03FC},
    {0x007D, 0x302B, 0x4AC5, 0x0413}, {0x0078, 0x2FCC, 0x4B13, 0x042A}, {0x0074, 0x2F6C, 0x4B5F, 0x0441},
    {0x006F, 0x2F0D, 0x4BAC, 0x0458}, {0x006B, 0x2EAE, 0x4BF7, 0x0470}, {0x0067, 0x2E4F, 0x4C42, 0x0488},
    {0x0063, 0x2DF0, 0x4C8D, 0x04A0}, {0x005F, 0x2D91, 0x4CD7, 0x04B9}, {0x005B, 0x2D33, 0x4D20, 0x04D2},
    {0x0057, 0x2CD4, 0x4D68, 0x04EC}, {0x0054, 0x2C76, 0x4DB0, 0x0506}, {0x0050, 0x2C18, 0x4DF7, 0x0520},
    {0x004D, 0x2BBA, 0x4E3E, 0x053B}, {0x0049, 0x2B5C, 0x4E84, 0x0556}, {0x0046, 0x2AFF, 0x4EC9, 0x0572},
    {0x0043, 0x2AA1, 0x4F0E, 0x058E}, {0x0040, 0x2A44, 0x4F52, 0x05AA}, {0x003D, 0x29E7, 0x4F95, 0x05C7},
    {0x003A, 0x298B, 0x4FD7, 0x05E4}, {0x0038, 0x292E, 0x5019, 0x0601}, {0x0035, 0x28D2, 0x505A, 0x061F},
    {0x0033, 0x2876, 0x509A, 0x063E}, {0x0030, 0x281A, 0x50DA, 0x065C}, {0x002E, 0x27BE, 0x5118, 0x067C},
    {0x002C, 0x2763, 0x5156, 0x069B}, {0x0029, 0x2708, 0x5194, 0x06BB}, {0x0027, 0x26AD, 0x51D0, 0x06DC},
    {0x0025, 0x2653, 0x520C, 0x06FD}, {0x0023, 0x25F8, 0x5247, 0x071E}, {0x0021, 0x259E, 0x5281, 0x0740},
    {0x0020, 0x2545, 0x52BA, 0x0762}, {0x001E, 0x24EB, 0x52F3, 0x0784}, {0x001C, 0x2492, 0x532A, 0x07A7},
    {0x001B, 0x2439, 0x5361, 0x07CB}, {0x0019, 0x23E1, 0x5397, 0x07EF}, {0x0018, 0x2389, 0x53CC, 0x0813},
    {0x0016, 0x2331, 0x5401, 0x0838}, {0x0015, 0x22DA, 0x5434, 0x085D}, {0x0013, 0x2282, 0x5467, 0x0883},
    {0x0012, 0x222C, 0x5499, 0x08A9}, {0x0011, 0x21D5, 0x54CA, 0x08D0}, {0x0010, 0x217F, 0x54FA, 0x08F7},
    {0x000F, 0x2129, 0x5529, 0x091E}, {0x000E, 0x20D4, 0x5558, 0x0946}, {0x000D, 0x207F, 0x5585, 0x096F},
    {0x000C, 0x202A, 0x55B2, 0x0998}, {0x000B, 0x1FD6, 0x55DE, 0x09C1}, {0x000A, 0x1F82, 0x5609, 0x09EB},
    {0x0009, 0x1F2F, 0x5632, 0x0A16}, {0x0009, 0x1EDC, 0x565B, 0x0A40}, {0x0008, 0x1E89, 0x5684, 0x0A6C},
    {0x0007, 0x1E37, 0x56AB, 0x0A98}, {0x0007, 0x1DE5, 0x56D1, 0x0AC4}, {0x0006, 0x1D93, 0x56F6, 0x0AF1},
    {0x0005, 0x1D42, 0x571B, 0x0B1E}, {0x0005, 0x1CF1, 0x573E, 0x0B4C}, {0x0004, 0x1CA1, 0x5761, 0x0B7A},
    {0x0004, 0x1C51, 0x5782, 0x0BA9}, {0x0003, 0x1C02, 0x57A3, 0x0BD8}, {0x0003, 0x1BB3, 0x57C3, 0x0C07},
    {0x0003, 0x1B64, 0x57E2, 0x0C38}, {0x0002, 0x1B16, 0x57FF, 0x0C68}, {0x0002, 0x1AC8, 0x581C, 0x0C99},
    {0x0002, 0x1A7B, 0x5838, 0x0CCB}, {0x0001, 0x1A2E, 0x5853, 0x0CFD}, {0x0001, 0x19E2, 0x586D, 0x0D30},
    {0x0001, 0x1996, 0x5886, 0x0D63}, {0x0001, 0x194B, 0x589E, 0x0D97}, {0x0000, 0x1900, 0x58B5, 0x0DCB},
    {0x0000, 0x18B5, 0x58CB, 0x0E00}, {0x0000, 0x186B, 0x58E0, 0x0E35}, {0x0000, 0x1821, 0x58F4, 0x0E6B},
    {0x0000, 0x17D8, 0x5907, 0x0EA1}, {0x0000, 0x1790, 0x5919, 0x0ED7}, {0x0000, 0x1747, 0x592A, 0x0F0F},
    {-0x0001, 0x1700, 0x593A, 0x0F46}, {-0x0001, 0x16B9, 0x5949, 0x0F7F}, {-0x0001, 0x1672, 0x5958, 0x0FB7},
    {-0x0001, 0x162C, 0x5965, 0x0FF1}, {-0x0001, 0x15E6, 0x5971, 0x102A}, {-0x0001, 0x15A0, 0x597C, 0x1065},
    {-0x0001, 0x155C, 0x5986, 0x109F}, {-0x0001, 0x1517, 0x598F, 0x10DB}, {-0x0001, 0x14D4, 0x5997, 0x1116},
    {-0x0001, 0x1490, 0x599E, 0x1153}, {-0x0001, 0x144D, 0x59A4, 0x118F}, {-0x0001, 0x140B, 0x59A9, 0x11CD},
    {-0x0001, 0x13C9, 0x59AD, 0x120B}, {-0x0001, 0x1388, 0x59B0, 0x1249}, {-0x0001, 0x1347, 0x59B2, 0x1288},
    {-0x0001, 0x1307, 0x59B3, 0x12C7},
};

/* The resampling filter of the reverb: every second of its 39 weights. The ones between are 0, but for 4000h in the
 * middle. */
static const int16_t taps[20] = {
    -0x0001, 0x0002, -0x000A, 0x0023, -0x0067, 0x010A, -0x0268, 0x0534, -0x0B90, 0x2806,
    0x2806, -0x0B90, 0x0534, -0x0268, 0x010A, -0x0067, 0x0023, -0x000A, 0x0002, -0x0001
};

/* ---- interrupt ---- */

/* An access to the memory at a byte address. */
static void touch(PsxSpu *s, uint32_t address)
{
    if (address != s->watch || s->flag) return;
    s->flag = 1;
    if (s->irq) s->irq(s->user, 1);
}

static void set_watch(PsxSpu *s)
{
    int on = (REG(ATTR) & (ENABLE | IRQ_ON)) == (ENABLE | IRQ_ON);
    s->watch = on ? REG(IRQA) * 8u : 0xFFFFFFFFu;
    if (!on && s->flag) {
        s->flag = 0;
        if (s->irq) s->irq(s->user, 0);
    }
    if (ALWAYS_COMPARED) touch(s, s->transfer);
}

/* ---- transfers ---- */

static uint16_t *next_halfword(PsxSpu *s)
{
    uint16_t *at = &s->ram[s->transfer >> 1];
    if (!ALWAYS_COMPARED) touch(s, s->transfer);
    s->transfer = (s->transfer + 2) & 0x7FFFE;
    if (ALWAYS_COMPARED) touch(s, s->transfer);
    return at;
}

static void push(PsxSpu *s, uint16_t value)
{
    if (s->fifo_count == PSX_SPU_FIFO) return;
    s->fifo[(s->fifo_first + s->fifo_count++) % PSX_SPU_FIFO] = value;
}

static uint16_t pop(PsxSpu *s)
{
    uint16_t value = s->fifo[s->fifo_first];
    s->fifo_first = (s->fifo_first + 1) % PSX_SPU_FIFO;
    s->fifo_count--;
    return value;
}

/* One halfword goes along with each voice. */
static void move(PsxSpu *s)
{
    if (s->sending) {
        for (int i = 0; i < PSX_SPU_VOICES && s->fifo_count; i++) *next_halfword(s) = pop(s);
        s->sending = s->fifo_count != 0;
    } else if (MODE(REG(ATTR)) == DMA_READ && REG(ATTR) & ENABLE) {
        for (int i = 0; i < PSX_SPU_VOICES && s->fifo_count < PSX_SPU_FIFO; i++) push(s, *next_halfword(s));
    }
    if (ALWAYS_COMPARED) touch(s, s->transfer); /* comes back after each acknowledge */
}

void psx_spu_dma_write(PsxSpu *s, uint32_t word)
{
    *next_halfword(s) = (uint16_t)word;
    *next_halfword(s) = (uint16_t)(word >> 16);
}

uint32_t psx_spu_dma_read(PsxSpu *s)
{
    if (s->fifo_count < 2) /* the caller is faster than the chip */
        while (s->fifo_count < PSX_SPU_FIFO) push(s, *next_halfword(s));
    uint32_t low = pop(s);
    return low | (uint32_t)pop(s) << 16;
}

static void refresh_status(PsxSpu *s)
{
    unsigned attr = REG(ATTR), v = attr & 0x3F;
    if (attr & ENABLE) {
        if (MODE(attr) == DMA_WRITE) v |= WRITE_REQUEST | 0x80;
        if (MODE(attr) == DMA_READ && s->fifo_count == PSX_SPU_FIFO) v |= READ_REQUEST | 0x80;
    }
    if (s->flag) v |= 0x40;
    if (s->sending) v |= 0x0400;
    if ((s->capture - STATUS_LATE) & 0x200) v |= 0x0800;
    s->status = (uint16_t)v;
}

/* ---- envelopes and volume sweeps ---- */

enum { EXPONENTIAL = 1, DECREASE = 2, NEGATIVE = 4 };

/* All envelopes with the same period step together, on a count that nothing restarts: a period of 1 << p in the samples
 * whose number modulo the period is half of it, so in each sample those with p = 0 and at most one other p. Returns a bit
 * for each p. */
static uint32_t periods_due(uint32_t time)
{
    uint32_t lowest = time & (0u - time);
    return 1 | (lowest & 0x7FFF) << 1;
}

/* The new level of an envelope that steps now. */
static int16_t stepped(int level, int rate, int kind, int slow)
{
    int shift = rate >> 2, down = kind & DECREASE, add = 7 - (rate & 3);
    if (kind & EXPONENTIAL ? down || kind & NEGATIVE : !down != !(kind & NEGATIVE)) add = ~add;
    if (shift < 11) add *= 1 << (11 - shift);
    if (slow && shift < 11) add >>= shift == 10 ? 1 : 2;
    if (kind & EXPONENTIAL && down) add = add * level >> 15;
    return (int16_t)limit(level + add);
}

/* The level one sample later. rate: bits 0-1 step, 2-6 shift; 7Fh never steps. */
static inline int16_t slide(uint32_t due, int level, int rate, int kind)
{
    int shift = rate >> 2, period = shift > 26 ? 15 : shift > 11 ? shift - 11 : 0, slow = 0;
    if (kind & DECREASE) {
        if (kind & NEGATIVE ? !(kind & EXPONENTIAL) && level >= 0 : level <= 0) return 0;
    } else if (kind & EXPONENTIAL && (level >= SLOW_FROM || level < -SLOW_FROM)) {
        slow = 1;
        period = shift >= 30 ? shift - 25 : shift >= 24 ? 15 : shift >= 11 ? shift - 9 : shift == 10; /* 30, 31: measured */
    }
    if (!(due >> period & 1) || rate == 0x7F) return (int16_t)level;
    return stepped(level, rate, kind, slow);
}

static inline void step_volume(uint32_t due, int16_t *level, unsigned reg)
{
    if (!(reg & 0x8000)) *level = (int16_t)(reg << 1);
    else *level = slide(due, *level, reg & 0x7F, (reg >> 14 & 1) | (reg >> 12 & 2) | (reg >> 10 & 4));
}

/* The rate and kind of the envelope follow from the phase and the registers; done again when one of them changes. */
static void set_phase(PsxSpuVoice *v, const uint16_t *reg, int phase)
{
    unsigned attack = reg[ADSR1 >> 1], sustain = reg[ADSR2 >> 1];
    v->phase = (uint8_t)phase;
    v->rate = 0x7F;
    v->kind = 0;
    if (phase == ATTACK) {
        v->rate = attack >> 8 & 0x7F;
        v->kind = (uint8_t)(attack >> 15);
    } else if (phase == DECAY) {
        v->rate = (attack >> 4 & 15) << 2;
        v->kind = EXPONENTIAL | DECREASE;
    } else if (phase == SUSTAIN) {
        v->rate = sustain >> 6 & 0x7F;
        v->kind = (uint8_t)(sustain >> 15 | (sustain >> 13 & 2));
    } else if (phase == RELEASE) {
        v->rate = (sustain & 31) == 31 ? 0x7F : (uint8_t)((sustain & 31) << 2);
        v->kind = (sustain >> 5 & 1) | DECREASE;
    }
}

static inline void step_envelope(uint32_t due, PsxSpuVoice *v, const uint16_t *reg)
{
    int level = v->level;
    if (v->phase <= DECAY) {
        if (v->phase == OFF) level = 0;
        if (v->phase == ATTACK && level == 0x7FFF) set_phase(v, reg, DECAY);
        if (v->phase == DECAY && (level >> 11 & 15) <= (reg[ADSR1 >> 1] & 15) && level != 0x7FFF) set_phase(v, reg, SUSTAIN);
    }
    v->level = slide(due, level, v->rate, v->kind);
}

/* ---- voices ---- */

/* Four samples. */
static void decode(PsxSpuVoice *v, unsigned data)
{
    static const int8_t factor[16][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}}; /* 5-15 are like 0 */
    int shift = v->header & 15, keep = -1, f0 = factor[v->header >> 4 & 15][0], f1 = factor[v->header >> 4 & 15][1];
    int old = v->old, older = v->older;
    int place = (v->first + v->ahead) & 12; /* that sum is a multiple of 4 */
    int16_t *to = &v->sample[place], *also = &v->sample[place ? place : 16];
    if (shift > 12) {
        shift = SHIFT_13_IS_9 ? 9 : 15;
        keep = SHIFT_13_IS_9 ? -1 : -0x80; /* the sign makes -80h or 0 */
    }
    for (int i = 0; i < 4; i++, data >>= 4) {
        int t = (int16_t)(data << 12) >> shift & keep;
        if (XA_ROUNDING) t += (old * f0 + older * f1 + 32) / 64;
        else t += ((old * f0 >> (6 - DECODER_GUARD)) + (older * f1 >> (6 - DECODER_GUARD))) >> DECODER_GUARD;
        older = old;
        also[i] = to[i] = (int16_t)(old = limit(t));
    }
    v->old = (int16_t)old;
    v->older = (int16_t)older;
    v->ahead += 4;
}

/* An address with bit 3 set enters its block in the middle: what lies there is the header for the first four samples. */
static void enter(PsxSpuVoice *v, uint32_t address)
{
    v->block = address & 0x7FFF0;
    v->middle = address & 8;
    v->half = v->middle ? 4 : 0;
}

/* The two reads of a voice in each sample: the header, again and again, and a halfword of samples when they run short. */
static void read_block(PsxSpu *s, int n, PsxSpuVoice *v, uint16_t *reg, int hungry)
{
    if (END_WITH_NEXT && hungry && v->half == 7 && (v->header & (LOOP_END | LOOP_REPEAT)) == LOOP_END) set_phase(v, reg, OFF);
    if (hungry && v->half == 7) enter(v, v->header & LOOP_END ? reg[LSAX >> 1] * 8u : v->block + 16);
    v->header = s->ram[(v->block | v->middle) >> 1];
    touch(s, v->block | v->middle);
    if (v->header & LOOP_START && !v->loop_locked) reg[LSAX >> 1] = (uint16_t)(v->block >> 3);
    if (hungry) {
        v->half++;
        v->middle = 0;
        decode(v, s->ram[(v->block >> 1) + v->half]);
        if (v->half == 7 && v->header & LOOP_END) s->ended |= 1u << n;
    }
    /* & instead of &&: the first half is as good as random, the whole is rare */
    if ((v->half == 4) & (v->block + 8 == s->watch)) touch(s, v->block + 8);
    if (!END_WITH_NEXT && (v->half == 7) & ((v->header & (LOOP_END | LOOP_REPEAT)) == LOOP_END)) set_phase(v, reg, OFF);
}

static int interpolate(const PsxSpuVoice *v)
{
    const int16_t *w = weight[v->counter >> 4], *x = &v->sample[v->first];
    int sum = 0;
    for (int i = 0; i < 4; i++) sum += WEIGHT_CUT ? product(w[i], x[i]) : w[i] * x[i];
    return sum >> (WEIGHT_CUT ? GUARD : 15);
}

static void advance(PsxSpuVoice *v, int pitch, int modulated, int by)
{
    if (modulated) {
        int factor = by + 0x8000;
        if (PITCH_IGNORES_BIT0) factor &= 0xFFFE;
        pitch = ((int16_t)pitch * factor >> 15) & 0xFFFF; /* the sign of a pitch above 7FFFh is a fault of the chip */
    }
    if (pitch > PITCH_LIMIT) pitch = PITCH_LIMIT;
    pitch += v->counter;
    v->counter = pitch & 0xFFF;
    v->first = (v->first + (pitch >> 12)) & 15;
    v->ahead -= pitch >> 12;
}

static void look_at_keys(PsxSpu *s)
{
    uint32_t on = s->key_on & ~s->key_fresh, off = s->key_off & ~s->key_fresh & ~on;
    s->key_on = s->key_off = 0;
    s->key_fresh = on;
    for (int n = 0; (on | off) >> n; n++) { /* never 24 or more, see the write */
        if (on >> n & 1) s->voice[n].wait = KEY_SERVICE + KEY_SILENT;
        if (off >> n & 1 && s->voice[n].phase != OFF) set_phase(&s->voice[n], &s->reg[n * 8], RELEASE);
    }
}

/* The first samples after a key on: silent, while the first block is read. */
static void start_note(PsxSpu *s, int n, PsxSpuVoice *v, const uint16_t *reg)
{
    if (v->wait == KEY_SILENT) {
        enter(v, reg[SSA >> 1] * 8u);
        v->counter = 0;
        v->first = v->ahead = 0;
        set_phase(v, reg, ATTACK);
        s->ended &= ~(1u << n);
    }
    if (v->wait > 1) v->loop_locked = 0;
    v->level = 0;
}

/* What one sample needs of the common registers: a bit for each voice, or for each period. */
typedef struct Common { uint32_t due, noisy, modulated; int enabled; } Common;

/* One sample of a voice, after its envelope. before: that of the voice before it. The output uses the envelope as the last
 * sample left it. */
static inline int run_voice(PsxSpu *s, int n, const Common *c, int before)
{
    PsxSpuVoice *v = &s->voice[n];
    uint16_t *reg = &s->reg[n * 8];
    int wait = v->wait, starting = wait && wait <= KEY_SILENT, out = 0;

    if (starting) start_note(s, n, v, reg);
    read_block(s, n, v, reg, v->ahead <= READ_AHEAD && wait != KEY_SILENT);
    if (END_CUTS_AT_ONCE && v->phase == OFF) v->level = 0;

    if (v->level) out = (c->noisy >> n & 1 ? (int16_t)s->noise : interpolate(v)) * v->level >> 15;
    v->out = (int16_t)out;

    if (!c->enabled) set_phase(v, reg, OFF);
    if (!starting) step_envelope(c->due, v, reg);
    if (!starting || (KEY_SKIPS && wait == 1)) advance(v, reg[PITCH >> 1], c->modulated >> n & 1, before);
    if (wait) v->wait--;
    return out;
}

/* The noise is clocked at the start of each quarter of its period, and in some quarters halfway too. */
static void step_noise(PsxSpu *s)
{
    static const uint8_t halfway[4] = {0, 1, 5, 7}; /* by the frequency step: a bit for each quarter */
    unsigned shift = REG(ATTR) >> 10 & 15, quarter = 0x8000u >> shift, at = s->time & (quarter - 1);
    if (at && !(at == quarter / 2 && halfway[REG(ATTR) >> 8 & 3] >> (s->time / quarter & 3) & 1)) return;
    unsigned l = s->noise;
    s->noise = (uint16_t)(l << 1 | ((l >> 15 ^ l >> 12 ^ l >> 11 ^ l >> 10 ^ 1) & 1));
}

/* ---- reverb ---- */

/* Without a valid memory size the capture buffers and the reverb stay at their place. */
static int size_valid(const PsxSpu *s) { return (REG(RAM_CTRL) >> 2 & 3) == 1 || (REG(RAM_CTRL) >> 2 & 3) == 2; }

/* An offset is a register times 8, perhaps minus something, in 19 bits. It wraps once only, at the end of the memory. */
static int16_t *echo_cell(PsxSpu *s, int offset)
{
    uint32_t at = s->echo + ((uint32_t)offset & 0x7FFFF);
    if (at > 0x7FFFF) at = (at - 0x80000 + REG(ESA) * 8u) & 0x7FFFE;
    touch(s, at); /* also for a write that does not happen */
    return (int16_t *)&s->ram[at >> 1];
}

static int negated(int volume) { return volume == -0x8000 ? 0x7FFF : -volume; }

/* A reflection: towards the input with the strength vIIR. */
static int reflect(int input, int before, int strength)
{
    int sum = product(input, strength);
    if (strength != -0x8000) sum += product(before, (0x8000 - strength) & ~1);
    else if (before != -0x8000) sum -= before * (2 << GUARD); /* a fault of the chip: the wrong sign */
    return saturate(sum);
}

/* The 22,050 Hz step of one side; the memory accesses are in the order of the chip. */
static int echo_step(PsxSpu *s, int side, int input)
{
    const uint16_t *reg = &REG(REVERB);
    const int16_t *vol = (const int16_t *)reg;
    enum { D_APF1, D_APF2, V_IIR, V_COMB1, V_COMB2, V_COMB3, V_COMB4, V_WALL, V_APF1, V_APF2, M_SAME, M_COMB1 = 12,
           M_COMB2 = 14, D_SAME = 16, M_DIFF = 18, M_COMB3 = 20, M_COMB4 = 22, D_DIFF = 24, M_APF1 = 26, M_APF2 = 28,
           V_IN = 30 };
#define CELL(r, minus) echo_cell(s, reg[(r) + side] * 8 - (minus))
    int on = REG(ATTR) & REVERB_ON, sum;
    int16_t *cell;

    input = product(input, vol[V_IN + side]);
    int same = saturate(input + product(*CELL(D_SAME, 0), vol[V_WALL]));
    same = reflect(same, *CELL(M_SAME, 2), vol[V_IIR]);
    int diff = saturate(input + product(*echo_cell(s, reg[D_DIFF + !side] * 8), vol[V_WALL])); /* the other side's */
    cell = CELL(M_SAME, 0);
    if (on) *cell = (int16_t)same;
    diff = reflect(diff, *CELL(M_DIFF, 2), vol[V_IIR]);
    sum = product(*CELL(M_COMB1, 0), vol[V_COMB1]);
    cell = CELL(M_DIFF, 0);
    if (on) *cell = (int16_t)diff;
    sum += product(*CELL(M_COMB2, 0), vol[V_COMB2]);
    sum += product(*CELL(M_COMB3, 0), vol[V_COMB3]);
    sum += product(*CELL(M_COMB4, 0), vol[V_COMB4]);

    int a = *CELL(M_APF1, reg[D_APF1] * 8), b = *CELL(M_APF2, reg[D_APF2] * 8);
    int l = saturate(sum + product(a, negated(vol[V_APF1])));
    cell = CELL(M_APF1, 0);
    if (on) *cell = (int16_t)l;
    l = saturate(product(l, vol[V_APF1]) + a * (1 << GUARD) + product(b, negated(vol[V_APF2])));
    cell = CELL(M_APF2, 0);
    if (on) *cell = (int16_t)l;
    return saturate(product(l, vol[V_APF2]) + b * (1 << GUARD));
#undef CELL
}

/* Takes the input of one 44,100 Hz sample and gives the reverb's output. The sides take turns: one makes a step, the
 * other is between two and has only the middle weight of the filter. */
static void reverb(PsxSpu *s, const int in[2], int wet[2])
{
    int side = s->time & 1, sum, at;
    s->echo_in_at = at = s->echo_in_at ? s->echo_in_at - 1 : PSX_SPU_TAPS - 1;
    for (int c = 0; c < 2; c++) s->echo_in[c][at] = s->echo_in[c][at + PSX_SPU_TAPS] = (int16_t)saturate(in[c]);

    const int16_t *x = &s->echo_in[side][at];
    sum = product(x[19], 0x4000);
    for (int i = 0; i < 20; i++) sum += product(x[i * 2], taps[i]);
    int result = echo_step(s, side, saturate(sum));

    if (!side) s->echo_out_at = s->echo_out_at ? s->echo_out_at - 1 : 19;
    at = s->echo_out_at;
    s->echo_out[side][at] = s->echo_out[side][at + 20] = (int16_t)result;
    x = &s->echo_out[side][at];
    sum = 0;
    for (int i = 0; i < 20; i++) sum += x[i] * taps[i] >> (14 - GUARD);
    wet[side] = saturate(sum);
    /* The left side's last step was in the sample before, with the same place in the ring; the right side's has the place
     * before that, which is one further. */
    wet[!side] = s->echo_out[!side][at + 9 + !side];

    if (side && size_valid(s)) {
        s->echo += 2;
        if (s->echo > 0x7FFFE) s->echo = REG(ESA) * 8u;
    }
}

/* ---- one sample ---- */

static void capture(PsxSpu *s, const int16_t cd[2])
{
    const int16_t value[4] = {cd[0], cd[1], s->voice[1].out, s->voice[3].out};
    int valid = size_valid(s);
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t at = i * 0x400 + s->capture;
        s->ram[at >> 1] = (uint16_t)value[i];
        if (valid) touch(s, at);
    }
    if (valid) s->capture = (s->capture + 2) & 0x3FF;
}

void psx_spu_sample(PsxSpu *s, const int16_t cd[2], int16_t out[2])
{
    unsigned attr = REG(ATTR);
    Common common = {periods_due(s->time), BOTH(NON), BOTH(PMON) & ~1u, attr & ENABLE};
    int32_t voice[PSX_SPU_VOICES], echoing[PSX_SPU_VOICES];
    int dry[2] = {0, 0}, in[2] = {0, 0}, wet[2];
    uint32_t echo_bits = BOTH(EON);

    move(s);
    if (s->time % KEY_LOOK == 0) look_at_keys(s);
    for (int n = 0, before = 0; n < PSX_SPU_VOICES; n++) {
        voice[n] = before = run_voice(s, n, &common, before);
        echoing[n] = -(int32_t)(echo_bits >> n & 1);
    }
    for (int c = 0; c < 2; c++) {
        int16_t *volume = s->voice_volume[c];
        if (attr & UNMUTE) {
            int32_t all = 0, echo = 0;
            for (int n = 0; n < PSX_SPU_VOICES; n++) {
                int32_t part = product(voice[n], volume[n]);
                all += part;
                echo += part & echoing[n];
            }
            dry[c] = all;
            in[c] = echo;
        }
        for (uint32_t left = s->moving[c], n = 0; left; left >>= 1, n++) {
            if (!(left & 1)) continue;
            step_volume(common.due, &volume[n], s->reg[n * 8 + (uint32_t)c]);
            if (!(s->reg[n * 8 + (uint32_t)c] & 0x8000)) s->moving[c] &= ~(1u << n); /* a fixed volume has arrived */
        }
    }
    step_noise(s);
    capture(s, cd);

    for (int c = 0; c < 2; c++) {
        int part = product(cd[c], (int16_t)REG(AVOLL + c * 2));
        if (attr & CD_ON) dry[c] += part;
        if (attr & CD_REVERB && (attr & CD_ON || !CD_REVERB_NEEDS_INPUT)) in[c] += part;
    }
    reverb(s, in, wet);
    for (int c = 0; c < 2; c++) {
        int sum = saturate(dry[c] + product(wet[c], (int16_t)REG(EVOLL + c * 2)));
        out[c] = (int16_t)limit(sum * s->volume[c] >> 15);
        step_volume(common.due, &s->volume[c], REG(MVOLL + c * 2));
    }
    refresh_status(s);
    s->time++;
}

/* ---- registers ---- */

void psx_spu_reset(PsxSpu *s)
{
    void (*irq)(void *, int) = s->irq;
    void *user = s->user;
    memset(s, 0, sizeof *s);
    s->irq = irq;
    s->user = user;
    REG(RAM_CTRL) = 4;
    s->watch = 0xFFFFFFFFu;
    for (int n = 0; n < PSX_SPU_VOICES; n++) {
        set_phase(&s->voice[n], &s->reg[n * 8], OFF);
        s->voice[n].ahead = 4; /* silence, so that no voice ever runs short */
    }
}

uint16_t psx_spu_peek(const PsxSpu *s, uint32_t address)
{
    unsigned a = address & 0x3FE;
    if (a < MVOLL && (a & 15) == ENVX) return (uint16_t)s->voice[a >> 4].level;
    if (a >= VOLXL && a < VOLXL_END) return (uint16_t)s->voice_volume[a >> 1 & 1][(a - VOLXL) >> 2];
    switch (a) {
    case ENDX: return (uint16_t)s->ended;
    case ENDX + 2: return (uint16_t)(s->ended >> 16);
    case STATX: return s->status;
    case MVOLXL:
    case MVOLXL + 2: return (uint16_t)s->volume[a >> 1 & 1];
    }
    return REG(a);
}

uint16_t psx_spu_read(PsxSpu *s, uint32_t address) { return psx_spu_peek(s, address); }

static void write_attr(PsxSpu *s, unsigned before, unsigned value)
{
    unsigned mode = MODE(value);
    if (mode == MANUAL_WRITE) { /* every time, also without a change */
        s->sending = s->fifo_count != 0;
    } else if (mode != STOP && mode != MODE(before)) {
        s->fifo_count = 0;
        s->sending = 0;
    }
    set_watch(s);
}

void psx_spu_write(PsxSpu *s, uint32_t address, uint16_t value)
{
    unsigned a = address & 0x3FE, before = REG(a), high = a & 2 ? 16 : 0, own = a & 15;
    REG(a) = value;
    if (a < MVOLL) {
        PsxSpuVoice *v = &s->voice[a >> 4];
        if (own < PITCH) s->moving[own >> 1] |= 1u << (a >> 4);
        if (own == ENVX) v->level = (int16_t)value;
        if (own == LSAX) v->loop_locked = 1;
        if (own == ADSR1 || own == ADSR2) set_phase(v, &s->reg[(a >> 4) * 8], v->phase);
        return;
    }
    switch (a) {
    case KON:
    case KON + 2: s->key_on = ((s->key_on & 0xFFFF0000u >> high) | (uint32_t)value << high) & 0xFFFFFF; break;
    case KOF:
    case KOF + 2: s->key_off = ((s->key_off & 0xFFFF0000u >> high) | (uint32_t)value << high) & 0xFFFFFF; break;
    case ENDX:
    case ENDX + 2: s->ended &= 0xFFFF0000u >> high; break; /* any value clears it */
    case ESA: s->echo = value * 8u; break;
    case IRQA: set_watch(s); break;
    case TSA:
        s->transfer = value * 8u;
        if (ALWAYS_COMPARED) touch(s, s->transfer);
        break;
    case DATA:
        if (MODE(REG(ATTR)) < DMA_WRITE) push(s, value);
        break;
    case ATTR: write_attr(s, before, value); break;
    }
}
