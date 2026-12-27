/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The memory cards: single sectors with their events (A0:AB-AF, B0:4D-50, 5C) and the files of "bu00:" and "bu10:".
 * Works on the card's image and finishes every operation within the call. */
#include "internal.h"

enum {
    SYNC_DELIVERS_EVENTS = 0,  /* also a read or write that waits for its end delivers the events of the others */
    ASYNC_READ_STAYS_SHORT = 1 /* the console's fault: the position after an asynchronous read is one sector less */
};

#define LOW_LEVEL 0xF0000011u  /* event classes */
#define HIGH_LEVEL 0xF4000001u
enum { DONE = 4, NO_CARD = 0x100, NEW_CARD = 0x2000, BROKEN = 0x8000 }; /* event specs */
enum { SECTOR = 128, SECTORS = 1024, BLOCK = 0x2000, FILES = 15, SPARE = 20, NAME = 20 };
enum { FIRST = 0x51, MIDDLE, LAST, NEVER_USED = 0xA0, DELETED = 0x50 /* added to the state of a used block */ };

typedef struct Card {
    uint8_t *image;
    bios_card_flush_fn flush;
    uint8_t is_new;  /* the card's own flag, cleared by a write to it */
    uint8_t loaded;  /* the kernel has read the directory: an asynchronous open needs that */
    uint8_t status;  /* B0:5C */
} Card;
static Card cards[2];
static uint32_t ignore_new, automatic_format, last_port, find_deleted, delivered;
static struct { char pattern[NAME + 1]; uint32_t port; int next; } search;

void cards_init(void)
{
    ignore_new = automatic_format = last_port = find_deleted = delivered = 0;
    memset(&search, 0, sizeof search);
    for (int i = 0; i < 2; i++) cards[i].loaded = 0, cards[i].status = 1;
}

void bios_card_attach(int port, uint8_t *image128k, bios_card_flush_fn flush)
{
    if (port < 0 || port > 1) return;
    Card empty = {.image = image128k, .flush = flush, .is_new = 1, .status = 1};
    cards[port] = empty;
}

/* Ports are 00h and 10h; the others belong to a multitap, which has no cards here. */
static Card *card_at(uint32_t port) { return (port & ~0x10u) || !cards[port >> 4].image ? NULL : &cards[port >> 4]; }

/* ---- sectors ---- */

static uint8_t *sector_at(Card *c, uint32_t n) { return c->image + n * SECTOR; }
static uint32_t word(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void set_word(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> i * 8);
}

static uint8_t checksum(const uint8_t *p)
{
    uint8_t sum = 0;
    for (int i = 0; i < SECTOR - 1; i++) sum ^= p[i];
    return sum;
}

static void written(Card *c, uint32_t n)
{
    c->is_new = 0;
    if (c->flush) c->flush((int)(c - cards), n * SECTOR, SECTOR);
}
static void sign(Card *c, uint32_t n) /* a sector of the directory was changed */
{
    sector_at(c, n)[SECTOR - 1] = checksum(sector_at(c, n));
    written(c, n);
}

static int formatted(Card *c) { return c->image[0] == 'M' && c->image[1] == 'C' && c->image[SECTOR - 1] == checksum(c->image); }

static void format(Card *c)
{
    for (uint32_t n = 0; n < 1 + FILES + SPARE; n++) {
        uint8_t *p = sector_at(c, n);
        memset(p, 0, SECTOR);
        if (n == 0) p[0] = 'M', p[1] = 'C';
        else if (n <= FILES) p[0] = NEVER_USED, p[8] = p[9] = 0xFF;
        else set_word(p, 0xFFFFFFFFu), p[8] = p[9] = 0xFF;
        sign(c, n);
    }
}

/* ---- single sectors and the state of the card; the answer comes as an event ---- */

static void deliver(uint32_t class, uint32_t spec)
{
    delivered = 1;
    deliver_event(class, spec);
}

/* The events last for a frame on a console. These may come shortly before a vertical blank, so the first one passes. */
void cards_vblank(void)
{
    static const uint16_t specs[] = {DONE, NO_CARD, 0x200, NEW_CARD, BROKEN};
    if (!delivered)
        for (int i = 0; i < 5; i++) undeliver_event(LOW_LEVEL, specs[i]);
    delivered = 0;
}

static uint32_t state(uint32_t port) { return !card_at(port) ? NO_CARD : card_at(port)->is_new ? NEW_CARD : DONE; }

static uint32_t finish(uint32_t port, uint32_t spec)
{
    last_port = port;
    cards[port >> 4 & 1].status = spec == DONE ? 1 : spec == NO_CARD ? 0x11 : 0x21;
    deliver(LOW_LEVEL, spec);
    return 1;
}

