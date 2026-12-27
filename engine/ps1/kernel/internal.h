/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* Shared by the files of the kernel only. */
#pragma once
#include "../cpu/psx_rec.h"
#include "kernel.h"

#define ARG0 R.r[4]
#define ARG1 R.r[5]
#define ARG2 R.r[6]
#define ARG3 R.r[7]
#define FAILED 0xFFFFFFFFu

/* ---- kernel RAM. Documented places: ---- */
#define TABLES 0x100u    /* table of tables: address and size of each kind of control block */
#define EXCB_PTR 0x100u
#define PCB_PTR 0x108u
#define TCB_PTR 0x110u
#define EVCB_PTR 0x120u
#define A_TABLE 0x200u
#define C_TABLE 0x674u
#define B_TABLE 0x874u
#define A_COUNT 0xC0u
#define B_COUNT 0x5Eu
#define C_COUNT 0x1Eu
#define HANDLER 0xC80u   /* C0:06, the exception handler: only looked at and patched by games */
#define KERNEL_MEMORY 0xA000E000u
#define EXCB_SIZE 0x08u
#define TCB_SIZE 0xC0u
#define EVCB_SIZE 0x1Cu
#define FCB_SIZE 0x2Cu
#define DCB_SIZE 0x50u
/* Our own places. Every function has 16 bytes, its address is what the tables hold. */
#define A_CODE 0x1000u
#define B_CODE 0x2000u
#define C_CODE 0x2800u
#define CHAIN_CODE 0x3000u  /* functions of the default chain elements, two for each */
#define PAD_CODE 0x4000u    /* B0:5B; games patch and call code up to 1990h bytes after it */
#define ELEMENTS 0x6000u    /* the default chain elements */
#define PAD_CARD_ELEMENT (ELEMENTS + 7 * 16)
#define CONF 0x6100u        /* TCB count, EvCB count, stack */
#define EXIT_BUFFER 0x6120u /* the default structure of B0:18 */
#define PAD_BUFFERS 0x6160u /* of B0:15, two of 22h bytes */
#define TOKENS 0x6200u      /* strtok's copy */
#define SCRATCH 0x6300u     /* one character, for getc and putc */
#define NAMES 0x6340u
#define FCB 0x6400u         /* 16, then one for searches and one for functions on names */
#define DCB 0x6800u
#define EARLY_CARD 0x6C00u  /* the card's early interrupt handler: only looked at and patched by games */
#define STACK_TOP 0x85D8u   /* exception stack; other threads than the first have theirs at A000h, B000h, C000h */

#define I_STAT 0x1F801070u
#define I_MASK 0x1F801074u

typedef uint32_t (*KernelFn)(void);     /* arguments in R, returns v0 */

typedef struct Heap { uint32_t base, limit, end, rover; } Heap; /* end: the marker behind the last block, 0 before use */

void kernel_call(uint32_t fn); /* a function of the game or of the kernel, arguments in R */
void kernel_say(const char *format, ...) __attribute__((format(printf, 1, 2)));
void deliver_event(uint32_t class, uint32_t spec);
void undeliver_event(uint32_t class, uint32_t spec);
uint32_t enqueue(uint32_t priority, uint32_t element);
uint32_t dequeue(uint32_t priority, uint32_t element);
void set_vblank_ack(int on);
static inline int irq_pending(int n) { return psx_io_r32(I_STAT) & psx_io_r32(I_MASK) & 1u << n ? 1 : 0; }
static inline void irq_ack(int n) { psx_io_w32(I_STAT, ~(1u << n)); }

/* strings.c */
void heap_init(Heap *h, uint32_t addr, uint32_t size);
uint32_t heap_alloc(Heap *h, uint32_t size);
void heap_free(uint32_t block);
void strings_init(void);
void tty_text(const char *text);
void tty_guest(uint32_t s);
void copy_string(char *to, uint32_t from, uint32_t room); /* a string of the game, cut to room - 1 characters */
extern const KernelFn string_functions[0x40];              /* A0:0A-3F */

/* files.c */
void files_init(void), files_close_all(void);
uint32_t file_open(void), file_seek(void), file_read(void), file_write(void), file_close(void), file_isatty(void);
uint32_t file_getc(void), file_putc(void), file_rename(void), file_erase(void), file_undelete(void), file_format(void);
uint32_t file_first(void), file_next(void), file_errno(void), file_error(void), file_test_device(void);
uint32_t device_add(void), device_delete(void), tty_in_out(void), cd_open(void), cd_read(void), device_ok(void);
uint32_t device_call(uint32_t fn, uint32_t a, uint32_t b, uint32_t c, uint32_t d);
/* A file control block: words at these offsets. */
enum { F_STATUS = 0, F_PORT = 4, F_ADDRESS = 8, F_LENGTH = 0xC, F_POSITION = 0x10, F_FLAGS = 0x14, F_ERROR = 0x18,
       F_DEVICE = 0x1C, F_SIZE = 0x20, F_START = 0x24, F_NUMBER = 0x28 };
#define ASYNC 0x8000u  /* open mode: do not wait for the end */
#define CREATE 0x200u
enum { E_NOT_FOUND = 2, E_BAD_FILE = 9, E_IO = 0x10, E_EXISTS = 0x11, E_OTHER_DEVICE = 0x12, E_NO_DEVICE = 0x13,
       E_ALIGNMENT = 0x16, E_NO_HANDLE = 0x18, E_FULL = 0x1C };
uint32_t exe_header(void), exe_load(void), exe_run(void);

/* cards.c */
void cards_init(void);
uint32_t card_open(void), card_read(void), card_write(void), card_first(void), card_next(void), card_erase(void);
uint32_t card_undelete(void), card_format(void), card_rename(void), card_clear_error(void);
uint32_t card_bu_init(void), card_info(void), card_info_low(void), card_load(void), card_auto(void);
uint32_t card_write_sector(void), card_read_sector(void), card_new(void), card_status(void), card_channel(void);
uint32_t card_write_test(void), card_set_find_mode(void), card_get_find_mode(void);
void cards_vblank(void);

/* port.c */
void port_init(void);
uint32_t pad_init(void), pad_start(void), pad_stop(void), pad_init_simple(void), pad_simple(void), pad_change_ack(void);
uint32_t cards_enable(void), cards_start(void);
uint32_t pad_irq_check(void), pad_irq(void), pad_set_output(void), pad_enable(void), pad_disable(void);
