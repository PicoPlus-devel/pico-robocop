/*
 * The machine's state and what the core's files share; not part of the API
 * (rc.h).
 */
#ifndef RC_INTERNAL_H
#define RC_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "rc.h"
#include "rc_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The frame (rc.h): it starts at the start of vblank, line 248 of 272; the
 * picture is lines 8-247, so vblank lasts 32 lines. */
#define RC_VBLANK_LINES 32
#define RC_VBLANK_CYCLES (RC_VBLANK_LINES * RC_LINE_CYCLES)

/* The HuC6280: 21.477272 MHz / 16 = 1.342 MHz, in step with the 68000 in
 * slices of 1/3000 s (MAME's maximum quantum for the two): 3333 cycles of the
 * 68000. Its cycles in a frame: 1342329.5 / 57.444 = 23368. */
#define RC_SUB_PER_FRAME 23368
#define RC_SUB_SLICE 3333

/* The sound board's cycles in a frame: 1.5 MHz (26112). */
#define RC_SOUND_PER_FRAME (RC_MAIN_PER_FRAME * 3 / 20)

/* A page of 64 KB of the 68000's address space */
typedef struct
{
    const uint16_t *ptr; /* its words (with mirroring), or NULL: the slow side */
    uint32_t mask;       /* the address bits that reach ptr */
    uint8_t type;        /* RC_PG_* */
} rc_page_t;

typedef struct
{
    uint16_t *ptr;
    uint32_t mask;
    uint8_t type;
} rc_wpage_t;

enum
{
    RC_PG_NONE = 0, /* nothing: reads 0xffff, writes ignored */
    RC_PG_ROM,      /* the program: writes ignored */
    RC_PG_RAM,      /* work RAM and sprite RAM (0xff0000) */
    RC_PG_MBOX,     /* 0x180000: the MB8421, the low byte */
    RC_PG_VIDEO,    /* 0x240000: the three BAC06 */
    RC_PG_IO,       /* 0x300000: inputs and control */
    RC_PG_PAL,      /* 0x310000: the palette, and mirrors of the RAMs */
};

/* A BAC06 playfield (MAME's deco_bac06_device) */
typedef struct
{
    uint16_t ctrl[4];   /* 0: 8x8, row major, rowscroll, colscroll; 3: shape */
    uint16_t scroll[4]; /* x, y, colscroll shift, rowscroll shift */
    uint16_t colscroll[0x40];
    uint16_t rowscroll[0x200];
} rc_bac06_t;

typedef struct
{
    int set; /* rc_set_id_t, or -1 */
    int variant;
    rc_fmt_t fmt;
    int samplerate;

    /* the data, see rc_part_t */
    const uint8_t *part[RC_P_COUNT];
    uint32_t part_size[RC_P_COUNT];

    /* 0xff8000-0xffffff: 16 KB of work RAM, then the sprite RAM (0xffc000,
     * 2 KB) and what nothing answers; 16-bit words in the host's order */
    uint16_t ram[0x4000];
    uint16_t sprbuf[0x400]; /* the sprite RAM as the last DMA copied it */
    uint16_t extra_ram[0xc00]; /* 0x242800-0x243fff */

    /* the playfields: 0 the text layer (8x8), 1 and 2 of 16x16 */
    rc_bac06_t pf[3];
    uint16_t vram0[0x1000]; /* 0x244000-0x245fff */
    uint16_t vram1[0x400];  /* 0x24a000-0x24a7ff */
    uint16_t vram2[0x400];  /* 0x24d000-0x24d7ff */

    /* the palette: 0x310000 (red and green), 0x314000 (blue) */
    uint16_t pal[0x400];
    uint16_t pal_ext[0x400];
    uint8_t palette_dirty;

    uint16_t pri; /* the priority register */
    uint8_t to_sound;

    /* the MB8421: the 68000 on the left, the HuC6280 on the right */
    uint8_t mbox[0x800];
    uint8_t intl, intr; /* the mailbox interrupts: IRQ 4 of the 68000, IRQ of the HuC6280 */

    uint8_t dsw[RC_DIP_PORTS];
    uint32_t inputs;
    uint32_t frame;

    rc_event_t events[RC_MAX_EVENTS];
    int nevents;

    rc_stats_t stats;
    uint32_t fast_bytes;
} rc_t;

extern rc_t m;

/* rc.c: the 68000's cycle of the frame now */
uint32_t rc_main_cycle_now(void);
/* rc.c: the 68000's interrupt 4 from the MB8421 */
void rc_set_irq4(int state);

/* rc_sub.c: the HuC6280 */
void rc_sub_start(const uint8_t *rom, uint32_t size);
void rc_sub_reset(void);
void rc_sub_frame_start(void);
/* runs it up to the 68000's cycle main_cycle of the frame */
void rc_sub_run_to(uint32_t main_cycle);
/* its IRQ line (the MB8421's INTR) */
void rc_sub_set_irq(int state);
/* brought up to date before the 68000 writes byte `offset` of the dual-port
 * RAM, when that may change what it does (it may be waiting, see rc_sub.c) */
void rc_sub_wake(unsigned offset);
/* it waits in a loop (rc_sub.c): it changes nothing the 68000 sees */
extern uint8_t rc_sub_waiting;
/* the dual-port RAM's bytes it has read since it last ran on from a wait */
extern uint8_t rc_sub_read_map[0x800 / 8];
static inline int rc_sub_has_read(unsigned offset)
{
    return (rc_sub_read_map[offset >> 3] >> (offset & 7)) & 1;
}
uint32_t rc_sub_pc(void);

/* rc_video.c */
void rc_video_init(void);
void rc_video_reset(void);

/* rc_sound.c */
void rc_sound_start(void);
uint32_t rc_sound_pc(void);

/* --- Profiling ---------------------------------------------------------------
 * In RC_FRAME_STATS builds: CPU cycles summed per part of the frame into
 * rc_prof[]: 0 the 68000 (7 the HuC6280 included), 1 the sound board (2 the
 * YM2203, 3 the YM3812 and 5 the OKI6295 included), 4 drawing (8 the text
 * layer, 9 the playfields and 6 the sprites included; of 0: 11 the 68000's
 * own runs, 12 the slow side of its bus). The board provides rc_cycles() and
 * prints the sums. */
#if RC_FRAME_STATS
#define RC_NPROF 13
extern uint32_t rc_prof[RC_NPROF];
uint32_t rc_cycles(void);
#define RC_PROF_START(t) const uint32_t t = rc_cycles()
#define RC_PROF_ADD(i, t) (rc_prof[i] += rc_cycles() - (t))
#else
#define RC_PROF_START(t) ((void)0)
#define RC_PROF_ADD(i, t) ((void)0)
#endif

#ifdef __cplusplus
}
#endif

#endif
