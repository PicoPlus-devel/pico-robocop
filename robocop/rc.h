/*
 * RoboCop (Data East, 1988), the emulated board, for the Frens family of
 * RP2350 emulators.
 *
 * Plain C with no Pico dependencies: the same sources build for the board
 * and for the host harness in hosttest/.
 *
 * The board, after MAME's dataeast/dec0.cpp with its devices decbac06.cpp
 * (the playfields), decmxc06.cpp (the sprites) and machine/mb8421.cpp (the
 * dual-port RAM) (license BSD-3-Clause; Bryan McPhail, David Haywood, hap,
 * AJR):
 *   - a 68000 at 10 MHz with the game;
 *   - a HuC6280 at 1.34 MHz with a 512-byte program (the protection), which
 *     the 68000 reaches through an MB8421 dual-port RAM with a mailbox
 *     interrupt each way;
 *   - three BAC06 playfields: a text layer of 8x8 tiles and two of 16x16,
 *     each with row and column scroll;
 *   - MXC06 sprites of 16x16 tiles, 1 to 8 wide and high;
 *   - 1024 colours of 8 bits a component;
 *   - a sound board fed by a latch: a 65C02 at 1.5 MHz with a YM2203, a
 *     YM3812 and an OKI6295.
 * The raster is 256x240 at 57.44 Hz.
 *
 * Speed. One frame of the board runs per frame of the display (60 Hz).
 *
 * Video. The picture is drawn in bands of rows into the canvas of the
 * framework (rc_render_rows), from the machine's RAM as it is, right after
 * a frame (rc_run_frame), which ends at the start of vblank.
 *
 * Sound. The main CPU only ever reaches the sound board through the latch
 * and its interrupt, so the sound board runs a frame after the main CPU,
 * from the frame's list of timestamped writes (rc_sound.c). On the board
 * that is on core1.
 */
#ifndef RC_CORE_H
#define RC_CORE_H

#include <stdint.h>

#include "flashstore_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The picture. */
#define RC_W 256
#define RC_H 240

/* The games: one, in several versions. */
typedef enum
{
    RC_SET_ROBOCOP = 0,
    RC_SET_COUNT
} rc_set_id_t;

/* Pixel format of the canvas: RGB555. */
typedef enum
{
    RC_FMT_RGB555 = 0
} rc_fmt_t;

/* Inputs, active high: player 1 in bits 0..6, player 2 the same in bits
 * 8..14. */
#define RC_IN_LEFT 0x01
#define RC_IN_RIGHT 0x02
#define RC_IN_UP 0x04
#define RC_IN_DOWN 0x08
#define RC_IN_B1 0x10
#define RC_IN_B2 0x20
#define RC_IN_B3 0x40
#define RC_IN_P2(b) ((uint32_t)(b) << 8)
#define RC_IN_START1 0x10000u
#define RC_IN_START2 0x20000u
#define RC_IN_COIN1 0x40000u
#define RC_IN_COIN2 0x80000u
#define RC_IN_SERVICE 0x100000u

/* --- File access, implemented by the board (FatFs) and the host (stdio) --- */

typedef void (*rc_dir_cb)(void *arg, const char *name, uint32_t size, int is_dir);

typedef struct
{
    void *ctx;
    /* Calls cb for every entry of dir; returns 0 when dir cannot be opened. */
    int (*list_dir)(void *ctx, const char *dir, rc_dir_cb cb, void *arg);
    void *(*open)(void *ctx, const char *path);
    uint32_t (*size)(void *ctx, void *file);
    /* Returns the number of bytes read, or -1. */
    int (*read_at)(void *ctx, void *file, uint32_t offset, void *buf, uint32_t len);
    void (*close)(void *ctx, void *file);
    /* The loader's scratch memory, all freed before it returns: the list of a
     * folder's files, a 4 KB read buffer and the inflate state (about 8 KB).
     * NULL for malloc and free. */
    void *(*alloc)(void *ctx, uint32_t size);
    void (*free)(void *ctx, void *p);
    /* Told of each file loaded, by its size: for a progress bar. NULL: nobody. */
    void (*loaded)(void *ctx, uint32_t size);
} rc_io_t;

/* --- The ROM sets ----------------------------------------------------------- */

/* The regions the files are loaded into, MAME's. The 68000's program is
 * loaded a byte from each of two files in turn (ROM_LOAD16_BYTE): each such
 * lane of bytes is a region of its own, put together by rc_load. */
typedef enum
{
    RC_R_MAIN_EVEN = 0, /* the 68000's program, the bytes at even addresses */
    RC_R_MAIN_ODD,
    RC_R_SOUND,   /* the 65C02's 64 KB, its ROM in the upper half */
    RC_R_SUB,     /* the HuC6280's 64 KB: its 512-byte program at 0x1e00 */
    RC_R_CHARS,   /* the text layer's 8x8 tiles, four bit planes */
    RC_R_TILES1,  /* the first 16x16 playfield's tiles */
    RC_R_TILES2,  /* the second's */
    RC_R_SPRITES, /* the sprites, as tiles of 16x16 */
    RC_R_OKI,     /* the OKI6295's samples */
    RC_R_COUNT
} rc_region_t;

