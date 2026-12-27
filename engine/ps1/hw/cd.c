/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "cd.h"
#include <string.h>

/* ---- times in CPU cycles: measured ones where the documents have them, the others are estimates ---- */

#define SECOND 33868800
enum {
    SECTOR = 451584,             /* single speed: 588 samples of 768 cycles; double speed takes half */
    PICKUP = 48351,              /* command written to command taken, on average, motor on */
    PICKUP_STOPPED = 21746,      /* the same, motor off */
    ANSWER = 2050,               /* command taken to its interrupt */
    ANSWER_INIT = 30000,         /* the same for Init and ReadTOC */
    AFTER_ACK = 30500,           /* interrupt acknowledged to the next one: measured 0.4 to 1.4 ms */
    GETID = 18944,               /* first to second answer */
    PAUSE = 2168860, PAUSE_DOUBLE = 1097107, PAUSE_IDLE = 7666,
    STOP = 13863626, STOP_DOUBLE = 25845878, STOP_IDLE = 7547,
    INIT = 476300,
    TOC = SECOND,
    SEEK = 330000, SEEK_DOUBLE = 640000, /* the shortest seek; the first sector arrives one sector later */
    SEEK_PER_SECTOR = 104,       /* estimate: 1 s across the disc */
    FAR = 2250, SEEK_FAR = 9950000, /* sectors from which the whole head moves, and what that adds. Not documented:
                                     * chosen so that games load as they do with the earlier ports */
    SPIN_UP = SECOND,            /* estimate */
    DETECT = 2 * SECOND,         /* estimate: motor on to disc known, after the shell was closed */
    COAST = SECOND,              /* estimate: shell opened to motor bit off */
    RESTART = 0x400000,          /* the wait that Reset asks for */
    GETQ = SECOND,               /* estimate */
    GETQ_MISS = 8 * SECOND,
    GETQ_MISS_AGAIN = 2 * SECOND,
    SESSION_MISS = 2 * SECOND,   /* estimate, also for the second error */
    SETTLE = 6000,               /* psx_cd_speed: how long the program leaves the drive alone when it has done with a sector */
    AUDIO_MISS = 5 * SECOND,     /* no sector header in an audio track: measured 3.7 to 8.5 s */
};
#define RETRIES (40LL * SECOND)  /* ReadN on a bad sector: measured 30 to 51 s */

static int64_t seek_time(int32_t from, int32_t to, int twice)
{
    int32_t distance = from < to ? to - from : from - to;
    return (twice ? SEEK_DOUBLE : SEEK) + (int64_t)distance * SEEK_PER_SECTOR + (distance >= FAR ? SEEK_FAR : 0);
}

/* ---- where the documents disagree or are silent: the choice made ---- */

enum {
    RESUME_BACK = 1,            /* Read after Pause begins so many sectors before the last one; older text: 0 */
    PAUSE_FAILS_IN_SEEK = 1,    /* error 80h, and the seek goes on */
    AUDIO_SECTORS_AS_DATA = 0,  /* 1: Read with Setmode bit 0 sends INT1 for audio sectors too */
    DROP_RESULT_ON_ACK = 0,     /* an acknowledged interrupt takes its unread answer along */
    CDDA_FILTER = 1,            /* 0: audio samples only go through the volume matrix, without the 15 samples of delay */
    XA_RESTARTS = 0,            /* 1: a new Read begins with a decoder of zeros */
    LEAD_OUT = 17000,           /* sectors after the end that can still be found; measured between 16,000 and 18,300 */
    FAST_STEP = 10,             /* sectors that Forward and Backward move for each one they play */
    MODE_AT_RESET = 0x20
};
static const uint8_t version[4] = {0x97, 0x01, 0x10, 0xC2}; /* controller of the SCPH-5501 */

#define NEVER INT64_MAX
enum { CDDA = 1, AUTOPAUSE = 2, REPORT = 4, FORM2 = 0x10, WHOLE = 0x20, FILTER = 8, XA = 0x40, DOUBLE = 0x80 }; /* mode */
enum { ERROR = 1, MOTOR = 2, SEEK_ERROR = 4, ID_ERROR = 8, SHELL = 0x10, READING = 0x20, SEEKING = 0x40, PLAYING = 0x80 };
enum { READY = 1, COMPLETE, ACKNOWLEDGE, END, FAILED }; /* interrupts */
enum { BAD_VALUE = 0x10, BAD_COUNT = 0x20, BAD_COMMAND = 0x40, NOT_READY = 0x80 };
enum { NONE, SEEKS, PAUSES, STOPS, STARTS, INITS, FAILS, SESSION_FAILS, QUERIES, QUERY_FAILS }; /* operations */
enum { XA_37800, XA_18900, CD_AUDIO }; /* kinds of sound */

/* ---- positions ---- */

static uint8_t bcd(int v) { return (uint8_t)(v / 10 * 16 + v % 10); }
static int is_bcd(int v) { return (v & 15) < 10 && v >> 4 < 10; }
static int from_bcd(int v) { return (v >> 4) * 10 + (v & 15); }

static void to_msf(int32_t sectors, uint8_t out[3])
{
    out[0] = bcd(sectors / 4500 % 100);
    out[1] = bcd(sectors / 75 % 60);
    out[2] = bcd(sectors % 75);
}

