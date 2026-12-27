/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The player's disc: a .cue sheet with raw 2352-byte BINARY tracks (MODE1/2352, MODE2/2352, AUDIO), or a bare .bin taken as
 * one MODE2/2352 track. Sectors are read from the files when they are asked for. */
#pragma once
#include <stdint.h>
#include <stdio.h>

enum { DISC_SECTOR = 2352 };

typedef struct DiscTrack {
    FILE *f;            /* shared by the tracks of one FILE line; owned by the first of them */
    int owns_file;
    int audio;
    int32_t lba;        /* disc LBA of INDEX 01 */
    int32_t sectors;    /* from INDEX 01 to the end of the track's data in the file */
    int32_t gap_file;   /* pregap sectors stored in the file (INDEX 00 .. INDEX 01) */
    int32_t gap_none;   /* PREGAP sectors not stored in the file */
    int64_t offset;     /* byte offset of INDEX 01 in the file */
} DiscTrack;

typedef struct Disc {
    int first, count;   /* track numbers first .. first+count-1 */
    int32_t end;        /* the lead-out begins */
    DiscTrack t[100];
} Disc;

Disc *disc_open(const char *path);   /* NULL on failure; prints the reason */
void disc_close(Disc *cd);           /* NULL: nothing */
int disc_track(const Disc *cd, int32_t lba);   /* index of the track that has this sector, pregaps included; else 0 */
int disc_read(Disc *cd, int32_t lba, uint8_t *raw);   /* one raw sector; 0 past the end */