typedef struct
{
    const char *name; /* MAME's name, for messages */
    uint32_t crc;
    uint32_t size;
    uint8_t region;  /* rc_region_t */
    uint32_t offset; /* in the region */
    /* MAME's ROM_CONTINUE: the second half of the file goes to this offset
     * of the region (0: none) */
    uint32_t cont;
    /* 0: every variant of the set needs the file; else the variants (bit v)
     * whose own file it is */
    uint16_t variants;
} rc_romfile_t;

#define RC_MAX_VARIANTS 8

/* The DIP switches, as rows of a menu. */
typedef enum
{
    RC_DIP_DSW1 = 0, /* the coinage and the cabinet */
    RC_DIP_DSW2,     /* the game's own */
    RC_DIP_PORTS
} rc_dip_port_t;

typedef struct
{
    const char *label;        /* "Difficulty" */
    const char *help;         /* at most 40 characters */
    uint8_t port;             /* rc_dip_port_t */
    uint8_t mask;             /* its bits in that port */
    uint8_t count;            /* its choices */
    const char *const *names; /* what each choice is shown as */
    const uint8_t *values;    /* the bits of each choice */
} rc_dip_t;

typedef struct
{
    const char *title;   /* "RoboCop" */
    const char *folder;  /* below /roms/arcade: "ROBOCOP" */
    const char *mameset; /* "robocop": the zip the set is usually found in */
    /* The variants in order of preference: MAME's set names and what is shown
     * for each. */
    const char *variant_set[RC_MAX_VARIANTS];
    const char *variant_name[RC_MAX_VARIANTS];
    uint8_t nvariants;
    const rc_romfile_t *files;
    uint8_t nfiles;
    uint32_t region_size[RC_R_COUNT];
    const rc_dip_t *dips;
    uint8_t ndips;
    uint8_t dsw[RC_DIP_PORTS]; /* MAME's defaults */
} rc_set_info_t;

extern const rc_set_info_t rc_sets[RC_SET_COUNT];

/* The switches a menu offers for a variant, and how many. */
const rc_dip_t *rc_variant_dips(rc_set_id_t set, int variant, int *count);

/* The ports (RC_DIP_PORTS bytes) a variant starts with: MAME's defaults. */
void rc_dip_defaults(rc_set_id_t set, int variant, uint8_t *ports);

/* The choice these ports hold for a switch, or -1 if they hold none of them. */
int rc_dip_choice(const rc_dip_t *d, const uint8_t *ports);

/* Puts a choice of a switch into the ports. */
void rc_dip_select(const rc_dip_t *d, uint8_t *ports, int choice);

/* A mask of a set's files: bit i = files[i]. */
typedef uint64_t rc_files_t;

/* The files of the set's variant v. */
rc_files_t rc_variant_files(rc_set_id_t set, int v);

/* The first variant (in order of preference) whose files are all in found, or
 * -1. */
int rc_variant_found(rc_set_id_t set, rc_files_t found);

/* The variant closest to complete: for listing the missing files. */
int rc_variant_nearest(rc_set_id_t set, rc_files_t found);

/* The mask of the set's files present in dir (and dir/<mameset>, and
 * dir/<variant set> for an unzipped merged set), from the zip directories and
 * the CRCs of loose files, without loading anything. */
rc_files_t rc_probe(rc_set_id_t set, const rc_io_t *io, const char *dir);

/* The ROM loader: loads the files in `want` from dir, each to dest(arg, i)
 * (i = its index in the set's files), which may return NULL to skip one.
 * Returns the mask of the wanted files found. */
rc_files_t rc_load_files(rc_set_id_t set, rc_files_t want, const rc_io_t *io, const char *dir,
                         uint8_t *(*dest)(void *arg, int i), void *arg);

/* --- The machine's data ---------------------------------------------------
 * What the machine runs from, built from the ROMs in memory from alloc (PSRAM
 * on the board). */
typedef enum
{
    RC_P_MAIN = 0, /* the 68000's program, 16-bit words in the host's order */
    RC_P_SOUND,    /* the 65C02's 64 KB */
    RC_P_SUB,      /* the HuC6280's 64 KB */
    RC_P_CHARS,    /* 8x8 tiles, 4 bits a pixel: 8 rows of 32 bits, the
                    * leftmost pixel in the low nibble (32 bytes each) */
    RC_P_TILES1,   /* 16x16 tiles: 16 rows of two such words (128 bytes each) */
    RC_P_TILES2,
    RC_P_SPRITES,  /* as the 16x16 tiles */
    RC_P_OKI,      /* the OKI6295's samples */
    RC_P_COUNT
} rc_part_t;

/* Loads the set's variant v from dir into memory from alloc. Fills parts[]
 * (and their sizes) and returns the mask of files found; the parts are
 * complete only when the variant's files are all in it. */