/* The Q channel of a sector: track, index, position in the track, position on the disc. Returns 1 for an audio track. */
static int position(const PsxCd *c, int32_t lba, uint8_t q[8])
{
    const PsxCdTrack *t = c->disc.track;
    int n = 0, before;
    if (lba >= c->disc.end) {
        q[0] = 0xAA, q[1] = 1;
        to_msf(lba - c->disc.end, q + 2);
    } else {
        while (n + 1 < c->disc.tracks && lba >= t[n + 1].start - t[n + 1].pregap) n++;
        before = lba < t[n].start;
        q[0] = bcd(n + 1), q[1] = !before;
        to_msf(before ? t[n].start - 1 - lba : lba - t[n].start, q + 2);
    }
    to_msf(lba + 150, q + 5);
    return lba < c->disc.end ? t[n].audio : c->disc.tracks && t[c->disc.tracks - 1].audio;
}

static int is_audio(const PsxCd *c, int32_t lba)
{
    uint8_t q[8];
    return position(c, lba, q);
}

/* The areas around the tracks hold empty sectors. Returns 0 for a bad sector, which is empty too. */
static int fetch(PsxCd *c, int32_t lba, int audio, uint8_t *raw)
{
    int inside = lba >= 0 && lba < c->disc.end;
    if (inside && c->disc.read && c->disc.read(c->disc.user, lba, raw)) return 1;
    memset(raw, 0, PSX_CD_RAW);
    if (audio) return !inside;
    memset(raw + 1, 0xFF, 10);
    to_msf(lba + 150, raw + 12);
    raw[15] = 2;
    return !inside;
}

/* ---- answers and interrupts ---- */

static uint8_t status(const PsxCd *c)
{
    return (uint8_t)((c->motor ? MOTOR : 0) | (c->was_open ? SHELL : 0) | c->activity);
}

static void line(PsxCd *c)
{
    uint8_t level = (c->flags & c->mask) != 0;
    if (level == c->level) return;
    c->level = level;
    if (c->irq) c->irq(c->user, level);
}

static void set_result(PsxCd *c, const uint8_t *data, int count)
{
    memset(c->result, 0, sizeof c->result);
    memcpy(c->result, data, (size_t)count);
    c->results = (uint8_t)count;
    c->result_next = 0;
}

static void raise_flag(PsxCd *c, int cause)
{
    c->flags = (uint8_t)((c->flags & 0x18) | cause);
    line(c);
}

static void later(PsxCdReply *r, int status, int second)
{
    memset(r, 0, sizeof *r);
    r->count = second ? 2 : 1;
    r->data[0] = (uint8_t)status, r->data[1] = (uint8_t)second;
}

static int post(PsxCd *c, PsxCdReply *r, int cause)
{
    if (!r->count) return 0;
    set_result(c, r->data, r->count);
    r->count = 0;
    raise_flag(c, cause);
    return 1;
}

/* ---- the drive ---- */

static void stand(PsxCd *c)
{
    c->activity = c->fast = 0;
    c->operation = NONE;
    c->sector_at = c->operation_at = NEVER;
}

static void motor_off(PsxCd *c)
{
    stand(c);
    c->motor = 0, c->motor_at = NEVER;
    c->header_valid = 0;
    if (c->disc.tracks) c->head = c->resume = c->disc.track[0].start;
}

/* The motor turns, or begins to: the time from when on the drive can work. */
static int64_t spin(PsxCd *c)
{
    if (!c->motor && (c->motor_at == NEVER || !c->motor_next)) c->motor_at = c->now + SPIN_UP, c->motor_next = 1;
    int64_t at = c->motor ? c->now : c->motor_at;
    return at > c->known_at ? at : c->known_at;
}

static void operate(PsxCd *c, int operation, int64_t at, int reply)
{
    c->operation = (uint8_t)operation;
    c->operation_at = at;
    c->reply = (uint8_t)reply;
    c->sector_at = NEVER;
    c->ready.count = 0;
}

static void fail(PsxCd *c, int64_t wait, int code)
{
    operate(c, FAILS, c->now + wait, 0);
    c->activity = SEEKING;
    c->code = (uint8_t)code;
}

/* Goes to a sector, and then stays there (0), reads (READING) or plays (PLAYING). by_header: finds it as data. */
static void go(PsxCd *c, int32_t lba, int after, int by_header, int reply)
{
    operate(c, SEEKS, spin(c) + seek_time(c->head, lba, c->mode & DOUBLE), reply);
    c->activity = SEEKING;
    c->after = (uint8_t)after;
    c->header_valid = c->fast = c->playing = c->target_new = 0;
    c->next = c->resume = lba;
    c->code = (uint8_t)by_header; /* for seek_done */
    if (XA_RESTARTS && after == READING) memset(c->old, 0, sizeof c->old), memset(c->older, 0, sizeof c->older);
    if (lba > c->disc.end + LEAD_OUT) fail(c, c->operation_at - c->now, 0x10);
    else if (by_header && is_audio(c, lba) && !(c->mode & CDDA)) fail(c, c->operation_at - c->now + AUDIO_MISS, 0x04);
}

static int32_t destination(const PsxCd *c) { return c->target_new ? c->target : c->resume; }

/* Reads a data sector into the next place of the buffer. */
static int store(PsxCd *c, int32_t lba)
{
    c->newest = (c->newest + 1) % PSX_CD_SLOTS;
    uint8_t *raw = c->sector[c->newest];
    if (!fetch(c, lba, 0, raw)) return 0;
    memcpy(c->header, raw + 12, 8);
    c->header_valid = 1;
    return 1;
}

/* The next sector comes in time; with psx_cd_speed data can come sooner, see sector_due. */
static void next_sector(PsxCd *c)
{
    int64_t time = c->mode & DOUBLE ? SECTOR / 2 : SECTOR;
    int hurry = c->speed > 1 && c->activity == READING && !(c->mode & XA); /* what is heard keeps its speed */
    c->sector_at = c->now + time;
    c->early_at = hurry ? c->now + time / c->speed : NEVER;
}

