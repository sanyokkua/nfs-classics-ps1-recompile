/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The CD drive's disc: a .cue sheet with raw 2352-byte BINARY tracks (MODE1/2352, MODE2/2352, AUDIO), or a bare
 * .bin taken as one MODE2/2352 track. Implements the part of Beetle's CDIF interface (mednafen/cdrom/cdromif.h)
 * that cdc.c uses. Sectors are read synchronously from the files; subchannel Q is synthesised the way Beetle's
 * CDAccess_Image does (position data, pause bit in pre/postgaps). */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "mednafen/cdrom/cdromif.h"

#define SECTOR 2352

typedef struct {
    FILE *f;            /* shared by the tracks of one FILE line; owned by the first of them */
    int owns_file;
    int audio;
    int32_t lba;        /* disc LBA of INDEX 01 */
    int32_t sectors;    /* from INDEX 01 to the end of the track's data in the file */
    int32_t gap_file;   /* pregap sectors stored in the file (INDEX 00 .. INDEX 01) */
    int32_t gap_none;   /* PREGAP sectors not stored in the file */
    int64_t offset;     /* byte offset of INDEX 01 in the file */
} CdTrack;

struct CDIF {
    int first, count;   /* track numbers first .. first+count-1 */
    CdTrack t[100];
    TOC toc;
};

static int64_t file_frames(FILE *f)
{
    if (fseeko(f, 0, SEEK_END) != 0) return -1;
    return ftello(f) / SECTOR;
}

static int parse_msf(const char *s, int32_t *frames)
{
    unsigned m, sec, fr;
    if (sscanf(s, "%u:%u:%u", &m, &sec, &fr) != 3 || sec >= 60 || fr >= 75) return 0;
    *frames = (int32_t)((m * 60 + sec) * 75 + fr);
    return 1;
}

/* Fills the track table from a cue sheet. Returns 0 and prints the reason on failure. */
static int load_cue(CDIF *cd, const char *cue_path)
{
    char line[1024], dir[1024], path[2048];
    FILE *cue = fopen(cue_path, "r");
    FILE *cur = NULL;
    int64_t cur_frames = 0;
    int32_t file_base = 0, pregap_total = 0;
    int cur_first = -1;            /* first track index in the current FILE */
    int32_t idx0[100], idx1[100];
    const char *slash;
    int n = 0;

    if (!cue) { fprintf(stderr, "[psx_hw] cannot open %s\n", cue_path); return 0; }
    slash = strrchr(cue_path, '/');
    snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - cue_path + 1) : 0, cue_path);

    while (fgets(line, sizeof line, cue)) {
        char *p = line, *q;
        while (isspace((unsigned char)*p)) p++;
        if (!strncasecmp(p, "FILE", 4) && isspace((unsigned char)p[4])) {
            /* close out the previous file: its tracks end where the file ends */
            if (cur && n > 0) {
                CdTrack *l = &cd->t[n - 1];
                l->sectors = (int32_t)(cur_frames - idx1[n - 1]);
                file_base += (int32_t)cur_frames;
            }
            p = strchr(p, '"');
            q = p ? strchr(p + 1, '"') : NULL;
            if (!q) { fprintf(stderr, "[psx_hw] bad FILE line in %s\n", cue_path); goto fail; }
            *q = 0;
            snprintf(path, sizeof path, "%s%s", p[1] == '/' ? "" : dir, p + 1);
            cur = fopen(path, "rb");
            if (!cur) { fprintf(stderr, "[psx_hw] cannot open %s\n", path); goto fail; }
            cur_frames = file_frames(cur);
            cur_first = n;
        } else if (!strncasecmp(p, "TRACK", 5)) {
            char mode[32];
            unsigned num;
            if (!cur || n >= 99 || sscanf(p + 5, "%u %31s", &num, mode) != 2) {
                fprintf(stderr, "[psx_hw] bad TRACK line in %s\n", cue_path); goto fail;
            }
            if (n == 0) cd->first = (int)num;
            else if ((int)num != cd->first + n) { fprintf(stderr, "[psx_hw] tracks out of order\n"); goto fail; }
            if (strcasecmp(mode, "AUDIO") && strcasecmp(mode, "MODE2/2352") && strcasecmp(mode, "MODE1/2352")) {
                fprintf(stderr, "[psx_hw] unsupported track mode %s (raw 2352-byte sectors only)\n", mode);
                goto fail;
            }
            memset(&cd->t[n], 0, sizeof cd->t[n]);
            cd->t[n].f = cur;
            cd->t[n].owns_file = (n == cur_first);
            cd->t[n].audio = !strcasecmp(mode, "AUDIO");
            idx0[n] = idx1[n] = -1;
            n++;
        } else if (!strncasecmp(p, "PREGAP", 6) && n > 0) {
            int32_t fr;
            if (!parse_msf(p + 6 + strspn(p + 6, " \t"), &fr)) goto bad_time;
            cd->t[n - 1].gap_none = fr;
            pregap_total += fr;
        } else if (!strncasecmp(p, "INDEX", 5) && n > 0) {
            unsigned idx;
            char msf[32];
            int32_t fr;
            if (sscanf(p + 5, "%u %31s", &idx, msf) != 2 || !parse_msf(msf, &fr)) goto bad_time;
            if (idx == 0) idx0[n - 1] = fr;
            if (idx == 1) {
                CdTrack *t = &cd->t[n - 1];
                idx1[n - 1] = fr;
                t->lba = file_base + fr + pregap_total;
                t->offset = (int64_t)fr * SECTOR;
                t->gap_file = idx0[n - 1] >= 0 ? fr - idx0[n - 1] : 0;
                /* the previous track in the same file ends where this one's stored pregap begins */
                if (n - 1 > cur_first) cd->t[n - 2].sectors = (idx0[n - 1] >= 0 ? idx0[n - 1] : fr) - idx1[n - 2];
            }
        }
    }
    if (n == 0 || !cur) { fprintf(stderr, "[psx_hw] no tracks in %s\n", cue_path); goto fail; }
    cd->t[n - 1].sectors = (int32_t)(cur_frames - idx1[n - 1]);
    for (int i = 0; i < n; i++)
        if (idx1[i] < 0 || cd->t[i].sectors <= 0) { fprintf(stderr, "[psx_hw] track %d has no data\n", cd->first + i); goto fail; }
    cd->count = n;
    fclose(cue);
    return 1;