uint32_t card_info_low(void) { return finish(ARG0, state(ARG0)); }
uint32_t card_info(void)
{
    uint32_t spec = state(ARG0);
    finish(ARG0, spec);
    return deliver(HIGH_LEVEL, spec), 1;
}

static uint32_t move_sector(uint32_t port, uint32_t n, uint32_t address, int write)
{
    uint32_t spec = state(port);
    Card *c = card_at(port);
    if (n > SECTORS) return 0; /* 400h passes, and the card refuses it */
    if (spec == NEW_CARD && ignore_new) spec = DONE;
    ignore_new = 0;
    if (spec == DONE && n == SECTORS) spec = BROKEN;
    if (spec == DONE) {
        uint8_t *p = sector_at(c, n);
        for (uint32_t i = 0; i < SECTOR; i++) {
            if (write) p[i] = (uint8_t)psx_r8(address + i);
            else psx_w8(address + i, p[i]);
        }
        if (write) written(c, n);
    }
    return finish(port, spec);
}
uint32_t card_write_sector(void) { return move_sector(ARG0, ARG1, ARG2, 1); }
uint32_t card_read_sector(void) { return move_sector(ARG0, ARG1, ARG2, 0); }
uint32_t card_new(void) { return ignore_new = 1; }
uint32_t card_status(void) { return cards[ARG0 & 1].status; }
uint32_t card_channel(void) { return last_port; }

static void test_write(Card *c) /* a dummy write, which ends the "new card" state */
{
    memcpy(sector_at(c, 63), c->image, SECTOR);
    written(c, 63);
}

uint32_t card_write_test(void)
{
    uint32_t port = ARG0;
    Card *c = card_at(port);
    if (c) test_write(c);
    finish(port, state(port));
    return deliver(HIGH_LEVEL, state(port)), 1;
}

uint32_t card_load(void) /* the directory; a new card is no error here and stays new */
{
    Card *c = card_at(ARG0);
    uint32_t spec = !c ? NO_CARD : formatted(c) ? DONE : NEW_CARD;
    if (c) c->loaded = spec == DONE;
    last_port = ARG0;
    return deliver(HIGH_LEVEL, spec), 1;
}

uint32_t card_auto(void)
{
    uint32_t old = automatic_format;
    automatic_format = ARG0;
    return old;
}
uint32_t card_set_find_mode(void) { return find_deleted = ARG0, 0; }
uint32_t card_get_find_mode(void) { return find_deleted; }

/* What every function that waits does first: looks at sector 0, and reads the directory of a new card. */
static Card *mount(uint32_t port)
{
    Card *c = card_at(port);
    if (!c) return NULL;
    if (!formatted(c)) {
        c->loaded = 0;
        if (!automatic_format) return NULL;
        format(c);
    }
    if (c->is_new || !c->loaded) test_write(c);
    c->loaded = 1;
    return c;
}

uint32_t card_bu_init(void)
{
    automatic_format = 0;
    for (uint32_t port = 0; port <= 0x10; port += 0x10)
        if (mount(port)) test_write(card_at(port));
    return 1;
}

/* ---- the directory: block 1-15 has its entry in the sector of that number. An entry with a wrong checksum counts
 * neither as a file nor as free. ---- */

static uint32_t block_state(Card *c, uint32_t b)
{
    const uint8_t *p = sector_at(c, b);
    return p[SECTOR - 1] == checksum(p) ? word(p) : 0;
}
static int is_free(uint32_t s) { return s >= NEVER_USED && s <= LAST + DELETED; }

static uint32_t next_block(Card *c, uint32_t b) /* 0 at the end */
{
    uint32_t n = sector_at(c, b)[8] | (uint32_t)sector_at(c, b)[9] << 8;
    return n < FILES ? n + 1 : 0;
}

/* The blocks of the file that begins with b, as far as the chain is whole; deleted: 50h for a deleted file. */
static int chain(Card *c, uint32_t b, uint32_t deleted, uint8_t list[FILES])
{
    int n = 0;
    for (; b && n < FILES; b = next_block(c, b)) {
        uint32_t s = block_state(c, b) - deleted;
        if (n ? s != MIDDLE && s != LAST : s != FIRST) break;
        list[n++] = (uint8_t)b;
        if (s == LAST) break;
    }
    return n;
}

static int matches(const uint8_t *name, const char *pattern)
{
    for (int i = 0; i < NAME; i++) {
        if (pattern[i] == '?') {
            if (!name[i]) return 1; /* the rest of the pattern is not looked at, as on the console */
        } else if ((char)name[i] != pattern[i]) return 0;
        else if (!name[i]) return 1;
    }
    return 1;
}

static uint32_t find(Card *c, const char *pattern, uint32_t from, uint32_t wanted)
{
    for (uint32_t b = from; b <= FILES; b++)
        if (block_state(c, b) == wanted && matches(sector_at(c, b) + 10, pattern)) return b;
    return 0;
}