/* A sector may come early only when the program has done with the last one: its interrupt acknowledged, its data read, no command
 * under way, and a moment without any access. Otherwise it would miss sectors, which it answers by reading them all again. */
static int64_t sector_due(const PsxCd *c)
{
    if (c->sector_at == NEVER || c->early_at == NEVER) return c->sector_at;
    if (!c->taken || c->flags & 7 || c->busy || c->ready.count || c->command_at != NEVER || c->answer_at != NEVER) return c->sector_at;
    int64_t t = c->early_at > c->touched + SETTLE ? c->early_at : c->touched + SETTLE;
    if (t < c->now) t = c->now;
    return t < c->sector_at ? t : c->sector_at;
}

static void seek_done(PsxCd *c)
{
    c->activity = c->after;
    c->operation = NONE;
    c->head = c->next;
    if (c->after) c->taken = 1, next_sector(c);
    else if (c->code && !is_audio(c, c->next)) store(c, c->next);
}

/* The lead-in's entry for a point: 10 bytes of the Q channel, and the peak level. */
static int contents(const PsxCd *c, int point, PsxCdReply *r)
{
    const PsxCdDisc *d = &c->disc;
    uint8_t *q = r->data;
    int n = is_bcd(point) ? from_bcd(point) : 0;
    memset(r, 0, sizeof *r);
    q[2] = (uint8_t)point;
    if (n > 0 && n <= d->tracks) to_msf(d->track[n - 1].start + 150, q + 7);
    else if (point == 0xA0) q[7] = 1, q[8] = d->track[0].audio ? 0 : 0x20;
    else if (point == 0xA1) q[7] = bcd(d->tracks);
    else if (point == 0xA2) to_msf(d->end + 150, q + 7);
    else return 0;
    if (n < 1) n = point == 0xA0 ? 1 : d->tracks;
    q[0] = d->track[n - 1].audio ? 0x01 : 0x41;
    r->count = 11;
    return 1;
}

static void operation_done(PsxCd *c)
{
    int operation = c->operation;
    c->operation = NONE, c->operation_at = NEVER;
    switch (operation) {
    case SEEKS: seek_done(c); break;
    case PAUSES:
    case STARTS:
    case INITS: c->activity = 0; break;
    case STOPS: motor_off(c); break;
    case QUERIES:
        c->activity = 0;
        contents(c, c->query[1], &c->complete);
        return;
    case FAILS:
        c->activity = 0;
        later(&c->error, status(c) | SEEK_ERROR, c->code);
        motor_off(c);
        return;
    case SESSION_FAILS: /* the same error comes twice */
        c->activity = 0;
        later(&c->error, status(c) | SEEK_ERROR, 0x40);
        fail(c, SESSION_MISS, 0x40);
        return;
    case QUERY_FAILS:
        c->activity = 0;
        later(&c->error, status(c) | SEEK_ERROR, 0x04);
        motor_off(c);
        fail(c, GETQ_MISS_AGAIN, 0x40);
        return;
    }
    if (c->reply) later(&c->complete, status(c), 0);
    c->reply = 0;
}

/* ---- XA-ADPCM ---- */

static int limit(int32_t v) { return v < -0x8000 ? -0x8000 : v > 0x7FFF ? 0x7FFF : v; }

/* A place in the queue, or null when it is full: a sector too many is not heard. */
static PsxCdSound *new_sound(PsxCd *c, int kind, int stereo, int count)
{
    if (c->sounds == PSX_CD_SOUNDS) return 0;
    PsxCdSound *s = &c->sound[(c->sound_first + c->sounds++) % PSX_CD_SOUNDS];
    s->kind = (uint8_t)kind, s->stereo = (uint8_t)stereo, s->emphasis = 0;
    s->count = (uint16_t)count, s->next = 0;
    return s;
}

/* The header of a block has copies. A damaged one is replaced by the header of the block before. */
static int block_header(PsxCd *c, const uint8_t *p, int unit, int bytes)
{
    int found = -1;
    if (!bytes) {
        p += unit < 4 ? unit : unit + 4;
        if (p[0] == p[4]) found = p[0];
    } else {
        for (int i = 0; i < 4; i++) {
            int same = 0;
            for (int k = 0; k < 4; k++) same += p[unit + 4 * i] == p[unit + 4 * k];
            if (same == 1) continue;
            if (found >= 0 && found != p[unit + 4 * i]) { /* two pairs */
                found = -1;
                break;
            }
            found = p[unit + 4 * i];
        }
    }
    if (found >= 0) c->header_last = (uint8_t)found;
    return c->header_last;
}

static void decode_xa(PsxCd *c, const uint8_t *raw)
{
    static const int8_t f0[4] = {0, 60, 115, 98}, f1[4] = {0, 0, -52, -55};
    int info = raw[19], stereo = info & 1, bytes = info >> 4 & 1, units = bytes ? 4 : 8;
    PsxCdSound *s = new_sound(c, info & 4 ? XA_18900 : XA_37800, stereo, 18 * 28 * units);
    if (!s) return;
    s->emphasis = info >> 6 & 1;
    const uint8_t *p = raw + 24;
    int16_t *out = s->sample;
    for (int group = 0; group < 18; group++, p += 128)
        for (int unit = 0; unit < units; unit++) {
            int side = stereo & unit, header = block_header(c, p, unit, bytes);
            int shift = header & 15, filter = header >> 4 & 3;
            int32_t old = c->old[side], older = c->older[side];
            for (int j = 0; j < 28; j++) {
                int byte = p[16 + (bytes ? unit : unit / 2) + j * 4];
                int32_t t = bytes ? (int8_t)byte * 256 : (int8_t)(unit & 1 ? byte & 0xF0 : byte << 4) * 256;
                t = shift < 13 ? t * 64 >> shift : t < 0 ? -0x1000 : 0;
                t += (old * f0[filter] >> 6) + (older * f1[filter] >> 6);
                t = t < -0x200000 ? -0x200000 : t > 0x1FFFFF ? 0x1FFFFF : t;
                older = old, old = t;
                /* stereo: the left and right blocks go side by side */
                int at = stereo ? group * units * 28 + (unit / 2 * 28 + j) * 2 + side : (group * units + unit) * 28 + j;
                out[at] = (int16_t)(t >> 6);
            }
            c->old[side] = old, c->older[side] = older;
        }
}