bad_time:
    fprintf(stderr, "[psx_hw] bad time in %s\n", cue_path);
fail:
    cd->count = n;
    fclose(cue);
    return 0;
}

static void build_toc(CDIF *cd)
{
    const CdTrack *last = &cd->t[cd->count - 1];
    TOC_Clear(&cd->toc);
    cd->toc.first_track = (uint8_t)cd->first;
    cd->toc.last_track = (uint8_t)(cd->first + cd->count - 1);
    cd->toc.disc_type = DISC_TYPE_CD_XA;
    for (int i = 0; i < cd->count; i++) {
        TOC_Track *tt = &cd->toc.tracks[cd->first + i];
        tt->adr = ADR_CURPOS;
        tt->control = cd->t[i].audio ? 0 : SUBQ_CTRLF_DATA;
        tt->lba = (uint32_t)cd->t[i].lba;
    }
    cd->toc.tracks[100].adr = ADR_CURPOS;
    cd->toc.tracks[100].control = last->audio ? 0 : SUBQ_CTRLF_DATA;
    cd->toc.tracks[100].lba = (uint32_t)(last->lba + last->sectors);
}

CDIF *CDIF_Open(bool *success, const char *path, const bool is_device, bool image_memcache)
{
    CDIF *cd = (CDIF *)calloc(1, sizeof *cd);
    size_t len = strlen(path);
    int ok;
    (void)is_device; (void)image_memcache;
    *success = false;
    if (!cd) return NULL;
    if (len > 4 && !strcasecmp(path + len - 4, ".cue")) {
        ok = load_cue(cd, path);
    } else {
        FILE *f = fopen(path, "rb");
        ok = f != NULL;
        if (ok) {
            cd->first = 1;
            cd->count = 1;
            cd->t[0].f = f;
            cd->t[0].owns_file = 1;
            cd->t[0].sectors = (int32_t)file_frames(f);
            ok = cd->t[0].sectors > 0;
        } else {
            fprintf(stderr, "[psx_hw] cannot open %s\n", path);
        }
    }
    if (!ok) { CDIF_Close(cd); return NULL; }
    build_toc(cd);
    *success = true;
    return cd;
}

