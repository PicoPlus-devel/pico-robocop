/*
 * Loading a set: the ROM files into their regions, then the parts the
 * machine runs from, after MAME's dataeast/dec0.cpp (license BSD-3-Clause,
 * Bryan McPhail): its ROM layouts and gfx_dec0 / gfx_dec0_spr.
 *
 *   - The 68000's program: a byte from each of two files in turn
 *     (ROM_LOAD16_BYTE), made 16-bit words in the host's byte order.
 *   - The text layer's tiles (charlayout): 8x8, four bit planes, each a
 *     quarter of the region, a byte per row, the leftmost pixel in bit 7;
 *     pen bit 3 in the first quarter, 2 in the third, 1 in the second, 0 in
 *     the fourth.
 *   - The playfields' tiles and the sprites (tilelayout): 16x16, four bit
 *     planes, each a quarter of the region; a tile is 32 bytes of a plane:
 *     bytes 16-31 the left 8 pixels of its 16 rows, bytes 0-15 the right 8;
 *     pen bit 3 in the second quarter, 2 in the fourth, 1 in the first, 0 in
 *     the third.
 * The core keeps a row of 8 pixels as 32 bits, 4 bits a pixel, the leftmost
 * in the low nibble: an 8x8 tile is 8 such words, a 16x16 tile 16 rows of
 * two (left, right).
 */
#include "rc_internal.h"

#include <stdlib.h>

typedef struct
{
    const rc_set_info_t *s;
    uint8_t *region[RC_R_COUNT];
    uint32_t size[RC_R_COUNT];
    int failed;
} load_ctx_t;

static uint8_t *dest(void *arg, int i)
{
    load_ctx_t *c = (load_ctx_t *)arg;
    const rc_romfile_t *f = &c->s->files[i];
    if (!c->region[f->region])
        return NULL;
    if (f->cont || f->offset + f->size > c->size[f->region])
    {
        c->failed = 1; /* a table error: the file does not fit the region */
        return NULL;
    }
    return c->region[f->region] + f->offset;
}

/* even and odd bytes, n of each, into n words */
static void join_words(uint16_t *out, const uint8_t *even, const uint8_t *odd, uint32_t n)
{
    for (uint32_t k = 0; k < n; k++)
        out[k] = (uint16_t)((even[k] << 8) | odd[k]);
}

/* 8 pixels of four planes (p3 the pen's bit 3), the leftmost in bit 7 of
 * each, to a word of nibbles, the leftmost in the low one */
static uint32_t row8(uint8_t p3, uint8_t p2, uint8_t p1, uint8_t p0)
{
    uint32_t w = 0;
    for (int x = 0; x < 8; x++)
    {
        const int b = 7 - x;
        const uint32_t pen = (uint32_t)(((p3 >> b) & 1) << 3 | ((p2 >> b) & 1) << 2 | ((p1 >> b) & 1) << 1 |
                                        ((p0 >> b) & 1));
        w |= pen << (4 * x);
    }
    return w;
}

/* charlayout: planes {0, 2, 1, 3} quarters for pen bits 3..0 */
static void convert_chars(const uint8_t *raw, uint32_t size, uint32_t *out)
{
    const uint32_t q = size / 4, n = q / 8;
    for (uint32_t t = 0; t < n; t++)
        for (int y = 0; y < 8; y++)
        {
            const uint32_t o = t * 8 + (uint32_t)y;
            *out++ = row8(raw[o], raw[2 * q + o], raw[q + o], raw[3 * q + o]);
        }
}

/* tilelayout: planes {1, 3, 0, 2} quarters for pen bits 3..0 */
static void convert_tiles16(const uint8_t *raw, uint32_t size, uint32_t *out)
{
    const uint32_t q = size / 4, n = q / 32;
    for (uint32_t t = 0; t < n; t++)
        for (int y = 0; y < 16; y++)
        {
            const uint32_t l = t * 32 + 16 + (uint32_t)y, r = t * 32 + (uint32_t)y;
            *out++ = row8(raw[q + l], raw[3 * q + l], raw[l], raw[2 * q + l]);
            *out++ = row8(raw[q + r], raw[3 * q + r], raw[r], raw[2 * q + r]);
        }
}

