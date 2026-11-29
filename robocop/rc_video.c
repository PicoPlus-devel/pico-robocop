/*
 * RoboCop: the picture, after MAME's dataeast/dec0_v.cpp
 * (screen_update_robocop, robocop_colpri_cb), decbac06.cpp and decmxc06.cpp
 * (license BSD-3-Clause; Bryan McPhail, David Haywood).
 *
 * The three BAC06 playfields (MAME's custom_tilemap_draw): a map of 8x8 or
 * 16x16 tiles of 1024x256, 512x512 or 256x1024 pixels (the shape register),
 * scrolled; with row scroll each line (or group of 2^n lines) has its own X,
 * with column scroll each column of 8 pixels (or group of 2^n columns) its
 * own Y. A tile word: colour in the top 4 bits, the tile in the low 12.
 *
 * The MXC06 sprites (MAME's draw_sprites with a priority callback): 256
 * entries of 4 words; an entry 1, 2, 4 or 8 tiles of 16x16 high, and as many
 * entries as it is wide; drawn from the last to the first, so the first is
 * on top. A flashing sprite shows every other frame.
 *
 * The picture (screen_update_robocop): the back playfield opaque, the front
 * one over it, the sprites, the text layer on top. Bit 0 of the priority
 * register swaps the two playfields; with bit 1, the sprites whose colour
 * has bit 3 equal to bit 2 of the register go behind the front playfield.
 *
 * Colours: 1024, of 8 bits a component (MAME's xBGR_888): the text layer
 * 0-255, the sprites 256-511, the playfields 512-767 and 768-1023.
 *
 * How it is drawn: a row at a time, straight into the canvas as RGB555. A
 * playfield's row a tile at a time: the tile's word from VRAM, its row of
 * pixels (one or two words of nibbles from PSRAM), the tile's 16 colours;
 * the tiles that are wholly transparent are known from the start and passed
 * over. RoboCop scrolls its rows (the text layer, sometimes) but not its
 * columns, and lays its maps out by rows: column scroll and the column
 * layout go pixel by pixel instead (MAME's loop as it is). The sprites'
 * tiles are sorted into the bands of 16 rows once a frame. Where a sprite
 * goes behind the front playfield, that playfield's drawn pixels are noted
 * for its row.
 *
 * Not emulated: the flipped picture (the cocktail cabinet; its DIP switch is
 * not offered), and the BAC06's RAM bank (ctrl[2] bit 0, which RoboCop does
 * not use).
 *
 * MAME's screen starts at line 8: picture row r is MAME's line r + 8.
 */
#include "rc_internal.h"

/* the palette as RGB555 */
static uint16_t RC_RAM_DATA colours[1024];

/* the sprite tiles of this frame, in MAME's list order: drawn from the last
 * to the first */
typedef struct
{
    int16_t x, y; /* MAME's screen coordinates */
    uint16_t code;
    uint16_t colour; /* the first colour: 256 + 16 * colour */
    uint8_t flipx, flipy;
    uint8_t behind; /* hidden where the front playfield is drawn */
} sprite_tile_t;

/* RoboCop shows at most 87 tiles of sprites in a frame (attract mode and
 * play on the host harness); more than 512 are left out */
#define MAX_TILES 512
#define BANDS (RC_H / 16)

extern int rc_video_mask;
static sprite_tile_t RC_RAM_DATA tiles[MAX_TILES];
static int ntiles;
/* per band of 16 rows, the tiles that reach into it, in the order they are
 * drawn: band b's are band_tiles[band_start[b] .. band_start[b + 1]) */
static uint16_t RC_RAM_DATA band_tiles[2 * MAX_TILES];
static uint16_t band_start[BANDS + 1];
static uint8_t any_behind; /* a sprite of this frame goes behind */

/* the tiles that are wholly transparent, a bit each: the text layer's
 * (4096), the playfields' (2048, 1024), the sprites' (4096) */
static uint8_t RC_RAM_DATA empty_chars[4096 / 8], empty_tiles1[2048 / 8], empty_tiles2[1024 / 8],
    empty_sprites[4096 / 8];

