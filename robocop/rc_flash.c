/*
 * A set's version for the flash store (pico_shared's flashstore_core.h): its
 * parts, and how to build a window of each from the ROM files. The board's
 * main.cpp and the host harness use it alike.
 */
#include <stdio.h>
#include <string.h>

#include "rc.h"

#define LAYOUT 1 /* the parts' format (rc_load.c); a change invalidates every copy */

static void *rd_open(void *ctx, const char *path)
{
    const rc_io_t *io = (const rc_io_t *)ctx;
    return io->open(io->ctx, path);
}

static int rd_read_at(void *ctx, void *file, uint32_t ofs, void *buf, uint32_t len)
{
    const rc_io_t *io = (const rc_io_t *)ctx;
    return io->read_at(io->ctx, file, ofs, buf, len);
}

static void rd_close(void *ctx, void *file)
{
    const rc_io_t *io = (const rc_io_t *)ctx;
    io->close(io->ctx, file);
}

/* the version's files found */
static int prepare(fs_set_t *s)
{
    const rc_flash_ctx_t *c = (const rc_flash_ctx_t *)s->ctx;
    const rc_files_t want = rc_variant_files(c->set, c->variant);
    return rc_locate(c->set, want, c->io, c->dir, s->work->locs) == want;
}

static int window(fs_set_t *s, int p, uint32_t ofs, uint32_t size, uint8_t *buf)
{
    const rc_flash_ctx_t *c = (const rc_flash_ctx_t *)s->ctx;
    return rc_load_window(c->set, c->variant, &c->rd, s->work->locs, &s->work->stream, s->work->extra, p, ofs, size,
                          buf);
}

void rc_flash_set(fs_set_t *s, rc_flash_ctx_t *ctx, rc_set_id_t set, int v, const rc_io_t *io,
                   const char *dir)
{
    const rc_set_info_t *si = &rc_sets[set];
    memset(ctx, 0, sizeof(*ctx));
    ctx->set = set;
    ctx->variant = v;
    ctx->io = io;
    ctx->dir = dir;
    ctx->rd.ctx = (void *)io;
    ctx->rd.open = rd_open;
    ctx->rd.read_at = rd_read_at;
    ctx->rd.close = rd_close;

    memset(s, 0, sizeof(*s));
    snprintf(s->owner, sizeof(s->owner), "picoRoboCop %s %s", si->folder, si->variant_set[v]);
    s->layout = LAYOUT;
    const rc_files_t want = rc_variant_files(set, v);
    for (int i = 0; i < si->nfiles; i++)
        if (want >> i & 1)
            s->files_crc = fs_crc_add(s->files_crc, si->files[i].crc);
    s->nparts = RC_P_COUNT;
    rc_part_sizes(set, v, s->part_size);
    /* the graphics: the window, then its four planes' slices, as much again */
    s->part_buf_q8[RC_P_CHARS] = 512;
    s->part_buf_q8[RC_P_TILES1] = 512;
    s->part_buf_q8[RC_P_TILES2] = 512;
    s->part_buf_q8[RC_P_SPRITES] = 512;
    s->prepare = prepare;
    s->window = window;
    s->ctx = ctx;
}
