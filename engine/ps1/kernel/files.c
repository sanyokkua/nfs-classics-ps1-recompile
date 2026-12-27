/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* Files: handles and devices. The work is done by the functions in the device's block, so a device that the game adds
 * (B0:47) is used like the kernel's own: "cdrom" and the console here, "bu" in cards.c. */
#include "internal.h"

enum { TTY_WRITE_RETURNS_LENGTH = 0 }; /* the console's dummy TTY returns 0 */
enum { FILES = 16, SEARCH = 16, BY_NAME = 17 }; /* the last two are ours: they are not handles */
enum { DEVICES = 10 };

/* A device control block */
enum { D_NAME = 0, D_FLAGS = 4, D_SECTOR = 8, D_TITLE = 0xC, D_INIT = 0x10, D_OPEN = 0x14, D_IN_OUT = 0x18, D_CLOSE = 0x1C,
       D_READ = 0x24, D_WRITE = 0x28, D_ERASE = 0x2C, D_UNDELETE = 0x30, D_FIRST = 0x34, D_NEXT = 0x38, D_FORMAT = 0x3C,
       D_RENAME = 0x44, D_REMOVE = 0x48 };
enum { IS_CHARACTERS = 1, IS_TTY = 2 }; /* flags */
enum { TTY_READ = 1, TTY_WRITE = 2 };   /* what in_out is asked for */
#define A_FN(n) (A_CODE + (n) * 16u)

static uint32_t errno_;
static uint32_t name_used; /* bytes at NAMES */

static uint32_t fail(uint32_t error) { return errno_ = error, FAILED; }
static uint32_t block(uint32_t n) { return FCB + n * FCB_SIZE; }

static uint32_t file_of(uint32_t fd) /* 0 for a bad or unused handle */
{
    return fd < FILES && psx_r32(block(fd) + F_STATUS) ? block(fd) : 0;
}

uint32_t device_call(uint32_t fn, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (!fn) return 0;
    ARG0 = a, ARG1 = b, ARG2 = c, ARG3 = d;
    kernel_call(fn);
    return R.r[2];
}

/* ---- devices ---- */

static uint32_t device_named(const char *name)
{
    char other[16];
    for (uint32_t d = DCB; d < DCB + DEVICES * DCB_SIZE; d += DCB_SIZE) {
        if (!psx_r32(d + D_NAME)) continue;
        copy_string(other, psx_r32(d + D_NAME), sizeof other);
        if (!strcmp(name, other)) return d;
    }
    return 0;
}

/* Fills a block of its own for "device<port, hexadecimal>:path"; path is the address of what follows the colon. */
static uint32_t resolve(uint32_t name, uint32_t fcb, uint32_t *path)
{
    char text[32];
    uint32_t n = 0, end, port = 0, device;
    while (name && psx_r8(name) == ' ') name++;
    copy_string(text, name, sizeof text);
    while (text[n] && text[n] != ':') n++;
    if (text[n] != ':') return errno_ = E_NO_DEVICE, 0;
    *path = name + n + 1;
    for (end = n; end > 0; end--) {
        char c = text[end - 1], low = (char)(c | 0x20);
        if (!((c >= '0' && c <= '9') || (low >= 'a' && low <= 'f'))) break;
    }
    for (uint32_t i = end; i < n; i++)
        port = port << 4 | (uint32_t)(text[i] <= '9' ? text[i] - '0' : (text[i] | 0x20) - 'a' + 10);
    text[end] = 0;
    device = device_named(text);
    if (!device) return errno_ = E_NO_DEVICE, 0;
    for (uint32_t i = 0; i < F_NUMBER; i += 4) psx_w32(fcb + i, 0);
    psx_w32(fcb + F_PORT, port);
    psx_w32(fcb + F_FLAGS, psx_r32(device + D_FLAGS));
    psx_w32(fcb + F_DEVICE, device);
    return device;
}

static uint32_t add(uint32_t info)
{
    for (uint32_t d = DCB; d < DCB + DEVICES * DCB_SIZE; d += DCB_SIZE) {
        if (psx_r32(d + D_NAME)) continue;
        for (uint32_t i = 0; i < DCB_SIZE; i += 4) psx_w32(d + i, psx_r32(info + i));
        device_call(psx_r32(d + D_INIT), 0, 0, 0, 0);
        return 1;
    }
    return 0;
}
/* PSX_KERNEL_FITTED: for a port whose earlier release ran without the game's own devices (debug output over the serial
 * line, whose waiting costs time): the game hears that it was added, and opening it fails. */
uint32_t device_add(void)
{
#ifdef PSX_KERNEL_FITTED
    const int ignored = 1;
#else
    const int ignored = 0;
#endif
    return ignored ? 1 : add(ARG0);
}