/* ---- sectors ---- */

/* Sends an audio sector to the output. At double speed every second sample is left out. Returns its peak level. */
static int hear(PsxCd *c, int32_t lba)
{
    uint8_t raw[PSX_CD_RAW];
    int skip = c->mode & DOUBLE ? 2 : 1, peak = 0, side = c->side;
    c->side ^= 1;
    if (!fetch(c, lba, 1, raw)) memset(raw, 0, sizeof raw);
    PsxCdSound *s = new_sound(c, CD_AUDIO, 1, 1176 / skip);
    for (int i = 0; i < 588; i++) {
        int16_t v[2];
        for (int k = 0; k < 2; k++) v[k] = (int16_t)(raw[i * 4 + k * 2] | raw[i * 4 + k * 2 + 1] << 8);
        int level = v[side] < 0 ? -v[side] : v[side];
        if (level > peak) peak = level;
        if (s && i % skip == 0) s->sample[i / skip * 2] = v[0], s->sample[i / skip * 2 + 1] = v[1];
    }
    return (peak > 0x7FFF ? 0x7FFF : peak) | side << 15;
}

static void deliver(PsxCd *c, int good)
{
    const uint8_t *raw = c->sector[c->newest];
    int mode2 = raw[15] == 2, form2 = mode2 && raw[18] & 0x20, live = mode2 && (raw[18] & 0x44) == 0x44, stat = status(c);
    if (live && c->mode & (XA | FILTER)) {
        if (c->mode & XA && (!(c->mode & FILTER) || (raw[16] == c->file && raw[17] == c->channel))) decode_xa(c, raw);
        return;
    }
    if (!(c->mode & FORM2)) {
        c->window_next.slot = c->newest;
        c->window_next.offset = c->mode & WHOLE ? 12 : mode2 ? 24 : 16;
        c->window_next.size = c->mode & WHOLE ? 0x924 : 0x800;
    } else if (form2) {
        c->window_next = (PsxCdWindow){24, 0x918, c->newest};
    } else {
        stat |= ID_ERROR; /* and the CPU gets the place in the buffer that was set up last */
    }
    later(&c->ready, good ? stat : stat | SEEK_ERROR, good ? 0 : 0x04);
}

static void read_sector(PsxCd *c)
{
    if (c->next > c->disc.end + LEAD_OUT) {
        fail(c, 0, 0x10);
        return;
    }
    int good = 1, audio = is_audio(c, c->next);
    if (audio && !(c->mode & CDDA)) {
        fail(c, AUDIO_MISS, 0x04);
        return;
    }
    if (audio) hear(c, c->next), c->header_valid = 0;
    if (!audio || AUDIO_SECTORS_AS_DATA) {
        good = store(c, c->next);
        if (!good && c->retry) {
            fail(c, RETRIES, 0x04);
            return;
        }
        deliver(c, good);
    }
    c->head = c->next++;
    c->resume = c->head - RESUME_BACK < -150 ? -150 : c->head - RESUME_BACK;
}

static void play_sector(PsxCd *c)
{
    uint8_t q[8];
    int audio = position(c, c->next, q);
    if (c->playing && q[0] != c->playing && c->mode & AUTOPAUSE && !c->fast) {
        stand(c);
        c->resume = c->head; /* still in the old track: another Play stops again at once */
        later(&c->end, status(c), 0);
        return;
    }
    if (q[0] == 0xAA) {
        motor_off(c);
        later(&c->end, status(c), 0);
        return;
    }
    c->playing = q[0];
    c->head = c->next;
    int peak = audio ? hear(c, c->head) : 0;
    int relative = c->fast ? q[7] & 1 : q[7] >> 4 & 1;
    if (c->mode & REPORT && (c->fast || !(q[7] & 15))) {
        const uint8_t *msf = relative ? q + 2 : q + 5;
        c->ready = (PsxCdReply){8, {status(c), q[0], q[1], msf[0], (uint8_t)(msf[1] | relative << 7), msf[2], (uint8_t)peak,
                                    (uint8_t)(peak >> 8)}};
        c->window_next = c->window;
    }
    c->next += c->fast ? c->fast * FAST_STEP : 1;
    if (c->fast > 0 && c->next > c->disc.end) c->next = c->disc.end;
    if (c->fast < 0 && c->next < c->disc.track[0].start) c->next = c->disc.track[0].start, c->fast = 0;
    c->resume = c->next;
}

static void sector_done(PsxCd *c)
{
    next_sector(c);
    if (c->activity == PLAYING) play_sector(c);
    else read_sector(c);
}

/* ---- commands ---- */