/* a playfield as this frame draws it */
typedef struct
{
    const uint32_t *gfx;
    const uint8_t *empty;
    uint32_t code_mask;
    const uint16_t *vram;
    uint32_t vmask;
    uint16_t base;
    uint8_t big, shape, row_major, rowscroll, colscroll, rshift, cshift;
    uint32_t w, h, tsize;
    int scrollx, scrolly;
    const rc_bac06_t *pf;
    /* per row of the map (fast path only): a tile of it is not wholly
     * transparent; layer_row passes over a line of a row without one (the
     * text layer in play: the score and the power bar) */
    uint8_t row_used[128];
} layer_t;

static layer_t RC_RAM_DATA layers[3];

static int empty_bit(const uint8_t *bits, uint32_t i)
{
    return (bits[i >> 3] >> (i & 7)) & 1;
}

static void scan_empty(const uint32_t *gfx, uint32_t ntiles_, uint32_t words, uint8_t *bits)
{
    memset(bits, 0, ntiles_ / 8);
    if (!gfx)
        return;
    for (uint32_t t = 0; t < ntiles_; t++)
    {
        uint32_t any = 0;
        for (uint32_t k = 0; k < words; k++)
            any |= gfx[t * words + k];
        if (!any)
            bits[t >> 3] |= (uint8_t)(1 << (t & 7));
    }
}

void rc_video_init(void)
{
}

void rc_video_reset(void)
{
    ntiles = 0;
    /* the tiles that are empty, once per start of the machine */
    scan_empty((const uint32_t *)m.part[RC_P_CHARS], 4096, 8, empty_chars);
    scan_empty((const uint32_t *)m.part[RC_P_TILES1], 2048, 32, empty_tiles1);
    scan_empty((const uint32_t *)m.part[RC_P_TILES2], 1024, 32, empty_tiles2);
    scan_empty((const uint32_t *)m.part[RC_P_SPRITES], 4096, 32, empty_sprites);
}

static void rebuild_palette(void)
{
    for (int i = 0; i < 1024; i++)
    {
        const unsigned r = m.pal[i] & 0xff, g = m.pal[i] >> 8, b = m.pal_ext[i] & 0xff;
        colours[i] = (uint16_t)((r >> 3) << 10 | (g >> 3) << 5 | (b >> 3));
    }
    m.palette_dirty = 0;
    m.stats.palette_rebuilds++;
}

