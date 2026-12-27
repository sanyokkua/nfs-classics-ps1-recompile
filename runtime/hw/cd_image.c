/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The CD drive's disc (disc.h) for Beetle's drive. Implements the part of Beetle's CDIF interface (mednafen/cdrom/cdromif.h)
 * that cdc.c uses. Sectors are read synchronously from the files; subchannel Q is synthesised the way Beetle's
 * CDAccess_Image does (position data, pause bit in pre/postgaps). */
#include <stdlib.h>
#include <string.h>

#include "disc.h"
#include "mednafen/cdrom/cdromif.h"

struct CDIF {
    Disc *disc;
    TOC toc;
};

static void build_toc(CDIF *cd)
{
    const Disc *disc = cd->disc;
    const DiscTrack *last = &disc->t[disc->count - 1];
    TOC_Clear(&cd->toc);
    cd->toc.first_track = (uint8_t)disc->first;
    cd->toc.last_track = (uint8_t)(disc->first + disc->count - 1);
    cd->toc.disc_type = DISC_TYPE_CD_XA;
    for (int i = 0; i < disc->count; i++) {
        TOC_Track *tt = &cd->toc.tracks[disc->first + i];
        tt->adr = ADR_CURPOS;
        tt->control = disc->t[i].audio ? 0 : SUBQ_CTRLF_DATA;
        tt->lba = (uint32_t)disc->t[i].lba;
    }
    cd->toc.tracks[100].adr = ADR_CURPOS;
    cd->toc.tracks[100].control = last->audio ? 0 : SUBQ_CTRLF_DATA;
    cd->toc.tracks[100].lba = (uint32_t)(last->lba + last->sectors);
}

CDIF *CDIF_Open(bool *success, const char *path, const bool is_device, bool image_memcache)
{
    (void)is_device; (void)image_memcache;
    *success = false;
    Disc *disc = disc_open(path);
    CDIF *cd = disc ? (CDIF *)calloc(1, sizeof *cd) : NULL;
    if (!cd) { disc_close(disc); return NULL; }
    cd->disc = disc;
    build_toc(cd);
    *success = true;
    return cd;
}

void CDIF_Close(CDIF *cd)
{
    if (!cd) return;
    disc_close(cd->disc);
    free(cd);
}

void CDIF_ReadTOC(CDIF *cd, TOC *out) { *out = cd->toc; }

static uint8_t bcd(unsigned v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

/* Q: track, index, relative and absolute MSF, CRC; P-W interleaved: Q in bit 6, pause in bit 7. */
static void make_subpw(const Disc *cd, int32_t lba, uint8_t *pw)
{
    int i = disc_track(cd, lba);
    const DiscTrack *t = &cd->t[i];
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
    (void)timeout_us;
    if (!disc_read(cd->disc, (int32_t)lba, buf)) { memset(buf + DISC_SECTOR, 0, 96); return false; }
    make_subpw(cd->disc, (int32_t)lba, buf + DISC_SECTOR);
    return true;
}

bool CDIF_ReadRawSectorPWOnly(CDIF *cd, uint8_t *buf, uint32_t lba, bool hint_fullread)
{
    (void)hint_fullread;
    if (lba >= cd->toc.tracks[100].lba) { memset(buf, 0, 96); return false; }
    make_subpw(cd->disc, (int32_t)lba, buf);
    return true;
}