/* ---- the device's functions: file control block in a0, 0 for success ---- */

static uint32_t result(uint32_t fcb, uint32_t error) { return psx_w32(fcb + F_ERROR, error), error != 0; }
uint32_t card_clear_error(void) { return result(ARG0, 0); }

static uint32_t create(Card *c, const char *name, uint32_t blocks)
{
    uint8_t list[FILES];
    uint32_t n = 0, want = blocks ? blocks : 1;
    if (find(c, name, 1, FIRST)) return E_EXISTS;
    for (uint32_t b = 1; b <= FILES && n < want; b++)
        if (is_free(block_state(c, b))) list[n++] = (uint8_t)b;
    if (n < want) return E_FULL;
    for (uint32_t i = 0; i < n; i++) { /* the others keep the name and size of a deleted file, as on the console */
        uint8_t *p = sector_at(c, list[i]);
        uint32_t next = i + 1 < n ? list[i + 1] - 1u : 0xFFFF;
        set_word(p, i == 0 ? FIRST : i + 1 < n ? MIDDLE : LAST);
        p[8] = (uint8_t)next, p[9] = (uint8_t)(next >> 8);
        if (i == 0) {
            set_word(p + 4, blocks * BLOCK);
            memset(p + 10, 0, NAME + 1);
            memcpy(p + 10, name, strlen(name));
        }
        sign(c, list[i]);
    }
    return 0;
}

uint32_t card_open(void)
{
    char name[NAME + 2];
    uint32_t fcb = ARG0, mode = ARG2, port = psx_r32(fcb + F_PORT), b;
    Card *c;
    copy_string(name, ARG1, sizeof name);
    if (mode & CREATE) name[NAME] = 0; /* cut; a name that is too long opens nothing */
    if (mode & ASYNC) { /* only looks at what is loaded */
        c = card_at(port);
        if (!c || !c->loaded) return result(fcb, mode & CREATE ? E_FULL : E_NOT_FOUND);
    } else if (!(c = mount(port))) return result(fcb, E_IO);
    find_deleted = 0;
    if (mode & CREATE) {
        uint32_t error = create(c, name, mode >> 16);
        if (error) return result(fcb, error);
    }
    b = strlen(name) <= NAME ? find(c, name, 1, FIRST) : 0;
    if (!b) return result(fcb, E_NOT_FOUND);
    search.next = (int)b + 1; /* opening moves a search, as on the console */
    psx_w32(fcb + F_SIZE, word(sector_at(c, b) + 4));
    psx_w32(fcb + F_START, b);
    return result(fcb, 0);
}

static uint32_t broken_to_spare(Card *c, uint32_t n) /* the place of a sector that the card lists as broken */
{
    for (uint32_t i = 0; i < SPARE; i++)
        if (word(sector_at(c, 16 + i)) == n && sector_at(c, 16 + i)[SECTOR - 1] == checksum(sector_at(c, 16 + i))) return 36 + i;
    return n;
}

static uint32_t transfer(int write)
{
    uint32_t fcb = ARG0, address = ARG1, length = ARG2, port = psx_r32(fcb + F_PORT), spec = state(port);
    uint32_t at = psx_r32(fcb + F_POSITION), size = psx_r32(fcb + F_SIZE), count = length / SECTOR, done = 0;
    int async = (psx_r32(fcb + F_STATUS) & ASYNC) != 0, blocks;
    uint8_t list[FILES];
    Card *c = card_at(port);
    if (at % SECTOR || at >= size) return result(fcb, E_ALIGNMENT), FAILED;
    psx_w32(fcb + F_ERROR, 0);
    if (spec == DONE) {
        blocks = chain(c, psx_r32(fcb + F_START), 0, list);
        /* What lies behind the end of the file is left out; a console writes there over the directory. */
        for (; done < count && at + done * SECTOR < size; done++) {
            uint32_t place = at + done * SECTOR;
            if (place / BLOCK >= (uint32_t)blocks) {
                spec = BROKEN;
                break;
            }
            uint32_t n = broken_to_spare(c, list[place / BLOCK] * 64u + place % BLOCK / SECTOR);
            uint8_t *p = sector_at(c, n);
            for (uint32_t i = 0; i < SECTOR; i++) {
                if (write) p[i] = (uint8_t)psx_r8(address + done * SECTOR + i);
                else psx_w8(address + done * SECTOR + i, p[i]);
            }
            if (write) written(c, n);
        }
    }
    if (spec == DONE)
        psx_w32(fcb + F_POSITION, at + (count - (async && !write && ASYNC_READ_STAYS_SHORT && count ? 1 : 0)) * SECTOR);
    else if (spec == BROKEN) psx_w32(fcb + F_ERROR, async ? E_IO : 0);
    if (async || SYNC_DELIVERS_EVENTS) {
        finish(port, spec);
        deliver(HIGH_LEVEL, spec);
        if (spec == DONE) deliver_event(psx_r32(fcb + F_NUMBER), DONE);
    }
    if (async) return 0;
    if (spec != DONE) return spec == NO_CARD ? (uint32_t)-2 : spec == NEW_CARD ? (uint32_t)-3 : FAILED;
    return length % SECTOR ? 0 : length;
}
uint32_t card_read(void) { return transfer(0); }
uint32_t card_write(void) { return transfer(1); }