/* MAME's deco_mxc06_device::draw_sprites, collected */
static void collect_sprites(void)
{
    const uint16_t *spr = m.sprbuf;
    const int size = 0x400;
    sprite_tile_t *list = tiles;
    int n = 0;
    any_behind = 0;
    for (int offs = 0; offs < size;)
    {
        const uint16_t data0 = spr[offs];
        const uint16_t data2 = spr[offs + 2];
        const unsigned colour = data2 >> 12;
        int behind = 0;
        if (m.pri & 2)
        {
            const unsigned trans = (m.pri & 4) ? 0x08 : 0x00;
            if ((colour & 0x08) == trans)
                behind = 1;
        }
        const int flash = data2 & 0x800;
        const int flipx = (data0 & 0x2000) != 0;
        const int flipy = (data0 & 0x4000) != 0;
        const int h = 1 << ((data0 & 0x1800) >> 11);
        const int w = 1 << ((data0 & 0x0600) >> 9);
        int sx = data2 & 0x01ff, sy = data0 & 0x01ff;
        if (sx >= 256)
            sx -= 512;
        if (sy >= 256)
            sy -= 512;
        sx = 240 - sx;
        sy = 240 - sy;
        if (!(data0 & 0x8000))
        {
            offs += 4;
            continue;
        }
        for (int x = 0; x < w; x++)
        {
            if (offs < size)
            {
                unsigned code = spr[offs + 1] & 0x1fff;
                code &= ~(unsigned)(h - 1);
                int incy;
                if (flipy)
                    incy = -1;
                else
                {
                    code += (unsigned)(h - 1);
                    incy = 1;
                }
                if (!flash || (m.frame & 1))
                    for (int y = 0; y < h && n < MAX_TILES; y++)
                    {
                        sprite_tile_t *t = &list[n++];
                        t->code = (uint16_t)((code - (unsigned)(y * incy)) & 0xfff);
                        t->x = (int16_t)(sx - 16 * x);
                        t->y = (int16_t)(sy - 16 * y);
                        t->colour = (uint16_t)(256 + 16 * colour);
                        t->flipx = (uint8_t)flipx;
                        t->flipy = (uint8_t)flipy;
                        t->behind = (uint8_t)behind;
                        any_behind |= (uint8_t)behind;
                    }
            }
            offs += 4;
        }
    }
    ntiles = n;
    m.stats.sprites_drawn += (uint32_t)n;
    if ((uint32_t)n > m.stats.max_sprite_tiles)
        m.stats.max_sprite_tiles = (uint32_t)n;

    /* into the bands, in the order they are drawn (the last first), leaving
     * out the tiles that are empty or off the picture */
    uint16_t count[BANDS];
    memset(count, 0, sizeof(count));
    for (int k = n - 1; k >= 0; k--)
    {
        const sprite_tile_t *t = &tiles[k];
        const int r0 = t->y - 8, r1 = r0 + 15; /* picture rows */
        if (r1 < 0 || r0 >= RC_H || t->x <= -16 || t->x >= RC_W || empty_bit(empty_sprites, t->code))
            continue;
        for (int b = (r0 < 0 ? 0 : r0 / 16); b <= (r1 >= RC_H ? BANDS - 1 : r1 / 16); b++)
            count[b]++;
    }
    band_start[0] = 0;
    for (int b = 0; b < BANDS; b++)
        band_start[b + 1] = (uint16_t)(band_start[b] + count[b]);
    uint16_t fill[BANDS];
    for (int b = 0; b < BANDS; b++)
        fill[b] = band_start[b];
    for (int k = n - 1; k >= 0; k--)
    {
        const sprite_tile_t *t = &tiles[k];
        const int r0 = t->y - 8, r1 = r0 + 15;
        if (r1 < 0 || r0 >= RC_H || t->x <= -16 || t->x >= RC_W || empty_bit(empty_sprites, t->code))
            continue;
        for (int b = (r0 < 0 ? 0 : r0 / 16); b <= (r1 >= RC_H ? BANDS - 1 : r1 / 16); b++)
            band_tiles[fill[b]++] = (uint16_t)k;
    }
}

static inline unsigned RC_HOT(tile_index)(int big, int shape, int row_major, unsigned col, unsigned row,
                                          unsigned cols);