rc_files_t rc_load(rc_set_id_t set, int v, const rc_io_t *io, const char *dir, void *(*alloc)(uint32_t),
                   void (*free_fn)(void *), const uint8_t **parts, uint32_t *part_sizes);

/* --- The flash store (boards without PSRAM; pico_shared's flashstore_core.h)
 * Finds the files in `want` as rc_probe does and notes in locs where each is,
 * so that the store can stream them again without a scan of the folders.
 * Returns the mask of the wanted files found. */
rc_files_t rc_locate(rc_set_id_t set, rc_files_t want, const rc_io_t *io, const char *dir, fs_locs_t *locs);

/* Each part's size in the flash store for the variant (0: none there). */
void rc_part_sizes(rc_set_id_t set, int v, uint32_t *sizes);

/* A window of a part, ofs..ofs+size-1, built in buf from the files
 * rc_locate found (rd reads them): the same bytes as rc_load makes.
 * Returns 1 when done. */
int rc_load_window(rc_set_id_t set, int v, const fs_reader_t *rd, const fs_locs_t *locs, fs_stream_t *st,
                   const uint8_t *extra, int part, uint32_t ofs, uint32_t size, uint8_t *buf);

/* The store's description of a version (rc_flash.c): its parts, and how to
 * build them, from dir through io. ctx must stay while s is used. */
typedef struct
{
    rc_set_id_t set;
    int variant;
    const rc_io_t *io;
    const char *dir;
    fs_reader_t rd;
} rc_flash_ctx_t;
void rc_flash_set(fs_set_t *s, rc_flash_ctx_t *ctx, rc_set_id_t set, int v, const rc_io_t *io,
                  const char *dir);

/* --- Life cycle ------------------------------------------------------------ */

/* Once, before anything else. */
void rc_init(rc_fmt_t fmt, int samplerate);

/* Memory the core keeps for good in SRAM, or NULL when it cannot be had. */
typedef void *(*rc_alloc_fn)(uint32_t size);

/* Starts the machine on the parts (which must stay where they are), with
 * `slow` (PSRAM on the board) for its large RAM. Returns 0 when the set is
 * not valid. */
int rc_start(rc_set_id_t set, int variant, const uint8_t *const *parts, const uint32_t *part_sizes,
             rc_alloc_fn fast, rc_alloc_fn slow);

/* The running set, or -1. */
int rc_running(void);

/* Power-on reset. */
void rc_reset(void);

/* The DIP switches (RC_DIP_PORTS bytes), seen the next time the game reads
 * them. rc_start sets the defaults. */
void rc_set_dips(const uint8_t *ports);

/* --- Running --------------------------------------------------------------- */

/* The board's timing: a 6 MHz pixel clock, 384 x 272, 57.44 Hz; the 68000
 * at 10 MHz: 174,080 cycles a frame (640 a line). */
#define RC_LINES 272
#define RC_LINE_CYCLES 640
#define RC_MAIN_PER_FRAME (RC_LINES * RC_LINE_CYCLES)

/* Runs a frame of the 68000 and the HuC6280 with these inputs (RC_IN_*):
 * from the start of vblank to the start of the next. */
void rc_run_frame(uint32_t inputs);

/* Something the main CPU did to the sound board, at its cycle in the frame. */
typedef struct
{
    uint32_t cycle;
    uint8_t kind; /* RC_EV_* */
    uint8_t value;
} rc_event_t;

#define RC_EV_LATCH 0 /* the sound latch written: its NMI raised */
#define RC_MAX_EVENTS 64

/* The events of the frame just run; they stay valid until the next
 * rc_run_frame. */
int rc_take_events(const rc_event_t **events);

/* The sound board: a frame from those events, n stereo samples (left and
 * right interleaved) at the rate given to rc_init. */
void rc_sound_frame(const rc_event_t *events, int nevents, int16_t *audio, int n);

/* The sound board's own reset (with rc_reset when it runs elsewhere). */
void rc_sound_reset(void);

/* --- Video ------------------------------------------------------------------ */

/* Once per frame, before its bands: the sprite list and the colours. */
void rc_render_begin(void);

/* Draws rows y0..y1-1 of the picture; `fb` is the canvas pixel of the
 * picture's (0, y0), `stride` the canvas width in pixels. Bands go from the
 * top down. */
void rc_render_rows(uint16_t *fb, int stride, int y0, int y1);

/* --- Diagnostics ------------------------------------------------------------ */

typedef struct
{
    uint32_t main_pc, sound_pc, sub_pc;
    uint32_t latch_writes;
    uint32_t max_events, events_dropped;
    uint32_t sprites_drawn, max_sprite_tiles;
    uint32_t palette_rebuilds;
    uint32_t main_irqs, sound_irqs, sub_irqs;
    uint32_t mailbox_main, mailbox_sub;
    uint32_t m68k_spins;
} rc_stats_t;

const rc_stats_t *rc_stats(void);

/* The core's SRAM use: the bytes from `fast` at the last rc_start. */
uint32_t rc_fast_bytes(void);

#ifdef __cplusplus
}
#endif

#endif
