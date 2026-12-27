/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's CD drive as the console sees it: the registers 1F801800h-1F801803h, the drive's controller with its
 * commands, sector reading, CD audio and XA-ADPCM. Written from hardware documentation and published measurements.
 * Integer arithmetic only. Time comes only from psx_cd_run, so the same calls always give the same result, and one call
 * with a large count is the same as many calls with small ones. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PSX_CD_RAW = 2352, PSX_CD_SLOTS = 8, PSX_CD_SOUNDS = 2, PSX_CD_SOUND = 4032 };

/* Positions are sector numbers; 0 is 00:02:00 on the disc. */
typedef struct PsxCdTrack {
    int32_t start;  /* index 1 */
    int32_t pregap; /* sectors of index 0 before it that belong to this track; track 1 always has all before its start */
    uint8_t audio;
} PsxCdTrack;

typedef struct PsxCdDisc {
    PsxCdTrack track[99];
    int32_t end;    /* the lead-out begins */
    uint8_t tracks; /* 0: no disc */
    char region;    /* 'A', 'E' or 'I', the last letter of what GetID answers */

    /* Fills raw with a whole sector, sync bytes included, or audio samples. Called for 0 <= lba < end only.
     * Returns 0 when the sector cannot be read. Must not call the functions below. */
    int (*read)(void *user, int32_t lba, uint8_t raw[PSX_CD_RAW]);
    void *user;
} PsxCdDisc;

typedef struct PsxCdReply { /* an answer that waits for its interrupt */
    uint8_t count;          /* 0: none */
    uint8_t data[11];
} PsxCdReply;

typedef struct PsxCdWindow { /* a part of a sector in the buffer */
    uint16_t offset, size;
    uint8_t slot;
} PsxCdWindow;

typedef struct PsxCdSound { /* the samples of one sector, on their way to the output */
    int16_t sample[PSX_CD_SOUND];
    uint16_t count, next;
    uint8_t kind, stereo, emphasis;
} PsxCdSound;

typedef struct PsxCd {
    PsxCdDisc disc;
    int64_t now; /* CPU cycles since the reset; the times below count the same way */

    /* the registers */
    uint8_t bank, mask, flags, level;
    uint8_t busy, command;
    uint8_t parameter[16], parameters;         /* 5-bit counts, as in the chip: they go wrong the same way */
    uint8_t result[16], results, result_next;
    uint8_t volume[4], volume_next[4];         /* ATV0-ATV3 in use, and as written */
    uint8_t xa_mute;                           /* ADPCTL bit 0 */

    /* the sector buffer */
    uint8_t sector[PSX_CD_SLOTS][PSX_CD_RAW];
    uint8_t newest;
    PsxCdWindow window, window_next;           /* what the CPU can request; what the waiting INT1 will make it */
    PsxCdWindow moving;                        /* what it requested */
    uint16_t left;                             /* bytes of that not read yet */

    /* the controller */
    int64_t command_at, answer_at, free_at;    /* takes the command; raises the interrupt for it; may go on after one */
    uint8_t answer;                            /* that interrupt */
    uint8_t deaf;                              /* Init is at work: commands are lost */
    PsxCdReply ready, complete, error, end;
    int64_t id_at, operation_at, sector_at, motor_at, known_at;
    uint8_t operation, reply, code, after;     /* what the drive does, whether it owes INT2, the error, what follows a seek */
    uint8_t query[2];                          /* GetQ */
    uint8_t mode, file, channel, mute;
    uint8_t activity;                          /* the bit in the status: 80h play, 40h seek, 20h read, or 0 */
    uint8_t motor, motor_next;
    uint8_t open, was_open;                    /* the shell */
    uint8_t speed, taken;                      /* psx_cd_speed; the program has read the newest sector it was told of */
    int64_t early_at, touched;                 /* a sector may come from then on; last access */
    uint8_t target_new;                        /* Setloc, and nothing has gone there yet */
    uint8_t retry;                             /* ReadN, not ReadS */
    uint8_t header[8], header_valid;
    uint8_t playing;                           /* track, 0: not known yet */
    int8_t fast;                               /* Forward 1, Backward -1 */
    uint8_t side;                              /* whose peak level the next report has */
    int32_t target, head, next, resume;        /* Setloc; last sector; the coming one; where reading goes on */

    /* the sound */
    PsxCdSound sound[PSX_CD_SOUNDS];
    uint8_t sound_first, sounds;
    uint8_t header_last;                       /* XA: of the block before, for a damaged one */
    int32_t old[2], older[2];                  /* XA: with six more bits than a sample */
    uint8_t kind, emphasis, phase, input_at, step_at;
    int16_t input[2][16], step[2][64];         /* rings: samples as on the disc, and at 132,300 Hz */
    int16_t emphasis_in[2], emphasis_out[2];

    /* The interrupt request line, called with the new level at each change. The interrupt controller takes the change
     * from 0 to 1. May be null. Must not call the functions below. */
    void (*irq)(void *user, int level);
    void *user;
} PsxCd;

/* Puts a disc in (copied), null takes it out. Before psx_cd_reset, or while the shell is open. */
void psx_cd_insert(PsxCd *c, const PsxCdDisc *disc);

/* Power on, with the disc already spinning and its table of contents known. Keeps irq, user, the disc, the speed and whether the
 * shell is open; irq is not called. Begin with a PsxCd of zeros. */
void psx_cd_reset(PsxCd *c);

void psx_cd_shell(PsxCd *c, int open); /* the player opens or closes the shell; may call irq */

/* No console's drive does this: data sectors come up to factor times (1-16) as fast, so that loading takes less time, but never
 * before the program has read the last one. CD audio and XA sound keep their speed. From the next sector on; kept by psx_cd_reset. */
void psx_cd_speed(PsxCd *c, int factor);

void psx_cd_run(PsxCd *c, int64_t cycles); /* CPU cycles (33.8688 MHz) pass */

/* CPU cycles (at least 1) until the drive next does something by itself, the only time psx_cd_run can call irq, if no
 * other call comes between; INT64_MAX for never. */
int64_t psx_cd_next(const PsxCd *c);

/* 8-bit accesses, address 1F801800h-1F801803h. peek has no side effects. */
uint8_t psx_cd_read(PsxCd *c, uint32_t address);
uint8_t psx_cd_peek(const PsxCd *c, uint32_t address);
void psx_cd_write(PsxCd *c, uint32_t address, uint8_t value);

uint32_t psx_cd_dma_read(PsxCd *c);        /* DMA channel 3: one word, first byte lowest */
uint32_t psx_cd_data_ready(const PsxCd *c); /* words left of the requested sector */

/* One sample at 44,100 Hz, left and right, after the volume matrix and mute. Call it every 768 CPU cycles, also when
 * nobody listens: XA sectors leave the drive this way. */
void psx_cd_audio(PsxCd *c, int16_t out[2]);

#ifdef __cplusplus
}
#endif