rc_files_t rc_load(rc_set_id_t set, int v, const rc_io_t *io, const char *dir, void *(*alloc)(uint32_t),
                   void (*free_fn)(void *), const uint8_t **parts, uint32_t *part_sizes)
{
    const rc_set_info_t *s = &rc_sets[set];
    load_ctx_t c;
    memset(&c, 0, sizeof(c));
    c.s = s;
    for (int r = 0; r < RC_R_COUNT; r++)
        c.size[r] = s->region_size[r];

    uint8_t *out[RC_P_COUNT];
    uint32_t out_size[RC_P_COUNT];
    uint8_t *raw[RC_R_COUNT];
    memset(raw, 0, sizeof(raw));
    for (int p = 0; p < RC_P_COUNT; p++)
    {
        out[p] = NULL;
        parts[p] = NULL;
        part_sizes[p] = 0;
    }
    const uint32_t main_half = s->region_size[RC_R_MAIN_EVEN];
    out_size[RC_P_MAIN] = 2 * main_half;
    out_size[RC_P_SOUND] = s->region_size[RC_R_SOUND];
    out_size[RC_P_SUB] = s->region_size[RC_R_SUB];
    out_size[RC_P_CHARS] = s->region_size[RC_R_CHARS];
    out_size[RC_P_TILES1] = s->region_size[RC_R_TILES1];
    out_size[RC_P_TILES2] = s->region_size[RC_R_TILES2];
    out_size[RC_P_SPRITES] = s->region_size[RC_R_SPRITES];
    out_size[RC_P_OKI] = s->region_size[RC_R_OKI];
    for (int p = 0; p < RC_P_COUNT; p++)
    {
        out[p] = (uint8_t *)alloc(out_size[p]);
        if (!out[p])
            goto fail;
        memset(out[p], 0, out_size[p]);
    }
    /* the regions loaded in place, and those converted after */
    c.region[RC_R_SOUND] = out[RC_P_SOUND];
    c.region[RC_R_SUB] = out[RC_P_SUB];
    c.region[RC_R_OKI] = out[RC_P_OKI];
    c.region[RC_R_MAIN_EVEN] = out[RC_P_MAIN] + main_half; /* joined downwards, in place */
    static const uint8_t own[] = {RC_R_MAIN_ODD, RC_R_CHARS, RC_R_TILES1, RC_R_TILES2, RC_R_SPRITES};
    for (unsigned k = 0; k < sizeof(own); k++)
    {
        const int r = own[k];
        raw[r] = (uint8_t *)alloc(s->region_size[r]);
        if (!raw[r])
            goto fail;
        memset(raw[r], 0, s->region_size[r]);
        c.region[r] = raw[r];
    }

    const rc_files_t want = rc_variant_files(set, v);
    rc_files_t got = rc_load_files(set, want, io, dir, dest, &c);
    if (c.failed)
        goto fail;
    if (got != want)
        goto out;

    join_words((uint16_t *)out[RC_P_MAIN], c.region[RC_R_MAIN_EVEN], raw[RC_R_MAIN_ODD], main_half);
    convert_chars(raw[RC_R_CHARS], s->region_size[RC_R_CHARS], (uint32_t *)out[RC_P_CHARS]);
    convert_tiles16(raw[RC_R_TILES1], s->region_size[RC_R_TILES1], (uint32_t *)out[RC_P_TILES1]);
    convert_tiles16(raw[RC_R_TILES2], s->region_size[RC_R_TILES2], (uint32_t *)out[RC_P_TILES2]);
    convert_tiles16(raw[RC_R_SPRITES], s->region_size[RC_R_SPRITES], (uint32_t *)out[RC_P_SPRITES]);

    for (int r = 0; r < RC_R_COUNT; r++)
        if (raw[r])
        {
            free_fn(raw[r]);
            raw[r] = NULL;
        }
    for (int p = 0; p < RC_P_COUNT; p++)
    {
        parts[p] = out[p];
        part_sizes[p] = out_size[p];
    }
    return got;

fail:
    got = 0;
out:
    for (int r = 0; r < RC_R_COUNT; r++)
        if (raw[r])
            free_fn(raw[r]);
    for (int p = 0; p < RC_P_COUNT; p++)
        if (out[p])
            free_fn(out[p]);
    return got;
}

/* ---------------------------------------------------------------------------
 * A window of a part at a time (the flash store, pico_shared's
 * flashstore_core.h), the same bytes as rc_load's: the regions are zero where
 * no file is; the program's word k is (even[k] << 8) | odd[k]; a row of 8
 * pixels of the graphics comes from the byte at the same place of each
 * quarter of its region (the four bit planes): the four slices go after the
 * window, in order, for convert_chars / convert_tiles16.
 * ------------------------------------------------------------------------ */