uint32_t device_delete(void)
{
    char name[16];
    uint32_t device;
    copy_string(name, ARG0, sizeof name);
    device = device_named(name);
    if (!device) return 0;
    device_call(psx_r32(device + D_REMOVE), 0, 0, 0, 0);
    psx_w32(device + D_NAME, 0);
    return 1;
}

static uint32_t name_at(const char *text)
{
    uint32_t at = NAMES + name_used;
    for (uint32_t i = 0; i <= strlen(text); i++) psx_w8(at + i, (uint8_t)text[i]);
    name_used += (uint32_t)strlen(text) + 1;
    return at;
}

typedef struct Entry { uint8_t at, fn; } Entry;
static void own_device(const char *name, const char *title, uint32_t flags, uint32_t sector, const Entry *list)
{
    uint32_t info = DCB + (DEVICES - 1) * DCB_SIZE; /* built in the last block, which is free at the start */
    for (uint32_t i = 0; i < DCB_SIZE; i += 4) psx_w32(info + i, 0);
    for (; list->fn; list++) psx_w32(info + list->at, A_FN(list->fn));
    psx_w32(info + D_FLAGS, flags), psx_w32(info + D_SECTOR, sector), psx_w32(info + D_TITLE, name_at(title));
    uint32_t text = name_at(name);
    for (uint32_t d = DCB; d < info; d += DCB_SIZE) {
        if (psx_r32(d + D_NAME)) continue;
        for (uint32_t i = 0; i < DCB_SIZE; i += 4) psx_w32(d + i, psx_r32(info + i));
        psx_w32(d + D_NAME, text);
        break;
    }
    for (uint32_t i = 0; i < DCB_SIZE; i += 4) psx_w32(info + i, 0);
}

void files_init(void)
{
    static const Entry tty[] = {{D_IN_OUT, 0x5D}, {0, 0}};
    static const Entry cd[] = {{D_OPEN, 0x5F}, {D_READ, 0x60}, {D_CLOSE, 0x61}, {D_FIRST, 0x62}, {D_NEXT, 0x63}, {0, 0}};
    static const Entry card[] = {{D_OPEN, 0x65}, {D_READ, 0x66}, {D_WRITE, 0x67}, {D_CLOSE, 0x68}, {D_FIRST, 0x69},
        {D_NEXT, 0x6A}, {D_ERASE, 0x6B}, {D_UNDELETE, 0x6C}, {D_FORMAT, 0x6D}, {D_RENAME, 0x6E}, {0, 0}};
    errno_ = name_used = 0;
    psx_w32(TABLES + 0x40, FCB), psx_w32(TABLES + 0x44, FILES * FCB_SIZE);
    psx_w32(TABLES + 0x50, DCB), psx_w32(TABLES + 0x54, DEVICES * DCB_SIZE);
    own_device("tty", "CONSOLE", IS_CHARACTERS, 1, tty);
    own_device("cdrom", "CD-ROM", 0x14, 0x800, cd);
    own_device("bu", "MEMORY CARD", 0x14, 0x80, card);
    for (uint32_t n = 0; n < FILES + 2; n++) psx_w32(block(n) + F_NUMBER, n);
    for (uint32_t n = 0; n < 2; n++) { /* standard input and output */
        psx_w32(block(n) + F_STATUS, n + 1);
        psx_w32(block(n) + F_FLAGS, IS_CHARACTERS);
        psx_w32(block(n) + F_DEVICE, DCB);
    }
}

/* ---- handles ---- */

uint32_t file_open(void)
{
    uint32_t mode = ARG1, name = ARG0, n = 0, fcb, device, path;
    while (n < FILES && psx_r32(block(n) + F_STATUS)) n++;
    if (n == FILES) { /* a console jumps out of the game here (_ioabort) */
        kernel_say("kernel: open: no free file handle");
        return fail(E_NO_HANDLE);
    }
    fcb = block(n);
    device = resolve(name, fcb, &path);
    if (!device) return FAILED;
    psx_w32(fcb + F_STATUS, mode);
    if (device_call(psx_r32(device + D_OPEN), fcb, path, mode, 0)) {
        psx_w32(fcb + F_STATUS, 0);
        return fail(psx_r32(fcb + F_ERROR));
    }
    return n;
}

uint32_t file_seek(void)
{
    uint32_t fcb = file_of(ARG0);
    if (!fcb) return fail(E_BAD_FILE);
    if (ARG2 > 2) return fail(E_ALIGNMENT);
    if (ARG2 == 0) psx_w32(fcb + F_POSITION, ARG1);
    if (ARG2 == 1) psx_w32(fcb + F_POSITION, psx_r32(fcb + F_POSITION) + ARG1);
    return psx_r32(fcb + F_POSITION); /* 2 has no effect */
}

