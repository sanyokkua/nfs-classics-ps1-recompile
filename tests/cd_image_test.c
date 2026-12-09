/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Multi-track discs (runtime/hw/cd_image.c): a synthetic cue sheet with a data track and two CD audio tracks in
 * their own files, each audio file with a 2-second stored pregap (INDEX 00 at 00:00:00, INDEX 01 at 00:02:00), as in
 * Redump dumps such as NFS5's. Checks the TOC, which file each LBA reads from, and the subchannel Q position. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mednafen/cdrom/cdromif.h"

#define SECTOR 2352
static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Each sector is filled with (file id, sector index low byte), so a read tells where it came from. */
static void write_track(const char *path, int id, int sectors)
{
    FILE *f = fopen(path, "wb");
    uint8_t s[SECTOR];
    for (int i = 0; i < sectors; i++) {
        for (int b = 0; b < SECTOR; b += 2) { s[b] = (uint8_t)id; s[b + 1] = (uint8_t)i; }
        fwrite(s, 1, SECTOR, f);
    }
    fclose(f);
}

static int bcd2(uint8_t v) { return (v >> 4) * 10 + (v & 15); }

/* Q bits from the P-W block (bit 6 of each byte). */
static void subq(const uint8_t *pw, uint8_t *q)
{
    memset(q, 0, 12);
    for (int b = 0; b < 96; b++) if (pw[b] & 0x40) q[b >> 3] |= (uint8_t)(0x80 >> (b & 7));
}

int main(void)
{
    char dir[] = "/tmp/cd_image_test.XXXXXX", p[256];
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    snprintf(p, sizeof p, "%s/t1.bin", dir); write_track(p, 1, 300);
    snprintf(p, sizeof p, "%s/t2.bin", dir); write_track(p, 2, 150 + 200);
    snprintf(p, sizeof p, "%s/t3.bin", dir); write_track(p, 3, 150 + 100);
    snprintf(p, sizeof p, "%s/disc.cue", dir);
    FILE *c = fopen(p, "w");
    fprintf(c, "FILE \"t1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
               "FILE \"t2.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n"
               "FILE \"t3.bin\" BINARY\n  TRACK 03 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n");
    fclose(c);

    bool ok = false;
    CDIF *cd = CDIF_Open(&ok, p, false, false);
    CHECK(cd && ok, "open %s", p);
    if (!cd) return 1;
    TOC toc;
    CDIF_ReadTOC(cd, &toc);
    CHECK(toc.first_track == 1 && toc.last_track == 3, "tracks %d..%d", toc.first_track, toc.last_track);
    CHECK(toc.tracks[1].lba == 0 && toc.tracks[1].control != 0, "track 1 data at 0 (lba %u)", toc.tracks[1].lba);
    CHECK(toc.tracks[2].lba == 450 && toc.tracks[2].control == 0, "track 2 audio at 450 (lba %u)", toc.tracks[2].lba);
    CHECK(toc.tracks[3].lba == 800 && toc.tracks[3].control == 0, "track 3 audio at 800 (lba %u)", toc.tracks[3].lba);
    CHECK(toc.tracks[100].lba == 900, "lead-out at 900 (lba %u)", toc.tracks[100].lba);

    static const struct { uint32_t lba; int file, sector, track, index, rel; } want[] = {
        {0, 1, 0, 1, 1, 0}, {299, 1, 299, 1, 1, 299},
        {300, 2, 0, 2, 0, 150}, {449, 2, 149, 2, 0, 1},          /* stored pregap of track 2: index 0, counting down */
        {450, 2, 150, 2, 1, 0}, {649, 2, 349, 2, 1, 199},
        {650, 3, 0, 3, 0, 150}, {800, 3, 150, 3, 1, 0}, {899, 3, 249, 3, 1, 99},
    };
    uint8_t buf[SECTOR + 96], q[12];
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        CHECK(CDIF_ReadRawSector(cd, buf, want[i].lba, 0), "read lba %u", want[i].lba);
        CHECK(buf[0] == want[i].file && buf[1] == (uint8_t)want[i].sector, "lba %u: file %d sector %d, got %d %d",
              want[i].lba, want[i].file, want[i].sector, buf[0], buf[1]);
        subq(buf + SECTOR, q);
        int rel = (bcd2(q[3]) * 60 + bcd2(q[4])) * 75 + bcd2(q[5]), abs_ = (bcd2(q[7]) * 60 + bcd2(q[8])) * 75 + bcd2(q[9]);
        CHECK(bcd2(q[1]) == want[i].track && q[2] == want[i].index && rel == want[i].rel
              && abs_ == (int)want[i].lba + 150, "lba %u: Q track %d index %d rel %d abs %d", want[i].lba,
              bcd2(q[1]), q[2], rel, abs_);
    }
    CHECK(!CDIF_ReadRawSector(cd, buf, 900, 0), "read past the lead-out fails");
    CDIF_Close(cd);

    const char *names[] = {"t1.bin", "t2.bin", "t3.bin", "disc.cue"};
    for (int i = 0; i < 4; i++) { snprintf(p, sizeof p, "%s/%s", dir, names[i]); unlink(p); }
    rmdir(dir);
    printf("cd_image_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
