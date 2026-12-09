/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host side of the kernel's threads (psx_threads.c). */
#pragma once

#define BIOS_THREADS 16   /* TCBs with a C stack (SYSTEM.CNF asks for 4 in NFS5) */

/* Leave thread `from` and run `to`: from its entry(to) when fresh, else where it last left. Returns when some thread
 * switches back to `from`. */
void bios_thread_switch(int from, int to, int fresh, void (*entry)(int));