/* Parameters: least, most; what the command needs: 1 a disc and a closed shell, 2 a closed shell, 4 a disc that is known */
static const struct { uint8_t valid, least, most, needs; } rules[0x20] = {
    [0x01] = {1, 0, 0, 0}, [0x02] = {1, 3, 3, 1}, [0x03] = {1, 0, 1, 1}, [0x04] = {1, 0, 0, 1}, [0x05] = {1, 0, 0, 1},
    [0x06] = {1, 0, 0, 1}, [0x07] = {1, 0, 0, 1}, [0x08] = {1, 0, 0, 1}, [0x09] = {1, 0, 0, 1}, [0x0A] = {1, 0, 0, 0},
    [0x0B] = {1, 0, 0, 1}, [0x0C] = {1, 0, 0, 1}, [0x0D] = {1, 2, 2, 1}, [0x0E] = {1, 1, 1, 0}, [0x0F] = {1, 0, 0, 0},
    [0x10] = {1, 0, 0, 5}, [0x11] = {1, 0, 0, 5}, [0x12] = {1, 1, 1, 1}, [0x13] = {1, 0, 0, 5}, [0x14] = {1, 1, 1, 5},
    [0x15] = {1, 0, 0, 1}, [0x16] = {1, 0, 0, 1}, [0x19] = {1, 1, 31, 0}, [0x1A] = {1, 0, 0, 6}, [0x1B] = {1, 0, 0, 1},
    [0x1C] = {1, 0, 31, 0}, [0x1D] = {1, 2, 2, 1}, [0x1E] = {1, 0, 0, 0}};

/* The controller as after power on. The registers of the CPU's side stay. */
static void restart(PsxCd *c)
{
    motor_off(c);
    c->command_at = c->answer_at = c->id_at = NEVER;
    c->busy = c->deaf = c->reply = c->target_new = c->mute = c->file = c->channel = 0;
    c->ready.count = c->complete.count = c->error.count = c->end.count = 0;
    c->mode = MODE_AT_RESET;
    c->sounds = 0;
    if (c->disc.tracks && !c->open) c->motor_at = c->now + RESTART, c->motor_next = 1, c->known_at = c->motor_at + DETECT;
}

/* An operation that INT2 ends. */
static void begin(PsxCd *c, int operation, int64_t time, int64_t from) { operate(c, operation, from + time, 1); }

/* Runs a command. Returns 0, or the error byte. The answer begins as the status before the command, one byte. */
static int run_command(PsxCd *c, int command, const uint8_t *p, uint8_t *r, int *count)
{
    int twice = c->mode & DOUBLE, active = c->activity & (READING | PLAYING);
    switch (command) {
    case 0x01: /* Nop */
        c->was_open = c->open;
        break;
    case 0x02: /* Setloc */
        if (!is_bcd(p[0]) || !is_bcd(p[1]) || !is_bcd(p[2]) || p[1] >= 0x60 || p[2] >= 0x75) return BAD_VALUE;
        c->target = (from_bcd(p[0]) * 60 + from_bcd(p[1])) * 75 + from_bcd(p[2]) - 150;
        c->target_new = 1;
        break;
    case 0x03: { /* Play */
        int track = c->parameters ? p[0] : 0;
        if (!is_bcd(track)) return BAD_VALUE;
        track = from_bcd(track);
        if (track > c->disc.tracks) track = c->disc.tracks;
        if (track) go(c, c->disc.track[track - 1].start, PLAYING, 0, 0);
        else if (c->activity != PLAYING || c->target_new || c->operation) go(c, destination(c), PLAYING, 0, 0);
        c->fast = 0;
        break;
    }
    case 0x04: /* Forward */
    case 0x05: /* Backward */
        if (c->activity != PLAYING || c->operation) return NOT_READY;
        c->fast = command == 0x04 ? 1 : -1;
        break;
    case 0x06: /* ReadN */
    case 0x1B: /* ReadS */
        if (c->now < c->known_at) return BAD_COMMAND;
        c->retry = command == 0x06;
        if (!c->target_new && ((c->activity == READING && !c->operation) || (c->operation == SEEKS && c->after == READING)))
            break; /* it does so already */
        go(c, destination(c), READING, 1, 0);
        break;
    case 0x07: /* MotorOn */
        if (c->motor) return BAD_COUNT;
        begin(c, STARTS, 0, spin(c));
        break;
    case 0x08: /* Stop */
        r[0] &= (uint8_t)~(READING | SEEKING | PLAYING);
        c->activity = 0;
        begin(c, STOPS, !c->motor ? STOP_IDLE : twice ? STOP_DOUBLE : STOP, c->now);
        break;
    case 0x09: /* Pause */
        if (c->activity == SEEKING && PAUSE_FAILS_IN_SEEK) return NOT_READY;
        if (c->activity == SEEKING) c->activity = 0;
        begin(c, PAUSES, !active ? PAUSE_IDLE : twice ? PAUSE_DOUBLE : PAUSE, c->now);
        break;
    case 0x0A: /* Init */
        c->deaf = 1;
        c->mode = 0x20;
        if (c->operation == INITS) { /* already at it: one second answer for both */
            c->reply = 1;
            break;
        }
        stand(c);
        c->sounds = c->target_new = c->header_valid = 0;
        if (c->disc.tracks) c->head = c->resume = c->disc.track[0].start;
        if (c->open || !c->disc.tracks) begin(c, INITS, STOP_IDLE, c->now);
        else begin(c, INITS, INIT, spin(c));
        break;
    case 0x0B: c->mute = 1; break;
    case 0x0C: c->mute = 0; break;
    case 0x0D: c->file = p[0], c->channel = p[1]; break; /* Setfilter */
    case 0x0E: c->mode = p[0]; break;                    /* Setmode */
    case 0x0F:                                           /* Getparam */
        r[1] = c->mode, r[2] = 0, r[3] = c->file, r[4] = c->channel;
        *count = 5;
        break;
    case 0x10: /* GetlocL */
        if (!c->header_valid || c->activity & (SEEKING | PLAYING)) return NOT_READY;
        memcpy(r, c->header, 8);
        *count = 8;
        break;
    case 0x11: /* GetlocP */
        position(c, c->head, r);
        *count = 8;
        break;
    case 0x12: /* SetSession */
        if (!p[0]) return BAD_VALUE;
        if (active) return NOT_READY;
        if (p[0] == 1) {
            go(c, c->disc.track[0].start, 0, 0, 1);
        } else {
            operate(c, SESSION_FAILS, spin(c) + SESSION_MISS, 0);
            c->activity = SEEKING;
        }
        break;
    case 0x13: /* GetTN */
        r[1] = 1, r[2] = bcd(c->disc.tracks);
        *count = 3;
        break;
    case 0x14: { /* GetTD */
        uint8_t msf[3];
        int track = is_bcd(p[0]) ? from_bcd(p[0]) : 100;
        if (track > c->disc.tracks) return BAD_VALUE;
        to_msf((track ? c->disc.track[track - 1].start : c->disc.end) + 150, msf);
        r[1] = msf[0], r[2] = msf[1];
        *count = 3;
        break;
    }
    case 0x15: go(c, destination(c), 0, 1, 1); break; /* SeekL */
    case 0x16: go(c, destination(c), 0, 0, 1); break; /* SeekP */
    case 0x19: /* Test: only the version, the others are for service */
        if (p[0] != 0x20) return BAD_VALUE;
        if (c->parameters != 1) return BAD_COUNT;
        memcpy(r, version, 4);
        *count = 4;
        break;
    case 0x1A: c->id_at = c->now + ANSWER + GETID; break; /* GetID */
    case 0x1C: restart(c); break;                         /* Reset */
    case 0x1D: {                                          /* GetQ */
        PsxCdReply r2;
        int found = (p[0] & 15) == 1 && contents(c, p[1], &r2);
        operate(c, found ? QUERIES : QUERY_FAILS, spin(c) + (found ? GETQ : GETQ_MISS), 0);
        c->activity = SEEKING;
        c->header_valid = 0;
        c->query[0] = p[0], c->query[1] = p[1];
        break;
    }
    case 0x1E: /* ReadTOC */
        stand(c);
        c->header_valid = 0;
        if (c->open || !c->disc.tracks) begin(c, STARTS, STOP_IDLE, c->now);
        else begin(c, STARTS, TOC, spin(c));
        break;
    }
    return 0;
}

