/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The kit's kernel (engine/ps1/kernel) in the place of psx_bios.c: what it wants from the host. Built instead of
 * psx_bios.c with -DNFSC_OWN_BIOS=ON, until play has shown them equal. */
#include "engine/ps1/kernel/kernel.h"
#include <stdio.h>

static void line(const char *text) { fprintf(stderr, "bios: %s\n", text); }
static void print(const char *text) { fputs(text, stderr); }
__attribute__((constructor)) static void connect(void) { bios_log = line; bios_tty = print; }

/* No game of these reads the disc through the kernel once it runs. */
int bios_cd_find(const char *path, uint32_t *lba, uint32_t *size)
{
    (void)lba; (void)size;
    fprintf(stderr, "bios: file on the disc: %s\n", path);
    return 0;
}
int bios_cd_read(uint32_t lba, void *sector) { (void)lba; (void)sector; return 0; }
