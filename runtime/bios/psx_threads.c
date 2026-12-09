/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host side of the kernel's threads (B0:0E OpenTh, 0F CloseTh, 10 ChangeTh; psx_bios.c keeps the TCBs and the
 * registers). Recompiled code keeps its frames on the C stack, so each PlayStation thread gets its own C stack: a
 * coroutine (ucontext) on the calling OS thread. Only one runs at a time and only ChangeTh switches, so the order of
 * everything is the console's, and every thread lives on the game's own OS thread (quitting needs nothing new). */
#define _XOPEN_SOURCE 600
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>

#include "psx_threads.h"

#pragma clang diagnostic ignored "-Wdeprecated-declarations"   /* ucontext: deprecated on macOS, still supported */

#define STACK (16u << 20)
static ucontext_t ctx[BIOS_THREADS];
static void *stack[BIOS_THREADS];
static void (*start_fn)(int);
static int start_th;

static void trampoline(void) { start_fn(start_th); }

void bios_thread_switch(int from, int to, int fresh, void (*entry)(int))
{
    if (fresh) {
        if (!stack[to] && !(stack[to] = malloc(STACK))) {
            fprintf(stderr, "bios: no memory for thread %d\n", to);
            abort();
        }
        getcontext(&ctx[to]);
        ctx[to].uc_stack.ss_sp = stack[to];
        ctx[to].uc_stack.ss_size = STACK;
        ctx[to].uc_link = NULL;
        makecontext(&ctx[to], trampoline, 0);
        start_fn = entry;
        start_th = to;
    }
    swapcontext(&ctx[from], &ctx[to]);
}
