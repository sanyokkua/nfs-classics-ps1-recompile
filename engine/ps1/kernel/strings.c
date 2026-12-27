/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* A0:0A-3F and what belongs to them: memory, strings, numbers, the heap, output of characters. The documented faults of
 * the console's functions are kept where a program can see them without a crash. */
#include "internal.h"

static uint32_t seed;       /* rand */
static uint32_t token_next; /* strtok: where the next call begins */
static Heap heap;

void strings_init(void)
{
    seed = token_next = 0;
    memset(&heap, 0, sizeof heap);
}

void copy_string(char *to, uint32_t from, uint32_t room)
{
    uint32_t n = 0;
    for (; from && n + 1 < room && psx_r8(from + n); n++) to[n] = (char)psx_r8(from + n);
    to[n] = 0;
}

/* ---- memory ---- */

static uint32_t copy(uint32_t dst, uint32_t src, uint32_t len)
{
    for (uint32_t i = 0; i < len && len <= 0x7FFFFFFF; i++) psx_w8(dst + i, psx_r8(src + i));
    return dst;
}
static uint32_t a_memcpy(void) { return ARG0 ? copy(ARG0, ARG1, ARG2) : 0; }
static uint32_t a_bcopy(void) { return ARG0 ? copy(ARG1, ARG0, ARG2), ARG0 : 0; }

static uint32_t a_memmove(void)
{
    uint32_t dst = ARG0, src = ARG1, len = ARG2;
    if (!dst || len > 0x7FFFFFFF) return dst;
    if (dst <= src || dst >= src + len) return copy(dst, src, len);
    for (uint32_t i = len + 1; i-- > 0;) psx_w8(dst + i, psx_r8(src + i)); /* one byte too many, as on the console */
    return dst;
}

static uint32_t fill(uint32_t dst, uint32_t value, uint32_t len)
{
    if (!dst || !len || len > 0x7FFFFFFF) return 0;
    for (uint32_t i = 0; i < len; i++) psx_w8(dst + i, value & 0xFF);
    return dst;
}
static uint32_t a_memset(void) { return fill(ARG0, ARG1, ARG2); }
static uint32_t a_bzero(void) { return fill(ARG0, 0, ARG1); }

static uint32_t a_memcmp(void) /* the difference of the bytes after the first different ones, as on the console */
{
    for (uint32_t i = 0; ARG0 && ARG1 && i < ARG2 && ARG2 <= 0x7FFFFFFF; i++)
        if (psx_r8(ARG0 + i) != psx_r8(ARG1 + i)) return psx_r8(ARG0 + i + 1) - psx_r8(ARG1 + i + 1);
    return 0;
}

static uint32_t a_memchr(void)
{
    for (uint32_t i = 0; ARG0 && i < ARG2 && ARG2 <= 0x7FFFFFFF; i++)
        if (psx_r8(ARG0 + i) == (ARG1 & 0xFF)) return ARG0 + i;
    return 0;
}

/* ---- strings ---- */

static uint32_t length(uint32_t s)
{
    uint32_t n = 0;
    while (s && psx_r8(s + n)) n++;
    return n;
}
static uint32_t a_strlen(void) { return length(ARG0); }

static uint32_t a_strcpy(void) { return ARG0 && ARG1 ? copy(ARG0, ARG1, length(ARG1) + 1) : 0; }
static uint32_t a_strcat(void) { return ARG0 && ARG1 ? copy(ARG0 + length(ARG0), ARG1, length(ARG1) + 1), ARG0 : 0; }

static uint32_t a_strncpy(void)
{
    uint32_t end = 0;
    if (!ARG0 || !ARG1) return 0;
    for (uint32_t i = 0; (int32_t)i < (int32_t)ARG2; i++) {
        uint32_t c = end ? 0 : psx_r8(ARG1 + i);
        end |= !c;
        psx_w8(ARG0 + i, c);
    }
    return ARG0;
}

static uint32_t a_strncat(void)
{
    uint32_t n = length(ARG1), most = (int32_t)ARG2 > 0 ? ARG2 : 0, end = ARG0 + length(ARG0);
    if (!ARG0 || !ARG1) return 0;
    if (n > most) n = most;
    copy(end, ARG1, n);
    psx_w8(end + n, 0);
    return ARG0;
}

