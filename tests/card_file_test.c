/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A memory card that cannot be written completely must leave the one on the disk as it was (runtime/hw/beetle_env.c). */
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct RFILE RFILE;
RFILE *filestream_open(const char *path, unsigned mode, unsigned hints);
int64_t filestream_write(RFILE *s, const void *data, int64_t len);
int filestream_close(RFILE *s);
bool card_file_failed(void);

static char card[1 << 17], back[(1 << 17) + 1];
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static void save(const char *path, char fill)
{
    memset(card, fill, sizeof card);
    RFILE *f = filestream_open(path, 2 /* write */, 0);
    if (!f) return;
    filestream_write(f, card, sizeof card);
    filestream_close(f);
}
static size_t load(const char *path)
{
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(back, 1, sizeof back, f) : 0;
    if (f) fclose(f);
    return n;
}
int main(void)
{
    char dir[] = "/tmp/nfsc-card.XXXXXX", path[64], part[64];
    struct stat st;
    CHECK(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/memcard0.mcr", dir);
    snprintf(part, sizeof part, "%s.new", path);
    save(path, 'a');
    CHECK(!card_file_failed() && load(path) == sizeof card && back[0] == 'a');
    save(path, 'b');
    CHECK(!card_file_failed() && load(path) == sizeof card && back[0] == 'b');
    signal(SIGXFSZ, SIG_IGN);
    struct rlimit r, low;
    getrlimit(RLIMIT_FSIZE, &r);
    low = r; low.rlim_cur = 5000;                       /* as a full disk: the write stops half way */
    setrlimit(RLIMIT_FSIZE, &low);
    save(path, 'c');
    setrlimit(RLIMIT_FSIZE, &r);
    CHECK(card_file_failed());
    CHECK(load(path) == sizeof card && back[0] == 'b' && back[sizeof card - 1] == 'b');
    CHECK(stat(part, &st) != 0);
    save(path, 'd');
    CHECK(!card_file_failed() && load(path) == sizeof card && back[0] == 'd');
    unlink(path); rmdir(dir);
    puts("card file: ok");
    return 0;
}