static uint32_t transfer(uint32_t fd, uint32_t address, uint32_t length, uint32_t how, uint32_t function)
{
    uint32_t fcb = file_of(fd), device, result;
    if (!fcb) return fail(E_BAD_FILE);
    device = psx_r32(fcb + F_DEVICE);
    psx_w32(fcb + F_ADDRESS, address), psx_w32(fcb + F_LENGTH, length);
    if (psx_r32(fcb + F_FLAGS) & IS_CHARACTERS) result = device_call(psx_r32(device + D_IN_OUT), fcb, how, 0, 0);
    else result = device_call(psx_r32(device + function), fcb, address, length, 0);
    if ((int32_t)result < 0) errno_ = psx_r32(fcb + F_ERROR);
    return result;
}
uint32_t file_read(void) { return transfer(ARG0, ARG1, ARG2, TTY_READ, D_READ); }
uint32_t file_write(void) { return transfer(ARG0, ARG1, ARG2, TTY_WRITE, D_WRITE); }

uint32_t file_close(void)
{
    uint32_t fd = ARG0, fcb = file_of(fd);
    if (!fcb) return fail(E_BAD_FILE);
    if (device_call(psx_r32(psx_r32(fcb + F_DEVICE) + D_CLOSE), fcb, 0, 0, 0)) return fail(psx_r32(fcb + F_ERROR));
    psx_w32(fcb + F_STATUS, 0);
    return fd;
}

void files_close_all(void) /* the console's own two stay open */
{
    for (uint32_t fd = 2; fd < FILES; fd++)
        if (file_of(fd)) ARG0 = fd, file_close();
}

uint32_t file_isatty(void)
{
    uint32_t fcb = file_of(ARG0);
    return fcb ? psx_r32(fcb + F_FLAGS) & IS_TTY : (errno_ = E_BAD_FILE, 0);
}
uint32_t file_getc(void)
{
    return transfer(ARG0, SCRATCH, 1, TTY_READ, D_READ) == 1 ? (uint32_t)(int8_t)psx_r8(SCRATCH) : FAILED;
}
uint32_t file_putc(void) { return psx_w8(SCRATCH, ARG0), transfer(ARG1, SCRATCH, 1, TTY_WRITE, D_WRITE); }

uint32_t file_errno(void) { return errno_; }
uint32_t file_error(void)
{
    uint32_t fcb = file_of(ARG0);
    return fcb ? psx_r32(fcb + F_ERROR) : fail(E_BAD_FILE);
}

/* ---- functions on names: 1 for success. The device's function returns 0 then. ---- */

static uint32_t by_name(uint32_t function)
{
    uint32_t fcb = block(BY_NAME), path, device = resolve(ARG0, fcb, &path);
    if (!device) return 0;
    if (!device_call(psx_r32(device + function), fcb, path, 0, 0)) return 1;
    return errno_ = psx_r32(fcb + F_ERROR), 0;
}
uint32_t file_erase(void) { return by_name(D_ERASE); }
uint32_t file_undelete(void) { return by_name(D_UNDELETE); }
uint32_t file_format(void) { return by_name(D_FORMAT); }

uint32_t file_rename(void)
{
    uint32_t fcb = block(BY_NAME), old = ARG0, new = ARG1, old_path, new_path;
    uint32_t to = resolve(new, fcb, &new_path), to_port = psx_r32(fcb + F_PORT);
    uint32_t from = resolve(old, fcb, &old_path);
    if (!to || !from) return 0;
    if (to != from || to_port != psx_r32(fcb + F_PORT)) return errno_ = E_OTHER_DEVICE, 0;
    if (!device_call(psx_r32(from + D_RENAME), fcb, old_path, fcb, new_path)) return 1;
    return errno_ = psx_r32(fcb + F_ERROR), 0;
}

uint32_t file_first(void)
{
    uint32_t fcb = block(SEARCH), entry = ARG1, path, device = resolve(ARG0, fcb, &path);
    return device ? device_call(psx_r32(device + D_FIRST), fcb, path, entry, 0) : 0;
}
uint32_t file_next(void)
{
    uint32_t fcb = block(SEARCH), device = psx_r32(fcb + F_DEVICE);
    return device ? device_call(psx_r32(device + D_NEXT), fcb, ARG0, 0, 0) : 0;
}

uint32_t file_test_device(void)
{
    uint32_t path, device = resolve(ARG0, block(BY_NAME), &path);
    return device && psx_r32(device + D_SECTOR) != 0x80; /* 0 for memory cards, too, as on the console */
}

/* ---- the console (TTY) ---- */

uint32_t device_ok(void) { return 0; }