static void setup_layer(int i)
{
    layer_t *L = &layers[i];
    const rc_bac06_t *pf = &m.pf[i];
    L->pf = pf;
    L->big = !(pf->ctrl[0] & 1);
    L->row_major = (pf->ctrl[0] & 2) != 0;
    int shape = pf->ctrl[3] & 3;
    if (shape == 3)
        shape = 1;
    L->shape = (uint8_t)shape;
    static const uint16_t widths[3] = {1024, 512, 256};
    L->w = widths[shape];
    L->h = 262144u / L->w;
    L->tsize = L->big ? 16 : 8;
    L->vram = i == 0 ? m.vram0 : i == 1 ? m.vram1 : m.vram2;
    L->vmask = i == 0 ? 0xfff : 0x3ff;
    if (i == 0)
    {
        L->gfx = (const uint32_t *)m.part[RC_P_CHARS];
        L->empty = empty_chars;
        L->code_mask = 4095;
    }
    else
    {
        L->gfx = (const uint32_t *)m.part[i == 1 ? RC_P_TILES1 : RC_P_TILES2];
        L->empty = i == 1 ? empty_tiles1 : empty_tiles2;
        L->code_mask = i == 1 ? 2047 : 1023;
    }
    L->base = (uint16_t)(i == 0 ? 0 : i == 1 ? 512 : 768);
    L->scrollx = L->row_major ? pf->scroll[0] : -pf->scroll[0] - 0x100;
    L->scrolly = pf->scroll[1];
    L->rowscroll = (pf->ctrl[0] & 4) != 0;
    L->colscroll = (pf->ctrl[0] & 8) != 0;
    L->rshift = (uint8_t)(pf->scroll[3] & 0xf);
    L->cshift = (uint8_t)(pf->scroll[2] & 0xf);

    /* the rows the picture shows (layer_row's src_y for y = 0..RC_H-1), the
     * others marked used; without row scroll only the columns it shows (its
     * src_x), with it all */
    const unsigned rows = L->h / L->tsize, cols = L->w / L->tsize;
    memset(L->row_used, 1, sizeof(L->row_used));
    if (!L->colscroll && L->row_major)
    {
        const unsigned first = ((unsigned)(L->scrolly + 8) & (L->h - 1)) / L->tsize;
        const unsigned n = RC_H / L->tsize + 2;
        const unsigned col0 = L->rowscroll ? 0 : ((unsigned)L->scrollx & (L->w - 1)) / L->tsize;
        const unsigned ncols =
            L->rowscroll ? cols : RC_W / L->tsize + (((unsigned)L->scrollx & (L->tsize - 1)) ? 1 : 0);
        for (unsigned k = 0; k < n && k < rows; k++)
        {
            const unsigned trow = (first + k) % rows;
            uint8_t used = 0;
            for (unsigned c = 0; c < ncols && c < cols && !used; c++)
            {
                const unsigned col = (col0 + c) % cols;
                const unsigned t = L->vram[tile_index(L->big, L->shape, 1, col, trow, cols) & L->vmask];
                used = !empty_bit(L->empty, t & L->code_mask);
            }
            L->row_used[trow] = used;
        }
    }
}

void rc_render_begin(void)
{
    if (m.palette_dirty)
        rebuild_palette();
    RC_PROF_START(t0);
    collect_sprites();
    RC_PROF_ADD(6, t0);
    for (int i = 0; i < 3; i++)
        setup_layer(i);
}

/* MAME's tile_shapeN_scan: the tile at (col, row) of a map */
static inline unsigned RC_HOT(tile_index)(int big, int shape, int row_major, unsigned col, unsigned row,
                                          unsigned cols)
{
    if (big)
    {
        switch (shape)
        {
        case 0:
            if (!row_major)
                return (row & 0xf) + (((cols - 1) - (col & (cols - 1))) << 4);
            return (col & 0xf) + ((row & 0xf) << 4) + ((col & 0x1f0) << 4);
        case 1:
            return (col & 0xf) + ((row & 0x1f) << 4) + ((col & 0xf0) << 5);
        default:
            return (col & 0xf) + ((row & 0x3f) << 4) + ((col & 0x70) << 6);
        }
    }
    switch (shape)
    {
    case 0:
        return (col & 0x1f) + ((row & 0x1f) << 5) + ((col & 0x60) << 5);
    case 1:
        return (col & 0x1f) + ((row & 0x1f) << 5) + ((row & 0x20) << 5) + ((col & 0x20) << 6);
    default:
        return (col & 0x1f) + ((row & 0x7f) << 5);
    }
}

/* One line of a playfield, pixel by pixel (MAME's loop): column scroll and
 * the column layout. cov[] notes the pixels drawn when not NULL. */
static void RC_HOT(layer_row_slow)(const layer_t *L, int y, uint16_t *out, uint8_t *cov, int opaque)
{
    const rc_bac06_t *pf = L->pf;
    const unsigned cols = L->w / L->tsize;
    const int src_y = L->scrolly + y + 8;
    int src_x = L->scrollx;
    if (L->rowscroll)
        src_x += pf->rowscroll[(src_y >> L->rshift) & (0x1ff >> L->rshift)];
    for (int x = 0; x < RC_W; x++, src_x++)
    {
        int sy = src_y;
        if (L->colscroll)
            sy += pf->colscroll[(((unsigned)src_x >> 3) >> L->cshift) & (0x3f >> L->cshift)];
        const unsigned px = (unsigned)src_x & (L->w - 1), py = (unsigned)sy & (L->h - 1);
        const unsigned t =
            L->vram[tile_index(L->big, L->shape, L->row_major, px / L->tsize, py / L->tsize, cols) & L->vmask];
        const unsigned code = t & L->code_mask;
        unsigned tx = px & (L->tsize - 1);
        const unsigned ty = py & (L->tsize - 1);
        if (!L->row_major)
            tx = L->tsize - 1 - tx; /* MAME's TILE_FLIPX in column major mode */
        unsigned pen;
        if (L->big)
            pen = (L->gfx[code * 32 + ty * 2 + (tx >> 3)] >> (4 * (tx & 7))) & 15;
        else
            pen = (L->gfx[code * 8 + ty] >> (4 * tx)) & 15;
        if (pen || opaque)
        {
            out[x] = colours[L->base + (t >> 12) * 16 + pen];
            if (cov)
                cov[x] = 1;
        }
    }
}