static int refuse(const PsxCd *c, int command)
{
    if (command >= 0x20 || !rules[command].valid) return BAD_COMMAND;
    int needs = rules[command].needs;
    if (c->parameters < rules[command].least || c->parameters > rules[command].most) return BAD_COUNT;
    if (needs & 3 && c->open) return NOT_READY;
    if (needs & 1 && !c->disc.tracks) return NOT_READY;
    return needs & 4 && c->disc.tracks && c->now < c->known_at ? NOT_READY : 0;
}

static void take_command(PsxCd *c)
{
    int command = c->command, count = 1, code = refuse(c, command);
    uint8_t r[16] = {status(c)};
    c->command_at = NEVER;
    c->busy = 0;
    c->error.count = 0; /* one that waits is lost, and so is an owed INT2; the drive goes on */
    c->reply = 0;
    if (!code) code = run_command(c, command, c->parameter, r, &count);
    if (code) {
        r[0] = status(c) | ERROR, r[1] = (uint8_t)code;
        count = 2;
    }
    if (code != BAD_COMMAND || (command < 0x20 && rules[command].valid)) c->parameters = 0;
    set_result(c, r, count);
    c->answer = code ? FAILED : ACKNOWLEDGE;
    c->answer_at = c->now + (!code && (command == 0x0A || command == 0x1E) ? ANSWER_INIT : ANSWER);
}

static void identify(PsxCd *c)
{
    int audio = 1;
    for (int n = 0; n < c->disc.tracks; n++) audio &= c->disc.track[n].audio;
    c->id_at = NEVER;
    if (!c->disc.tracks) c->error = (PsxCdReply){8, {(uint8_t)(status(c) | ID_ERROR), 0x40}};
    else if (audio) c->error = (PsxCdReply){8, {(uint8_t)(status(c) | ID_ERROR), 0x90}};
    else c->complete = (PsxCdReply){8, {status(c), 0, 0x20, 0, 'S', 'C', 'E', (uint8_t)c->disc.region}};
}

/* ---- time ---- */

/* The controller's turn: one interrupt at a time, a command before a sector, the rest after it. */
static void serve(PsxCd *c)
{
    if (c->answer_at != NEVER) {
        if (c->answer_at > c->now) return;
        c->answer_at = NEVER;
        if (c->deaf) c->command_at = NEVER, c->busy = c->deaf = 0;
        raise_flag(c, c->answer);
        return;
    }
    if (c->flags & 7 || c->free_at > c->now) return;
    if (c->command_at <= c->now) {
        take_command(c);
    } else if (c->ready.count) {
        c->window = c->window_next;
        c->taken = 0;
        post(c, &c->ready, READY);
    } else {
        (void)(post(c, &c->complete, COMPLETE) || post(c, &c->error, FAILED) || post(c, &c->end, END));
    }
}

static int64_t next_time(const PsxCd *c)
{
    int64_t t = c->answer_at;
    if (c->motor_at < t) t = c->motor_at;
    if (c->operation_at < t) t = c->operation_at;
    int64_t due = sector_due(c);
    if (due < t) t = due;
    if (c->id_at < t) t = c->id_at;
    if (c->answer_at == NEVER && !(c->flags & 7)) {
        int64_t turn = c->ready.count || c->complete.count || c->error.count || c->end.count ? c->now : c->command_at;
        if (turn < c->free_at) turn = c->free_at;
        if (turn < t) t = turn;
    }
    return t;
}