static uint32_t compare(uint32_t a, uint32_t b, uint32_t len)
{
    if (!a || !b) return a ? 1 : b ? FAILED : 0;
    for (uint32_t i = 0; i < len; i++) {
        uint32_t x = psx_r8(a + i), y = psx_r8(b + i);
        if (x != y) return (uint32_t)((int8_t)x - (int8_t)y);
        if (!x) break;
    }
    return 0;
}
static uint32_t a_strcmp(void) { return compare(ARG0, ARG1, FAILED); }
static uint32_t a_strncmp(void) { return compare(ARG0, ARG1, (int32_t)ARG2 > 0 ? ARG2 : 0); }

static uint32_t find(uint32_t s, uint32_t c) /* also the 0 at the end */
{
    for (; s; s++) {
        if (psx_r8(s) == (c & 0xFF)) return s;
        if (!psx_r8(s)) return 0;
    }
    return 0;
}
static uint32_t a_strchr(void) { return find(ARG0, ARG1); }

static uint32_t a_strrchr(void)
{
    for (uint32_t n = length(ARG0) + 1; ARG0 && n-- > 0;)
        if (psx_r8(ARG0 + n) == (ARG1 & 0xFF)) return ARG0 + n;
    return 0;
}

static uint32_t span(uint32_t s, uint32_t list, int in_list) /* characters up to the first that is not (is) in the list */
{
    uint32_t n = 0;
    while (psx_r8(s + n) && (find(list, psx_r8(s + n)) != 0) == in_list) n++;
    return n;
}
static uint32_t a_strspn(void) { return span(ARG0, ARG1, 1); }
static uint32_t a_strcspn(void) { return span(ARG0, ARG1, 0); }
static uint32_t a_strpbrk(void) /* nothing found gives src, or 0 if that is empty, as on the console */
{
    uint32_t n = span(ARG0, ARG1, 0);
    return psx_r8(ARG0 + n) ? ARG0 + n : n ? ARG0 : 0;
}

static uint32_t a_strtok(void) /* with the console's faulty skipping, but it stops at the end of the string */
{
    uint32_t start, end;
    if (ARG0) {
        uint32_t n = length(ARG0);
        copy(TOKENS, ARG0, n < 0xFF ? n : 0xFF);
        psx_w8(TOKENS + (n < 0xFF ? n : 0xFF), 0);
        token_next = TOKENS;
    }
    start = token_next;
    if (!start || !psx_r8(start)) return 0;
    end = start + span(start, ARG1, 0);
    token_next = end;
    if (!psx_r8(end)) return start;
    psx_w8(end, 0);
    token_next = end + 1;
    if (length(ARG1) == 1) { /* then the first character of the next piece is lost */
        token_next += span(token_next, ARG1, 1);
        if (psx_r8(token_next)) token_next++;
    }
    return start;
}

static uint32_t a_strstr(void) /* does not go back after a partial match, as on the console */
{
    uint32_t s = ARG0, part = ARG1, n = 0;
    if (!s || !part || !psx_r8(part)) return 0;
    for (; psx_r8(s); s++) {
        n = psx_r8(s) == psx_r8(part + n) ? n + 1 : 0;
        if (!psx_r8(part + n)) return s + 1 - n;
    }
    return 0;
}

/* ---- numbers ---- */

static uint32_t digit(uint32_t c)
{
    c &= 0xFF;
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 9999999;
}

enum { MINUS = 1, ZERO_IS_OCTAL = 2 }; /* what differs between strtoul, strtol and atoi */

static uint32_t number(uint32_t s, uint32_t *end, uint32_t base, int rules)
{
    uint32_t value = 0, negative = 0;
    while (psx_r8(s) == ' ' || (psx_r8(s) >= 9 && psx_r8(s) <= 13)) s++;
    if (rules & MINUS && psx_r8(s) == '-') negative = 1, s++;
    if (base < 2 || base > 36) base = 10;
    uint32_t c = psx_r8(s), after = c == '0' ? psx_r8(s + 1) | 0x20 : 0;
    if (after == 'x') base = 16, s += 2;
    else if (after == 'b') base = 2, s += 2;
    else if (c == '0' && rules & ZERO_IS_OCTAL) base = 8;
    else if ((c | 0x20) == 'o' && !(rules & ZERO_IS_OCTAL)) base = 8, s++;
    for (; digit(psx_r8(s)) < base; s++) value = value * base + digit(psx_r8(s));
    *end = s;
    return negative ? 0u - value : value;
}