/* 8 pixels of a word of nibbles, the leftmost in the low one */
#define PUT8_OPAQUE(dst, w, pal)                                                                                     \
    do                                                                                                               \
    {                                                                                                                \
        (dst)[0] = (pal)[(w) & 15];                                                                                  \
        (dst)[1] = (pal)[((w) >> 4) & 15];                                                                           \
        (dst)[2] = (pal)[((w) >> 8) & 15];                                                                           \
        (dst)[3] = (pal)[((w) >> 12) & 15];                                                                          \
        (dst)[4] = (pal)[((w) >> 16) & 15];                                                                          \
        (dst)[5] = (pal)[((w) >> 20) & 15];                                                                          \
        (dst)[6] = (pal)[((w) >> 24) & 15];                                                                          \
        (dst)[7] = (pal)[(w) >> 28];                                                                                 \
    } while (0)

static inline void RC_HOT(put8_trans)(uint16_t *dst, uint8_t *cov, uint32_t w, const uint16_t *pal)
{
    for (int k = 0; k < 8 && w; k++, w >>= 4)
    {
        const unsigned pen = w & 15;
        if (pen)
        {
            dst[k] = pal[pen];
            if (cov)
                cov[k] = 1;
        }
    }
}

/* One line of a playfield a tile at a time: row scroll, the row layout. */
static void RC_HOT(layer_row)(const layer_t *L, int y, uint16_t *out, uint8_t *cov, int opaque)
{
    if (L->colscroll || !L->row_major)
    {
        layer_row_slow(L, y, out, cov, opaque);
        return;
    }
    const rc_bac06_t *pf = L->pf;
    const unsigned tsize = L->tsize, cols = L->w / tsize;
    const int src_y = L->scrolly + y + 8;
    int src_x = L->scrollx;
    if (L->rowscroll)
        src_x += pf->rowscroll[(src_y >> L->rshift) & (0x1ff >> L->rshift)];
    const unsigned py = (unsigned)src_y & (L->h - 1);
    const unsigned trow = py / tsize, ty = py & (tsize - 1);
    if (!opaque && !L->row_used[trow])
        return; /* every tile of the row wholly transparent */
    unsigned px = (unsigned)src_x & (L->w - 1);
    const uint32_t *gfx = L->gfx;
    int x = 0;
    while (x < RC_W)
    {
        const unsigned tx = px & (tsize - 1);
        int len = (int)(tsize - tx);
        if (len > RC_W - x)
            len = RC_W - x;
        const unsigned t = L->vram[tile_index(L->big, L->shape, 1, px / tsize, trow, cols) & L->vmask];
        const unsigned code = t & L->code_mask;
        if (opaque || !empty_bit(L->empty, code))
        {
            const uint16_t *pal = &colours[L->base + (t >> 12) * 16];
            uint32_t w0, w1;
            if (L->big)
            {
                w0 = gfx[code * 32 + ty * 2];
                w1 = gfx[code * 32 + ty * 2 + 1];
            }
            else
            {
                w0 = gfx[code * 8 + ty];
                w1 = 0;
            }
            uint16_t *dst = out + x;
            uint8_t *cv = cov ? cov + x : NULL;
            if (tx == 0 && len == (int)tsize)
            {
                /* a whole tile */
                if (opaque)
                {
                    PUT8_OPAQUE(dst, w0, pal);
                    if (L->big)
                        PUT8_OPAQUE(dst + 8, w1, pal);
                }
                else
                {
                    if (w0)
                        put8_trans(dst, cv, w0, pal);
                    if (L->big && w1)
                        put8_trans(dst + 8, cv ? cv + 8 : NULL, w1, pal);
                }
            }
            else
            {
                /* the edges of the line */
                for (int k = 0; k < len; k++)
                {
                    const unsigned p = tx + (unsigned)k;
                    const unsigned pen = ((p < 8 ? w0 : w1) >> (4 * (p & 7))) & 15;
                    if (pen || opaque)
                    {
                        dst[k] = pal[pen];
                        if (cv)
                            cv[k] = 1;
                    }
                }
            }
        }
        x += len;
        px = (px + (unsigned)len) & (L->w - 1);
    }
}