void psx_cd_run(PsxCd *c, int64_t cycles)
{
    if (cycles <= 0) return;
    int64_t until = c->now + cycles;
    for (int64_t t; (t = next_time(c)) <= until;) {
        c->now = t;
        if (c->motor_at <= t) c->motor = c->motor_next, c->motor_at = NEVER;
        if (c->operation_at <= t) operation_done(c);
        if (sector_due(c) <= t) sector_done(c);
        if (c->id_at <= t) identify(c);
        serve(c);
    }
    c->now = until;
}

int64_t psx_cd_next(const PsxCd *c)
{
    int64_t t = next_time(c);
    return t == NEVER ? NEVER : t > c->now ? t - c->now : 1;
}

/* ---- the player's side ---- */

void psx_cd_insert(PsxCd *c, const PsxCdDisc *disc)
{
    if (disc) c->disc = *disc;
    else memset(&c->disc, 0, sizeof c->disc);
}

void psx_cd_reset(PsxCd *c)
{
    static const uint8_t normal[4] = {0x80, 0, 0x80, 0};
    PsxCdDisc disc = c->disc;
    void (*irq)(void *, int) = c->irq;
    void *user = c->user;
    uint8_t open = c->open, speed = c->speed;
    memset(c, 0, sizeof *c);
    c->disc = disc, c->irq = irq, c->user = user, c->open = c->was_open = open, c->speed = speed;
    memcpy(c->volume, normal, 4), memcpy(c->volume_next, normal, 4);
    restart(c);
    c->motor = c->motor_at != NEVER;
    c->motor_at = NEVER, c->known_at = 0;
}

void psx_cd_speed(PsxCd *c, int factor) { c->speed = (uint8_t)(factor < 1 ? 1 : factor > 16 ? 16 : factor); }

void psx_cd_shell(PsxCd *c, int open)
{
    open = open != 0;
    if (open == c->open) return;
    c->open = (uint8_t)open;
    if (open) {
        c->was_open = 1;
        int running = c->motor && c->disc.tracks && c->now >= c->known_at;
        motor_off(c);
        c->ready.count = c->complete.count = c->reply = c->target_new = 0;
        c->id_at = NEVER;
        if (!running) return;
        c->motor = 1, c->motor_next = 0, c->motor_at = c->now + COAST;
        later(&c->error, status(c) | SEEK_ERROR, 0x08);
        serve(c);
    } else {
        motor_off(c);
        if (c->disc.tracks) c->motor_at = c->now + SPIN_UP, c->motor_next = 1, c->known_at = c->motor_at + DETECT;
    }
}

/* ---- registers ---- */

uint8_t psx_cd_peek(const PsxCd *c, uint32_t address)
{
    switch (address & 3) {
    case 0: {
        int xa = c->sounds && c->sound[c->sound_first].kind != CD_AUDIO;
        return (uint8_t)(c->bank | xa << 2 | !c->parameters << 3 | (c->parameters != 16) << 4 |
                         (c->results != c->result_next) << 5 | (c->left != 0) << 6 | c->busy << 7);
    }
    case 1: return c->result[c->result_next & 15];
    case 2: {
        const PsxCdWindow *w = &c->moving;
        if (!w->size) return 0;
        int at = c->left ? w->size - c->left : w->size - (w->size == 0x800 ? 8 : 4); /* a byte repeated for ever */
        return c->sector[w->slot][w->offset + at];
    }
    default: return (uint8_t)(0xE0 | (c->bank & 1 ? c->flags : c->mask));
    }
}

uint8_t psx_cd_read(PsxCd *c, uint32_t address)
{
    uint8_t v = psx_cd_peek(c, address);
    c->touched = c->now;
    if ((address & 3) == 1) c->result_next = (c->result_next + 1) & 31;
    if ((address & 3) == 2 && c->left && (!--c->left || c->moving.size - c->left >= 0x800)) c->taken = 1;
    return v;
}

static void request_data(PsxCd *c, uint8_t v)
{
    if (!(v & 0x80)) c->left = 0;
    else if (!c->left) c->moving = c->window, c->left = c->window.size;
    if (v & 0x20) c->flags |= 0x10, line(c); /* the sound map asks for data; nothing plays what the CPU sends */
}

static void clear_flags(PsxCd *c, uint8_t v)
{
    int waiting = c->flags & 7;
    c->flags &= (uint8_t)~(v & 0x1F);
    if (v & 0x40) c->parameters = 0;
    if (waiting && v & 7 && DROP_RESULT_ON_ACK) c->results = c->result_next = 0; /* the bytes themselves stay */
    if (waiting && !(c->flags & 7)) c->free_at = c->now + AFTER_ACK;
    if (v & 0x80) {
        c->flags = c->mask = c->parameters = c->results = c->result_next = 0;
        c->left = 0;
        restart(c);
    }
    line(c);
}

void psx_cd_write(PsxCd *c, uint32_t address, uint8_t v)
{
    c->touched = c->now;
    int reg = address & 3;
    if (!reg) {
        c->bank = v & 3;
        return;
    }
    switch (c->bank << 4 | reg) {
    case 0x01:
        if (!c->busy) c->command_at = c->now + (c->motor ? PICKUP : PICKUP_STOPPED);
        c->command = v; /* one written too early replaces the one before */
        c->busy = 1;
        break;
    case 0x02:
        c->parameter[c->parameters & 15] = v;
        c->parameters = (c->parameters + 1) & 31;
        break;
    case 0x03: request_data(c, v); break;
    case 0x12: c->mask = v & 0x1F, line(c); break;
    case 0x13: clear_flags(c, v); break;
    case 0x22: c->volume_next[0] = v; break;
    case 0x23: c->volume_next[1] = v; break;
    case 0x31: c->volume_next[2] = v; break;
    case 0x32: c->volume_next[3] = v; break;
    case 0x33:
        c->xa_mute = v & 1;
        if (v & 0x20) memcpy(c->volume, c->volume_next, 4);
        break;
    default: break; /* 11h and 21h belong to the sound map */
    }
}