void CDIF_Close(CDIF *cd)
{
    if (!cd) return;
    for (int i = 0; i < cd->count; i++)
        if (cd->t[i].owns_file && cd->t[i].f) fclose(cd->t[i].f);
    free(cd);
}

void CDIF_ReadTOC(CDIF *cd, TOC *out) { *out = cd->toc; }

/* The track whose span (pregaps included) holds lba; the first track if none does. */
static int find_track(const CDIF *cd, int32_t lba)
{
    for (int i = 0; i < cd->count; i++) {
        const CdTrack *t = &cd->t[i];
        if (lba >= t->lba - t->gap_file - t->gap_none && lba < t->lba + t->sectors) return i;
    }
    return 0;
}

static uint8_t bcd(unsigned v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

/* Q: track, index, relative and absolute MSF, CRC; P-W interleaved: Q in bit 6, pause in bit 7. */
static void make_subpw(const CDIF *cd, int32_t lba, uint8_t *pw)
{
    int i = find_track(cd, lba);
    const CdTrack *t = &cd->t[i];
    uint8_t q[12];
    int32_t rel = abs(lba - t->lba), abs_ = lba + 150;
    uint8_t control = t->audio ? 0 : SUBQ_CTRLF_DATA;
    uint8_t pause = (lba < t->lba || lba >= t->lba + t->sectors) ? 0x80 : 0x00;

    /* the 150 sectors before a data track that follows an audio track keep the audio track's control */
    if (lba - t->lba < -150 && !t->audio && i > 0 && cd->t[i - 1].audio) control = 0;

    memset(q, 0, sizeof q);
    q[0] = (uint8_t)(ADR_CURPOS | (control << 4));
    q[1] = bcd((unsigned)(cd->first + i));
    q[2] = lba < t->lba ? 0x00 : 0x01;
    q[3] = bcd((unsigned)(rel / 75 / 60));
    q[4] = bcd((unsigned)(rel / 75 % 60));
    q[5] = bcd((unsigned)(rel % 75));
    q[7] = bcd((unsigned)(abs_ / 75 / 60));
    q[8] = bcd((unsigned)(abs_ / 75 % 60));
    q[9] = bcd((unsigned)(abs_ % 75));
    subq_generate_checksum(q);
    for (int b = 0; b < 96; b++) pw[b] = (uint8_t)((((q[b >> 3] >> (7 - (b & 7))) & 1) ? 0x40 : 0x00) | pause);
}

bool CDIF_ReadRawSector(CDIF *cd, uint8_t *buf, uint32_t lba, int64_t timeout_us)
{
    const CdTrack *t;
    int64_t frame;
    static int trace = -1;
    static uint32_t next;
    (void)timeout_us;
    if (trace < 0) trace = getenv("NFSC_TRACE_CD") != NULL;
    if (trace && lba != next) fprintf(stderr, "cd: read from lba %u\n", lba);   /* the start of each run of sectors */
    next = lba + 1;
    if (lba >= cd->toc.tracks[100].lba) { memset(buf, 0, SECTOR + 96); return false; }
    t = &cd->t[find_track(cd, (int32_t)lba)];
    make_subpw(cd, (int32_t)lba, buf + SECTOR);
    frame = (t->offset / SECTOR) + ((int32_t)lba - t->lba);   /* sector index in the track's file */
    if ((int32_t)lba < t->lba - t->gap_file || (int32_t)lba >= t->lba + t->sectors
        || fseeko(t->f, frame * SECTOR, SEEK_SET) != 0 || fread(buf, 1, SECTOR, t->f) != SECTOR)
        memset(buf, 0, SECTOR);   /* pregap not in the file: empty sector */
    return true;
}

bool CDIF_ReadRawSectorPWOnly(CDIF *cd, uint8_t *buf, uint32_t lba, bool hint_fullread)
{
    (void)hint_fullread;
    if (lba >= cd->toc.tracks[100].lba) { memset(buf, 0, 96); return false; }
    make_subpw(cd, (int32_t)lba, buf);
    return true;
}