static void RC_HOT(sprites_row)(int band, int y, uint16_t *out, const uint8_t *cov)
{
    const int sy = y + 8;
    const uint32_t *gfx = (const uint32_t *)m.part[RC_P_SPRITES];
    for (int k = band_start[band]; k < band_start[band + 1]; k++)
    {
        const sprite_tile_t *t = &tiles[band_tiles[k]];
        if (sy < t->y || sy >= t->y + 16)
            continue;
        unsigned ty = (unsigned)(sy - t->y);
        if (t->flipy)
            ty = 15 - ty;
        const uint32_t *row = &gfx[t->code * 32 + ty * 2];
        const uint16_t *pal = &colours[t->colour];
        const int hide = t->behind && cov;
        uint32_t w0 = row[0], w1 = row[1];
        if (t->flipx)
        {
            /* the pixels mirrored: 16 nibbles reversed */
            uint32_t a = w1, b = w0, ra = 0, rb = 0;
            for (int i = 0; i < 8; i++)
            {
                ra = (ra << 4) | (a & 15);
                a >>= 4;
                rb = (rb << 4) | (b & 15);
                b >>= 4;
            }
            w0 = ra;
            w1 = rb;
        }
        const int x0 = t->x;
        for (int half = 0; half < 2; half++)
        {
            uint32_t w = half ? w1 : w0;
            int x = x0 + 8 * half;
            for (int i = 0; i < 8 && w; i++, x++, w >>= 4)
            {
                const unsigned pen = w & 15;
                if (!pen || x < 0 || x >= RC_W)
                    continue;
                if (hide && cov[x])
                    continue;
                out[x] = pal[pen];
            }
        }
    }
}

void RC_HOT(rc_render_rows)(uint16_t *fb, int stride, int y0, int y1)
{
    RC_PROF_START(t0);
    const int fg = (m.pri & 1) ? 2 : 1, bg = (m.pri & 1) ? 1 : 2;
    uint8_t cov_buf[RC_W];
    for (int y = y0; y < y1; y++)
    {
        uint16_t *out = fb + (y - y0) * stride;
        const int band = y / 16;
        uint8_t *cov = NULL;
        if (any_behind && band_start[band + 1] > band_start[band])
        {
            memset(cov_buf, 0, sizeof(cov_buf));
            cov = cov_buf;
        }
        RC_PROF_START(t1);
        if (rc_video_mask & 4)
            layer_row(&layers[bg], y, out, NULL, 1);
        else
            for (int x = 0; x < RC_W; x++)
                out[x] = colours[0];
        if (rc_video_mask & 2)
            layer_row(&layers[fg], y, out, cov, 0);
        RC_PROF_ADD(9, t1);
        RC_PROF_START(t2);
        if (rc_video_mask & 8)
            sprites_row(band, y, out, cov);
        RC_PROF_ADD(6, t2);
        RC_PROF_START(t3);
        if (rc_video_mask & 1)
            layer_row(&layers[0], y, out, NULL, 0);
        RC_PROF_ADD(8, t3);
    }
    RC_PROF_ADD(4, t0);
}

/* the host harness's --layers: bit 0 the text, 1 the front playfield, 2 the
 * back one, 3 the sprites */
int rc_video_mask = 0xf;