uint32_t psx_cd_dma_read(PsxCd *c)
{
    uint32_t word = 0;
    for (int i = 0; i < 32; i += 8) word |= (uint32_t)psx_cd_read(c, 2) << i;
    return word;
}

uint32_t psx_cd_data_ready(const PsxCd *c) { return (c->left + 3u) / 4; }

/* ---- the output: both kinds of sound are brought to 132,300 Hz, take the volumes there, and go down to 44,100 Hz ---- */

/* The three filters are the tables of psx-spx (development version), "XA-ADPCM Resampling" and "CD-DA Filter": measured
 * on the hardware, oldest sample first. */
static const int16_t xa_filter[7][16] = { /* two zeros first, to have 16 like the other one */
    {0, 0, 1, -2, 4, -7, 10, -13, 252, -13, 10, -7, 4, -2, 1, 0},
    {0, 0, 1, -2, 5, -11, 19, -37, 242, 24, -4, -1, 2, -1, 1, 0},
    {0, 0, 1, -2, 5, -11, 23, -48, 214, 71, -20, 7, -2, 0, 0, 0},
    {0, 0, 0, -1, 4, -9, 21, -46, 173, 123, -36, 15, -6, 2, 0, 0},
    {0, 0, 0, 0, 2, -6, 15, -36, 123, 173, -46, 21, -9, 4, -1, 0},
    {0, 0, 0, 0, 0, -2, 7, -20, 71, 214, -48, 23, -11, 5, -2, 1},
    {0, 0, 0, 1, -1, 2, -1, -4, 24, 242, -37, 19, -11, 5, -2, 1}};
static const int16_t cd_filter[3][16] = {
    {3, -2, 4, -5, 6, -6, 7, 232, 7, -6, 6, -5, 4, -2, 3, 0},
    {0, 3, -4, 8, -12, 22, -44, 194, 101, -40, 24, -15, 10, -6, 5, -4},
    {-4, 5, -6, 10, -15, 24, -40, 101, 194, -44, 22, -12, 8, -4, 3, 0}};
static const int8_t last_filter[24] = {1, -1, -1, 0, 1, 1, 0, -2, -2, 1, 4, 3, -3, -6, -3, 5, 10, 4, -11, -18, -4, 32, 70, 87};

/* Takes the next sample of the queue into the ring, silence when there is none. */
static void next_input(PsxCd *c)
{
    int16_t v[2] = {0, 0};
    const PsxCdSound *done = &c->sound[c->sound_first];
    if (c->sounds && done->next >= done->count) c->sound_first = (c->sound_first + 1) % PSX_CD_SOUNDS, c->sounds--;
    if (c->sounds) {
        PsxCdSound *s = &c->sound[c->sound_first];
        c->kind = s->kind, c->emphasis = s->emphasis;
        v[0] = s->sample[s->next++];
        v[1] = s->stereo ? s->sample[s->next++] : v[0];
    }
    for (int k = 0; k < 2; k++) c->input[k][c->input_at] = v[k];
    c->input_at = (c->input_at + 1) & 15;
}

static int matrix(int a, int volume_a, int b, int volume_b)
{
    int32_t sum = (a * volume_a >> 2) + (b * volume_b >> 2);
    sum = ((sum + 0x200000) & 0x3FFFFF) - 0x200000; /* 22 bits: more than double volume wraps around */
    return limit(sum >> 5);
}

static void one_step(PsxCd *c)
{
    int cd = c->kind == CD_AUDIO, length = cd ? 3 : 7;
    if (c->phase >= length) {
        c->phase = (uint8_t)(c->phase - length);
        next_input(c);
        cd = c->kind == CD_AUDIO;
    }
    const int16_t *f = cd ? cd_filter[c->phase % 3] : xa_filter[c->phase];
    static const uint8_t none[4];
    const uint8_t *volume = c->mute || (c->xa_mute && !cd) ? none : c->volume;
    int v[2];
    for (int k = 0; k < 2; k++) {
        int32_t sum = 0;
        for (int i = 0; i < 16; i++) sum += c->input[k][(c->input_at + i) & 15] * f[i] >> 3;
        v[k] = limit(sum >> 5);
        if (cd && !CDDA_FILTER) v[k] = c->input[k][(c->input_at + 15) & 15];
        if (cd || !c->emphasis) continue;
        sum = (v[k] * 90 >> 3) + (c->emphasis_in[k] * -54 >> 3) + (c->emphasis_out[k] * 220 >> 3);
        c->emphasis_in[k] = (int16_t)v[k];
        c->emphasis_out[k] = (int16_t)(v[k] = limit(sum >> 5));
    }
    c->step[0][c->step_at] = (int16_t)matrix(v[0], volume[0], v[1], volume[3]);
    c->step[1][c->step_at] = (int16_t)matrix(v[1], volume[2], v[0], volume[1]);
    c->step_at = (c->step_at + 1) & 63;
    c->phase += c->kind == XA_37800 ? 2 : 1;
}

void psx_cd_audio(PsxCd *c, int16_t out[2])
{
    for (int i = 0; i < 3; i++) one_step(c);
    for (int k = 0; k < 2; k++) {
        int32_t sum = 8;
        for (int i = 0; i < 47; i++) sum += c->step[k][(c->step_at - 1 - i) & 63] * last_filter[i < 24 ? i : 46 - i] >> 4;
        out[k] = c->kind == CD_AUDIO && !CDDA_FILTER ? c->step[k][(c->step_at - 1) & 63] : (int16_t)limit(sum >> 4);
    }
}