/* erase and undelete: only the states change */
static uint32_t change_states(uint32_t from, uint32_t to)
{
    char name[NAME + 1];
    uint8_t list[FILES];
    uint32_t fcb = ARG0, b;
    int n;
    Card *c;
    copy_string(name, ARG1, sizeof name);
    if (!(c = mount(psx_r32(fcb + F_PORT)))) return result(fcb, E_IO);
    find_deleted = 0;
    if (!(b = find(c, name, 1, FIRST + from))) return result(fcb, E_NOT_FOUND);
    if (from) {
        memcpy(name, sector_at(c, b) + 10, NAME), name[NAME] = 0;
        if (find(c, name, 1, FIRST)) return result(fcb, E_EXISTS);
    }
    n = chain(c, b, from, list);
    if (from && (uint32_t)n * BLOCK < word(sector_at(c, b) + 4)) return result(fcb, E_NOT_FOUND); /* a block is in use again */
    for (int i = 0; i < n; i++) {
        uint8_t *p = sector_at(c, list[i]);
        set_word(p, word(p) - from + to);
        sign(c, list[i]);
    }
    return result(fcb, 0);
}
uint32_t card_erase(void) { return change_states(0, DELETED); }
uint32_t card_undelete(void) { return change_states(DELETED, 0); }

uint32_t card_format(void) /* reports success without a card, too, as on the console */
{
    Card *c = card_at(psx_r32(ARG0 + F_PORT));
    if (c) format(c), c->loaded = 1;
    return result(ARG0, 0);
}

uint32_t card_rename(void)
{
    char name[NAME + 1], new_name[NAME + 1];
    uint32_t fcb = ARG0, b;
    Card *c;
    copy_string(name, ARG1, sizeof name), copy_string(new_name, ARG3, sizeof new_name);
    if (!(c = mount(psx_r32(fcb + F_PORT)))) return result(fcb, E_IO);
    find_deleted = 0;
    if (!(b = find(c, name, 1, FIRST))) return result(fcb, E_NOT_FOUND);
    if (find(c, new_name, 1, FIRST)) return result(fcb, E_EXISTS);
    memcpy(sector_at(c, b) + 10, new_name, strlen(new_name) + 1); /* the rest of the old name stays behind the 0 */
    sign(c, b);
    return result(fcb, 0);
}

/* ---- the search ---- */

static uint32_t search_on(uint32_t fcb, uint32_t entry)
{
    Card *c = card_at(search.port);
    uint32_t wanted = find_deleted ? FIRST + DELETED : FIRST, b = c ? find(c, search.pattern, (uint32_t)search.next, wanted) : 0;
    if (!b) return result(fcb, E_NOT_FOUND), 0;
    const uint8_t *p = sector_at(c, b);
    search.next = (int)b + 1;
    /* The attribute first: the 0 behind a name of 20 characters goes over it, as on the console. */
    psx_w32(entry + 0x14, find_deleted ? 0xA0 : 0x50);
    for (uint32_t i = 0; i <= NAME; i++) {
        uint32_t ch = i < NAME ? p[10 + i] : 0;
        psx_w8(entry + i, ch);
        if (!ch) break;
    }
    psx_w32(entry + 0x18, word(p + 4));
    psx_w32(entry + 0x20, b * 64);
    psx_w32(fcb + F_ERROR, 0);
    return entry;
}

uint32_t card_first(void)
{
    uint32_t fcb = ARG0, entry = ARG2, port = psx_r32(fcb + F_PORT);
    size_t n;
    copy_string(search.pattern, ARG1, sizeof search.pattern);
    if (!search.pattern[0]) strcpy(search.pattern, "*");
    n = strcspn(search.pattern, "*");
    if (search.pattern[n]) memset(search.pattern + n, '?', NAME - n), search.pattern[NAME] = 0;
    search.port = port, search.next = 1;
    if (!mount(port)) {
        search.next = FILES + 1;
        return result(fcb, E_IO), 0;
    }
    return search_on(fcb, entry);
}
uint32_t card_next(void) { return search_on(ARG0, ARG1); }