void rc_part_sizes(rc_set_id_t set, int v, uint32_t *sizes)
{
    (void)v;
    const rc_set_info_t *s = &rc_sets[set];
    for (int p = 0; p < RC_P_COUNT; p++)
        sizes[p] = 0;
    sizes[RC_P_MAIN] = 2 * s->region_size[RC_R_MAIN_EVEN];
    sizes[RC_P_SOUND] = s->region_size[RC_R_SOUND];
    sizes[RC_P_SUB] = s->region_size[RC_R_SUB];
    sizes[RC_P_CHARS] = s->region_size[RC_R_CHARS];
    sizes[RC_P_TILES1] = s->region_size[RC_R_TILES1];
    sizes[RC_P_TILES2] = s->region_size[RC_R_TILES2];
    sizes[RC_P_SPRITES] = s->region_size[RC_R_SPRITES];
    sizes[RC_P_OKI] = s->region_size[RC_R_OKI];
}

typedef struct
{
    const rc_set_info_t *s;
    rc_files_t want;
} files_ctx_t;

/* file i: its region (the key), in one run from its offset (no file of these
 * sets is loaded in two halves) */
static int file_runs(void *ctx, int i, uint32_t *size, uint32_t *crc, fs_run_t *runs)
{
    const files_ctx_t *c = (const files_ctx_t *)ctx;
    if (!(c->want >> i & 1))
        return 0;
    const rc_romfile_t *f = &c->s->files[i];
    *size = f->size;
    *crc = f->crc;
    runs[0] = (fs_run_t){f->region, 0, f->size, f->offset};
    return 1;
}

int rc_load_window(rc_set_id_t set, int v, const fs_reader_t *rd, const fs_locs_t *locs, fs_stream_t *st,
                   const uint8_t *extra, int part, uint32_t ofs, uint32_t size, uint8_t *buf)
{
    (void)extra;
    const rc_set_info_t *s = &rc_sets[set];
    uint32_t sizes[RC_P_COUNT];
    rc_part_sizes(set, v, sizes);
    if (part < 0 || part >= RC_P_COUNT || !size || ofs + size > sizes[part])
        return 0;
    fs_window_t w;
    memset(&w, 0, sizeof(w));
    uint8_t *raw = NULL;
    int tiles16 = 0;
    switch (part)
    {
    case RC_P_MAIN:
        if ((ofs | size) & 1)
            return 0;
        memset(buf, 0, size);
        w.want[0] = (fs_want_t){RC_R_MAIN_EVEN, ofs / 2, (ofs + size) / 2, buf + 1, 2, 0};
        w.want[1] = (fs_want_t){RC_R_MAIN_ODD, ofs / 2, (ofs + size) / 2, buf, 2, 0};
        w.nwant = 2;
        break;
    case RC_P_SOUND:
    case RC_P_SUB:
    case RC_P_OKI:
    {
        const int r = part == RC_P_SOUND ? RC_R_SOUND : part == RC_P_SUB ? RC_R_SUB : RC_R_OKI;
        memset(buf, 0, size);
        w.want[0] = (fs_want_t){r, ofs, ofs + size, buf, 1, 0};
        w.nwant = 1;
        break;
    }
    case RC_P_CHARS:
    case RC_P_TILES1:
    case RC_P_TILES2:
    case RC_P_SPRITES:
    {
        const int r = part == RC_P_CHARS     ? RC_R_CHARS
                      : part == RC_P_TILES1  ? RC_R_TILES1
                      : part == RC_P_TILES2  ? RC_R_TILES2
                                             : RC_R_SPRITES;
        tiles16 = part != RC_P_CHARS;
        if ((ofs | size) & (tiles16 ? 127 : 31))
            return 0;
        const uint32_t q = s->region_size[r] / 4, n = size / 4;
        raw = buf + size;
        memset(raw, 0, size);
        for (int k = 0; k < 4; k++)
            w.want[k] = (fs_want_t){r, k * q + ofs / 4, k * q + ofs / 4 + n, raw + k * n, 1, 0};
        w.nwant = 4;
        break;
    }
    default:
        return 0;
    }
    files_ctx_t c = {s, rc_variant_files(set, v)};
    w.file = file_runs;
    w.ctx = &c;
    w.nfiles = s->nfiles;
    if (!fs_window_fill(&w, rd, locs, st))
        return 0;
    if (raw && tiles16)
        convert_tiles16(raw, size, (uint32_t *)buf);
    else if (raw)
        convert_chars(raw, size, (uint32_t *)buf);
    return 1;
}