static uint32_t a_atoi(void)
{
    uint32_t end;
    return ARG0 ? number(ARG0, &end, 10, MINUS | ZERO_IS_OCTAL) : 0;
}
static uint32_t to_number(int rules)
{
    uint32_t end, value;
    if (!ARG0) return 0;
    value = number(ARG0, &end, ARG2, rules);
    psx_w32(ARG1, end);
    return value;
}
static uint32_t a_strtol(void) { return to_number(MINUS); }
static uint32_t a_strtoul(void) { return to_number(0); }
static uint32_t a_atob(void)
{
    uint32_t end = 0, value = ARG0 ? number(ARG0, &end, 10, MINUS) : 0;
    psx_w32(ARG1, value);
    return end;
}

static uint32_t a_abs(void) { return ARG0 >> 31 ? 0u - ARG0 : ARG0; }
static uint32_t a_todigit(void) { return digit(ARG0); }
static uint32_t a_toupper(void) { uint32_t c = ARG0 & 0xFF; return c >= 'a' && c <= 'z' ? c - 32 : c; }
static uint32_t a_tolower(void) { uint32_t c = ARG0 & 0xFF; return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static uint32_t a_rand(void) { return (seed = seed * 0x41C64E6Du + 0x3039) >> 16 & 0x7FFF; }
static uint32_t a_srand(void) { return seed = ARG0, 0; }

static uint32_t a_lsearch(void)
{
    uint32_t key = ARG0, at = ARG1, width = ARG3, fn = psx_r32(R.r[29] + 0x10);
    for (int32_t left = (int32_t)ARG2; left > 0; left--, at += width) {
        ARG0 = key, ARG1 = at;
        kernel_call(fn);
        if (!R.r[2]) return at;
    }
    return 0;
}

/* ---- the heap: each block has its size, a multiple of 4, in front, with bit 0 for a free one ---- */

#define HEAP_END 0xFFFFFFFEu

void heap_init(Heap *h, uint32_t addr, uint32_t size)
{
    h->base = (addr + 3) & ~3u, h->limit = h->base + (size & ~3u);
    h->end = h->rover = 0;
}

/* Joins the free blocks behind p to it; what the header holds afterwards is the size without bit 0. */
static uint32_t join(Heap *h, uint32_t p)
{
    uint32_t size = psx_r32(p) & ~3u, next = p + 4 + size;
    while (next < h->end && psx_r32(next) & 1) {
        if (h->rover == next) h->rover = p;
        size += 4 + (psx_r32(next) & ~3u);
        next = p + 4 + size;
    }
    return size;
}

static void split(uint32_t p, uint32_t have, uint32_t want) /* the block at p becomes a used one of the wanted size */
{
    if (have > want) psx_w32(p + 4 + want, (have - want - 4) | 1);
    psx_w32(p, want);
}

static uint32_t first_fit(Heap *h, uint32_t p, uint32_t stop, uint32_t want)
{
    while (p < stop) {
        uint32_t header = psx_r32(p), size = header & ~3u;
        if (size > h->end - p) {
            kernel_say("kernel: the heap is damaged at %08X", p);
            return 0;
        }
        if (header & 1) {
            size = join(h, p);
            if (size >= want) return split(p, size, want), p;
            psx_w32(p, size | 1);
        }
        p += 4 + size;
    }
    return 0;
}

uint32_t heap_alloc(Heap *h, uint32_t size)
{
    uint32_t want = (size + 3) & ~3u, p, last_used = 0;
    if (!h->base || size > 0x7FFFFFFF) return 0;
    if (!h->end) h->end = h->rover = h->base, psx_w32(h->base, HEAP_END);
    p = first_fit(h, h->rover, h->end, want);
    if (!p) p = first_fit(h, h->base, h->rover, want);
    if (!p) {
        /* The end marker is not counted in the size of the heap: it may take the first word behind it. */
        if ((uint64_t)h->end + 4 + want > h->limit) {
            for (uint32_t q = h->base; q < h->end; q += 4 + (psx_r32(q) & ~3u)) last_used = !(psx_r32(q) & 1);
            return last_used ? FAILED : 0; /* the console's two answers */
        }
        p = h->end;
        h->end = p + 4 + want;
        psx_w32(p, want), psx_w32(h->end, HEAP_END);
    }
    h->rover = p;
    return p + 4;
}

void heap_free(uint32_t block) { psx_w32(block - 4, psx_r32(block - 4) | 1); }

static uint32_t a_malloc(void) { return heap_alloc(&heap, ARG0); }
static uint32_t a_free(void)
{
    if (ARG0) heap_free(ARG0); /* the console writes to address -4 */
    return 0;
}
static uint32_t a_init_heap(void) { return heap_init(&heap, ARG0, ARG1), 0; }
static uint32_t a_calloc(void)
{
    uint32_t size = ARG0 * ARG1, block = heap_alloc(&heap, size);
    if (block == FAILED) return 0;
    fill(block, 0, size);
    return block;
}

/* The console grows a block without counting the headers it swallows and so breaks its heap; this one does not. */
static uint32_t a_realloc(void)
{
    uint32_t old = ARG0, want = (ARG1 + 3) & ~3u, have, p = old - 4, new;
    if (!old) return heap_alloc(&heap, ARG1);
    if (!ARG1) return heap_free(old), 0;
    if (ARG1 > 0x7FFFFFFF) return 0;
    have = psx_r32(p) & ~3u;
    if (have < want) {
        uint32_t joined = join(&heap, p);
        if (joined < want) {
            psx_w32(p, joined);
            new = heap_alloc(&heap, want);
            if (!new || new == FAILED) return 0;
            copy(new, old, have);
            heap_free(old);
            return new;
        }
        have = joined;
    }
    return split(p, have, want), old;
}

/* ---- output of characters ---- */

static char out[256];
static unsigned out_length;

static void flush_out(void)
{
    out[out_length] = 0;
    if (out_length && bios_tty) bios_tty(out);
    out_length = 0;
}
static void put(uint32_t c)
{
    if (!(c & 0xFF)) return; /* the callback takes a string */
    out[out_length++] = (char)c;
    if (out_length == sizeof out - 1) flush_out();
}

void tty_text(const char *text)
{
    while (*text) put((uint8_t)*text++);
    flush_out();
}
void tty_guest(uint32_t s)
{
    if (!s) return tty_text("<NULL>");
    while (psx_r8(s)) put(psx_r8(s++));
    flush_out();
}
static uint32_t a_puts(void) { return tty_guest(ARG0), 0; }
static uint32_t a_putchar(void) { return put(ARG0), flush_out(), 0; }

typedef struct Format { int left, plus, space, hash, zero, half; int32_t width, precision; } Format;

static uint32_t pad_out(uint32_t c, int32_t n)
{
    for (int32_t i = 0; i < n; i++) put(c);
    return n > 0 ? (uint32_t)n : 0;
}

/* Text of len characters in its field; returns the characters printed. */
static uint32_t field(const Format *f, const char *text, uint32_t len)
{
    uint32_t n = 0;
    int32_t room = f->width - (int32_t)len;
    if (!f->left) n += pad_out(f->zero ? '0' : ' ', room);
    for (uint32_t i = 0; i < len; i++) put((uint8_t)text[i]);
    if (f->left) n += pad_out(' ', room);
    return n + len;
}

static uint32_t print_number(Format f, uint32_t v, uint32_t kind)
{
    char text[600], digits[16];
    const char *set = kind == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
    int is_signed = kind == 'd' || kind == 'D' || kind == 'i', n = 0, len = 0;
    uint32_t base = is_signed || kind == 'u' || kind == 'U' ? 10 : kind == 'o' || kind == 'O' ? 8 : 16, value = v;
    if (is_signed && v >> 31) text[len++] = '-', v = 0u - v;
    else if (is_signed && f.plus) text[len++] = '+';
    else if (is_signed && f.space) text[len++] = ' ';
    if (f.hash && base == 16 && value) text[len++] = '0', text[len++] = kind == 'X' ? 'X' : 'x';
    for (uint32_t rest = v; rest; rest /= base) digits[n++] = set[rest % base];
    if (!v && f.precision) digits[n++] = '0';
    if (f.hash && base == 8 && value) digits[n++] = '0';
    /* The least number of characters counts the sign and the 0x. */
    int32_t least = f.precision >= 0 ? f.precision : f.zero && !f.left ? f.width : 0;
    if (least > 500) least = 500;
    while (len + n < least) text[len++] = '0';
    while (n > 0) text[len++] = digits[--n];
    f.zero = 0;
    return field(&f, text, (uint32_t)len);
}

static uint32_t next_argument; /* the first four words are in a0-a3, the others on the stack */
static uint32_t argument(void)
{
    uint32_t n = next_argument++;
    return n < 4 ? R.r[4 + n] : psx_r32(R.r[29] + n * 4);
}

static uint32_t a_printf(void)
{
    uint32_t s = ARG0, count = 0, c;
    next_argument = 1;
    for (; s && (c = psx_r8(s)); s++) {
        Format f = {.precision = -1};
        if (c != '%') {
            put(c);
            continue;
        }
        for (;;) {
            c = psx_r8(++s);
            if (c == '-') f.left = 1;
            else if (c == '+') f.plus = 1;
            else if (c == ' ') f.space = 1;
            else if (c == '#') f.hash = 1;
            else if (c == '0') f.zero = 1;
            else if (c == 'h') f.half = 1;
            else if (c == 'l') f.half = 0;
            else if (c == 'L') continue;
            else if (c == '*') {
                f.width = (int32_t)argument();
                if (f.width < 0) f.left = 1, f.width = (int32_t)(0u - (uint32_t)f.width);
            } else if ((c >= '1' && c <= '9') || c == '.') {
                int32_t n = 0;
                int is_precision = c == '.';
                if (is_precision && psx_r8(s + 1) == '*') {
                    f.precision = (int32_t)argument(), s++;
                    if (f.precision < 0) f.precision = -1;
                    continue;
                }
                if (is_precision) s++;
                for (; digit(psx_r8(s)) < 10; s++) n = n < 100000 ? n * 10 + (int32_t)digit(psx_r8(s)) : n;
                s--;
                if (is_precision) f.precision = n;
                else f.width = n;
            } else break;
        }
        if (!c) break; /* the text ends within a format */
        if (f.width > 4096) f.width = 4096;
        switch (c) {
        case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': {
            uint32_t v = argument();
            count += print_number(f, f.half ? (uint32_t)(int16_t)v : v, c); /* also the unsigned ones, as on the console */
            break;
        }
        case 'D': case 'U': case 'O': case 'p': count += print_number(f, argument(), c); break;
        case 'c': {
            char one = (char)argument();
            count += field(&f, &one, 1);
            break;
        }
        case 's': {
            uint32_t text = argument(), len = 0;
            char buffer[1024] = "(null)";
            if (text) copy_string(buffer, text, sizeof buffer);
            while (buffer[len] && (f.precision < 0 || len < (uint32_t)f.precision)) len++;
            count += field(&f, buffer, len);
            break;
        }
        case 'n':
            if (f.half) psx_w16(argument(), count);
            else psx_w32(argument(), count);
            break;
        default: put(c), count++;
        }
    }
    flush_out();
    return count;
}

const KernelFn string_functions[0x40] = {
    [0x0A] = a_todigit, [0x0C] = a_strtoul, a_strtol, a_abs, a_abs, a_atoi, a_atoi, a_atob,
    [0x15] = a_strcat, a_strncat, a_strcmp, a_strncmp, a_strcpy, a_strncpy, a_strlen, a_strchr, a_strrchr, a_strchr, a_strrchr,
    [0x20] = a_strpbrk, a_strspn, a_strcspn, a_strtok, a_strstr, a_toupper, a_tolower, a_bcopy, a_bzero, a_memcmp,
    [0x2A] = a_memcpy, a_memset, a_memmove, a_memcmp, a_memchr, a_rand, a_srand,
    [0x33] = a_malloc, a_free, a_lsearch, [0x37] = a_calloc, a_realloc, a_init_heap,
    [0x3C] = a_putchar, [0x3E] = a_puts, a_printf,
};
