/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "disc.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int64_t file_frames(FILE *f)
{
    if (fseeko(f, 0, SEEK_END) != 0) return -1;
    return ftello(f) / DISC_SECTOR;
}

static int parse_msf(const char *s, int32_t *frames)
{
    unsigned m, sec, fr;
    if (sscanf(s, "%u:%u:%u", &m, &sec, &fr) != 3 || sec >= 60 || fr >= 75) return 0;
    *frames = (int32_t)((m * 60 + sec) * 75 + fr);
    return 1;
}

/* Fills the track table from a cue sheet. Returns 0 and prints the reason on failure. */
static int load_cue(Disc *cd, const char *cue_path)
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
                DiscTrack *l = &cd->t[n - 1];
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
            if (!cur || n >= 99 || sscanf(p + 5, "%u %31s", &num, mode) != 2 || num < 1 || num > 99) {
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
                DiscTrack *t = &cd->t[n - 1];
                idx1[n - 1] = fr;
                t->lba = file_base + fr + pregap_total;
                t->offset = (int64_t)fr * DISC_SECTOR;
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

Disc *disc_open(const char *path)
{
    Disc *cd = (Disc *)calloc(1, sizeof *cd);
    const size_t len = strlen(path);
    int ok;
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
    if (!ok) { disc_close(cd); return NULL; }
    cd->end = cd->t[cd->count - 1].lba + cd->t[cd->count - 1].sectors;
    return cd;
}

void disc_close(Disc *cd)
{
    if (!cd) return;
    for (int i = 0; i < cd->count; i++)
        if (cd->t[i].owns_file && cd->t[i].f) fclose(cd->t[i].f);
    free(cd);
}

/* The track whose span (pregaps included) holds lba; the first track if none does. */
int disc_track(const Disc *cd, int32_t lba)
{
    for (int i = 0; i < cd->count; i++) {
        const DiscTrack *t = &cd->t[i];
        if (lba >= t->lba - t->gap_file - t->gap_none && lba < t->lba + t->sectors) return i;
    }
    return 0;
}

int disc_read(Disc *cd, int32_t lba, uint8_t *raw)
{
    static int trace = -1;
    static int32_t next;
    if (trace < 0) trace = getenv("NFSC_TRACE_CD") != NULL;
    if (trace && lba != next) fprintf(stderr, "cd: read from lba %d\n", lba);   /* the start of each run of sectors */
    next = lba + 1;
    if (lba < 0 || lba >= cd->end) { memset(raw, 0, DISC_SECTOR); return 0; }
    const DiscTrack *t = &cd->t[disc_track(cd, lba)];
    const int64_t frame = t->offset / DISC_SECTOR + (lba - t->lba);   /* sector index in the track's file */
    if (lba < t->lba - t->gap_file || lba >= t->lba + t->sectors
        || fseeko(t->f, frame * DISC_SECTOR, SEEK_SET) != 0 || fread(raw, 1, DISC_SECTOR, t->f) != DISC_SECTOR)
        memset(raw, 0, DISC_SECTOR);   /* pregap not in the file: empty sector */
    return 1;
}