uint32_t tty_in_out(void)
{
    uint32_t from = psx_r32(ARG0 + F_ADDRESS), n = psx_r32(ARG0 + F_LENGTH);
    char text[128];
    if (ARG1 != TTY_WRITE) return 0;
    for (uint32_t i = 0; i < n;) {
        uint32_t part = 0;
        while (i < n && part < sizeof text - 1) {
            char c = (char)psx_r8(from + i++);
            if (c) text[part++] = c;
        }
        text[part] = 0;
        tty_text(text);
    }
    return TTY_WRITE_RETURNS_LENGTH ? n : 0;
}

/* ---- the disc ---- */

static int cd_find(uint32_t path, uint32_t *lba, uint32_t *size)
{
    char name[128];
    copy_string(name, path, sizeof name - 2);
    if (!strchr(name, ';')) strcat(name, ";1");
    return bios_cd_find(name, lba, size);
}

uint32_t cd_open(void)
{
    uint32_t fcb = ARG0, lba, size;
    if (!cd_find(ARG1, &lba, &size)) return psx_w32(fcb + F_ERROR, E_NOT_FOUND), FAILED;
    psx_w32(fcb + F_SIZE, size), psx_w32(fcb + F_START, lba);
    return 0;
}

/* Whole sectors go to memory, also at the end of the file; the result is cut to its size. */
uint32_t cd_read(void)
{
    uint32_t fcb = ARG0, to = ARG1, length = ARG2, at = psx_r32(fcb + F_POSITION), size = psx_r32(fcb + F_SIZE);
    uint8_t sector[2048];
    if (at % 2048 || length % 2048 || at >= size) return psx_w32(fcb + F_ERROR, E_ALIGNMENT), FAILED;
    if (!length) return psx_w32(fcb + F_ERROR, E_IO), FAILED;
    if (length > size - at) length = size - at;
    for (uint32_t done = 0; done < length; done += 2048) {
        if (!bios_cd_read(psx_r32(fcb + F_START) + (at + done) / 2048, sector)) return psx_w32(fcb + F_ERROR, E_IO), FAILED;
        for (uint32_t i = 0; i < 2048; i++) psx_w8(to + done + i, sector[i]);
    }
    psx_w32(fcb + F_POSITION, at + length);
    return length;
}

/* ---- programs ---- */

/* An executable's header is one sector; the words from 10h on go to the caller: pc, gp, address, size, data address and
 * size, memory to clear and its size, stack, stack offset, room for five registers. */
static uint32_t header(uint32_t name, uint32_t to, uint32_t *lba)
{
    uint32_t path, size, device = resolve(name, block(BY_NAME), &path);
    uint8_t sector[2048];
    if (!device || psx_r32(device + D_OPEN) != A_FN(0x5F)) return 0;
    if (!cd_find(path, lba, &size) || size < 2048 || !bios_cd_read(*lba, sector)) return errno_ = E_NOT_FOUND, 0;
    for (uint32_t i = 0; i < 0x3C; i++) psx_w8(to + i, sector[0x10 + i]);
    return 1;
}

uint32_t exe_header(void)
{
    uint32_t lba;
    return header(ARG0, ARG1, &lba);
}

uint32_t exe_load(void)
{
    uint32_t info = ARG1, lba, to, size;
    uint8_t sector[2048];
    if (!header(ARG0, info, &lba)) return 0;
    to = psx_r32(info + 8), size = psx_r32(info + 0xC);
    for (uint32_t done = 0; done < size; done += 2048) {
        if (!bios_cd_read(lba + 1 + done / 2048, sector)) break; /* not reported on a console either */
        for (uint32_t i = 0; i < 2048 && done + i < size; i++) psx_w8(to + done + i, sector[i]);
    }
    return 1;
}

uint32_t exe_run(void)
{
    static const uint8_t saved[5] = {29, 30, 28, 31, 16};
    uint32_t info = ARG0, clear = psx_r32(info + 0x18), size = (psx_r32(info + 0x1C) + 3) & ~3u, stack = psx_r32(info + 0x20);
    for (uint32_t i = 0; i < 5; i++) psx_w32(info + 0x28 + i * 4, R.r[saved[i]]);
    for (uint32_t i = 0; i < size; i += 4) psx_w32(clear + i, 0);
    if (stack) R.r[29] = R.r[30] = stack + psx_r32(info + 0x24);
    R.r[28] = psx_r32(info + 4);
    ARG0 = ARG1, ARG1 = ARG2, R.r[16] = info;
    psx_call(psx_r32(info));
    for (uint32_t i = 0; i < 5; i++) R.r[saved[i]] = psx_r32(info + 0x28 + i * 4);
    return 1;
}
