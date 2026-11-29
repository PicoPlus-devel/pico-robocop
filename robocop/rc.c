/*
 * RoboCop: the 68000's side of the board and the frame, after MAME's
 * dataeast/dec0.cpp, dec0_m.cpp and machine/mb8421.cpp (license BSD-3-Clause;
 * Bryan McPhail; hap, AJR).
 *
 * The 68000's memory map (dec0_map with robocop_state::main_map):
 *   000000-05ffff  ROM
 *   180000-180fff  the MB8421 dual-port RAM, the low byte (the left side)
 *   240000-24ffff  the three BAC06 (rc_video.c): control and scroll
 *                  registers, column and row scroll RAM, VRAM; 242800-243fff
 *                  RAM
 *   300000-30c01f  the inputs (30c000), the DIP switches (30c004) and the
 *                  control writes (30c010: priority, sprite DMA, sound latch,
 *                  vblank acknowledge)
 *   310000-3107ff  palette (red, green), 314000-3147ff palette (blue)
 *   318000-31bfff  work RAM again, 31c000-31c7ff sprite RAM again
 *   ff8000-ffbfff  work RAM, ffc000-ffc7ff sprite RAM
 * Interrupts: 6 at the start of vblank (held until the game acknowledges
 * it, 30c018), 4 from the MB8421 (held until the 68000 reads its mailbox).
 *
 * The HuC6280 (rc_sub.c) runs in turn with the 68000 in slices of 1/3000 s,
 * MAME's quantum for the two, and is brought up to the 68000's cycle before
 * the 68000 reaches the MB8421, so that each sees the other's mailbox
 * interrupt at the cycle it is raised.
 *
 * From pico-system16's s16.c (from pico-tmnt's, pico-rastan's and
 * pico-salamander's).
 */
#include "rc_internal.h"
#include "rc_bus.h"
#include "m68k.h"

rc_t m = {.set = -1};

rc_page_t rc_rd[256];
rc_wpage_t rc_wr[256];
const uint16_t *rc_fetch_page[256];

/* what is not mapped executes as zeros */
static const uint16_t zero_page[2048];

/* The 4 KB pages of the program ROM kept in SRAM, by their offset in the
 * ROM, in order of how much they are read: the share of the instructions of
 * attract mode and scripted play after the boot (the host harness's
 * --profile), with the waiting loops skipped: 74% (robocop, World revision
 * 4; another version laid out differently only runs slower). */
#define NHOT_MAX 8
static const uint8_t hot_pages[NHOT_MAX] = {1, 7};
static const uint8_t nhot = 2;
static uint16_t *hot_copy[96]; /* by ROM offset / 4 KB: the SRAM copy, or NULL */

#if RC_FRAME_STATS
uint32_t rc_prof[RC_NPROF];
#endif

/* the 68000's cycles of this frame run so far (the last frame's overshoot
 * included) */
static int32_t done;
static int32_t debt;
/* the 68000's interrupt lines (bit n: level n), held until cleared */
static uint8_t irq_lines;

uint32_t RC_HOT(rc_main_cycle_now)(void)
{
    int32_t cycle = done + m68k_cycles_run();
    if (cycle < 0)
        cycle = 0;
    return (uint32_t)cycle;
}

static void RC_HOT(update_irq)(void)
{
    int level = 0;
    for (int l = 7; l > 0; l--)
        if (irq_lines & (1 << l))
        {
            level = l;
            break;
        }
    m68k_set_irq((unsigned)level);
}

/* MAME's ASSERT_LINE: taking the interrupt leaves the line as it is */
int RC_HOT(rc_m68k_int_ack)(int level)
{
    (void)level;
    return M68K_INT_ACK_AUTOVECTOR;
}

void RC_HOT(rc_set_irq4)(int state)
{
    if (state)
        irq_lines |= 1 << 4;
    else
        irq_lines &= (uint8_t) ~(1 << 4);
    update_irq();
}

static void RC_HOT(add_event)(uint8_t kind, uint8_t value)
{
    if (m.nevents >= RC_MAX_EVENTS)
    {
        m.stats.events_dropped++;
        return;
    }
    rc_event_t *e = &m.events[m.nevents++];
    e->cycle = rc_main_cycle_now();
    if (e->cycle >= RC_MAIN_PER_FRAME)
        e->cycle = RC_MAIN_PER_FRAME - 1;
    e->kind = kind;
    e->value = value;
}

/* ---------------------------------------------------------------------------
 * The page tables: the map is fixed
 * ------------------------------------------------------------------------ */

static void map_video_blocks(void);

static void map_pages(void)
{
    for (int p = 0; p < 256; p++)
    {
        rc_rd[p].ptr = NULL;
        rc_rd[p].mask = 0xffff;
        rc_rd[p].type = RC_PG_NONE;
        rc_wr[p].ptr = NULL;
        rc_wr[p].mask = 0xffff;
        rc_wr[p].type = RC_PG_NONE;
    }
    const uint16_t *rom = (const uint16_t *)m.part[RC_P_MAIN];
    const uint32_t rom_size = m.part_size[RC_P_MAIN];
    for (uint32_t p = 0; p < rom_size >> 16; p++)
    {
        rc_rd[p].ptr = rom + (p << 15);
        rc_rd[p].type = RC_PG_ROM;
        rc_wr[p].type = RC_PG_ROM;
    }
    rc_rd[0x18].type = rc_wr[0x18].type = RC_PG_MBOX;
    rc_rd[0x24].type = rc_wr[0x24].type = RC_PG_VIDEO;
    rc_rd[0x30].type = rc_wr[0x30].type = RC_PG_IO;
    rc_rd[0x31].type = rc_wr[0x31].type = RC_PG_PAL;
    /* 0xff0000: the work RAM and the sprite RAM in the upper 32 KB, which the
     * lower 32 KB mirror (nothing is there on the board) */
    map_video_blocks();
    rc_rd[0xff].ptr = m.ram;
    rc_rd[0xff].mask = 0x7fff;
    rc_rd[0xff].type = RC_PG_RAM;
    rc_wr[0xff].ptr = m.ram;
    rc_wr[0xff].mask = 0x7fff;
    rc_wr[0xff].type = RC_PG_RAM;

    /* instruction fetches in the first megabyte: 4 KB pages */
    for (int page = 0; page < 256; page++)
    {
        const uint32_t ro = (uint32_t)page << 12;
        if (ro < rom_size)
            rc_fetch_page[page] = (ro >> 12) < 96 && hot_copy[ro >> 12] ? hot_copy[ro >> 12] : rom + ro / 2;
        else
            rc_fetch_page[page] = zero_page;
    }
}

/* ---------------------------------------------------------------------------
 * The slow side of the bus
 * ------------------------------------------------------------------------ */

static inline void combine(uint16_t *r, unsigned v, unsigned mask)
{
    *r = (uint16_t)((*r & ~mask) | (v & mask));
}

/* the MB8421, the left side: word offset o (0-0x7ff) */
/* the MB8421, the left side: word offset o (0-0x7ff). In play the 68000
 * reads and writes 1200 bytes of it each frame (block copies), mostly while
 * the HuC6280 waits (rc_sub.c): it then changes nothing there, so a read
 * needs it neither brought up to date nor counted as a change, and nor does
 * a write to a byte its loop does not read. */
static unsigned RC_HOT(mbox_read)(unsigned o)
{
    if (!rc_sub_waiting)
    {
        rc_sub_run_to(rc_main_cycle_now());
        rc_m68k_changes++; /* the HuC6280 changes it between two reads */
    }
    const unsigned v = m.mbox[o];
    if (o == 0x7fe && m.intl)
    {
        m.intl = 0;
        rc_set_irq4(0);
        rc_m68k_changes++;
    }
    return v;
}

static void RC_HOT(mbox_write)(unsigned o, unsigned v)
{
    if (rc_sub_waiting && o != 0x7ff && !rc_sub_has_read(o))
    {
        m.mbox[o] = (uint8_t)v;
        rc_m68k_changes++;
        return;
    }
    rc_sub_run_to(rc_main_cycle_now());
    rc_sub_wake(o);
    m.mbox[o] = (uint8_t)v;
    if (o == 0x7ff)
    {
        m.intr = 1;
        m.stats.mailbox_main++;
        rc_sub_set_irq(1);
    }
    rc_m68k_changes++;
}

/* 0x240000-0x24ffff in 64 blocks of 1 KB: the words a block reaches (and
 * how many of its bytes), or the registers of a playfield (1-3) */
typedef struct
{
    uint16_t *base;
    uint16_t len;
    uint8_t regs;
} vblock_t;

static vblock_t RC_RAM_DATA video_blocks[64];

static void map_video_blocks(void)
{
    memset(video_blocks, 0, sizeof(video_blocks));
    static const uint8_t reg_blocks[3] = {0x00, 0x18, 0x30};     /* 240000, 246000, 24c000 */
    static const uint8_t col_blocks[3] = {0x08, 0x20, 0x32};     /* 242000, 248000, 24c800 */
    static const uint8_t row_blocks[3] = {0x09, 0x21, 0x33};     /* 242400, 248400, 24cc00 */
    for (int i = 0; i < 3; i++)
    {
        video_blocks[reg_blocks[i]].regs = (uint8_t)(i + 1);
        video_blocks[col_blocks[i]].base = m.pf[i].colscroll;
        video_blocks[col_blocks[i]].len = 0x80;
        video_blocks[row_blocks[i]].base = m.pf[i].rowscroll;
        video_blocks[row_blocks[i]].len = 0x400;
    }
    for (int b = 0; b < 6; b++) /* 242800-243fff */
    {
        video_blocks[0x0a + b].base = &m.extra_ram[b * 0x200];
        video_blocks[0x0a + b].len = 0x400;
    }
    for (int b = 0; b < 8; b++) /* 244000-245fff */
    {
        video_blocks[0x10 + b].base = &m.vram0[b * 0x200];
        video_blocks[0x10 + b].len = 0x400;
    }
    for (int b = 0; b < 2; b++) /* 24a000-24a7ff, 24d000-24d7ff */
    {
        video_blocks[0x28 + b].base = &m.vram1[b * 0x200];
        video_blocks[0x28 + b].len = 0x400;
        video_blocks[0x34 + b].base = &m.vram2[b * 0x200];
        video_blocks[0x34 + b].len = 0x400;
    }
}

/* where the playfields' RAMs are, or NULL */
static inline uint16_t *RC_HOT(video_ram)(unsigned a, int *is_reg, rc_bac06_t **pf, unsigned *reg)
{
    const vblock_t *b = &video_blocks[(a >> 10) & 63];
    const unsigned o = a & 0x3ff;
    *is_reg = 0;
    if (b->regs)
    {
        if (o < 0x20)
        {
            *is_reg = (o & 0x10) ? 2 : 1;
            *pf = &m.pf[b->regs - 1];
            *reg = (o >> 1) & 3;
        }
        return NULL;
    }
    if (b->base && o < b->len)
        return &b->base[o >> 1];
    return NULL;
}

static unsigned io_read(unsigned a)
{
    const unsigned o = a & 0xffff;
    switch (o)
    {
    case 0xc000: /* player 1 and 2: up, down, left, right, buttons 1-4 */
    {
        const uint32_t in = m.inputs;
        unsigned v = 0;
        for (int p = 0; p < 2; p++)
        {
            const uint32_t b = in >> (8 * p);
            unsigned w = 0;
            if (b & RC_IN_UP)
                w |= 0x01;
            if (b & RC_IN_DOWN)
                w |= 0x02;
            if (b & RC_IN_LEFT)
                w |= 0x04;
            if (b & RC_IN_RIGHT)
                w |= 0x08;
            if (b & RC_IN_B1)
                w |= 0x10;
            if (b & RC_IN_B2)
                w |= 0x20;
            if (b & RC_IN_B3)
                w |= 0x40;
            v |= w << (8 * p);
        }
        return ~v & 0xffff;
    }
    case 0xc002: /* starts, coins, service, vblank (active high) */
    {
        unsigned v = 0x7f;
        if (m.inputs & RC_IN_START1)
            v &= ~0x04u;
        if (m.inputs & RC_IN_START2)
            v &= ~0x08u;
        if (m.inputs & RC_IN_COIN1)
            v &= ~0x10u;
        if (m.inputs & RC_IN_COIN2)
            v &= ~0x20u;
        if (m.inputs & RC_IN_SERVICE)
            v &= ~0x40u;
        /* the vblank bit: a run of the 68000 ends where it changes (see
         * rc_run_frame), so within a run it reads the same */
        if (rc_main_cycle_now() < RC_VBLANK_CYCLES)
            v |= 0x80;
        return v;
    }
    case 0xc004: /* the DIP switches: bank 2 high, bank 1 low */
        return (unsigned)m.dsw[RC_DIP_DSW2] << 8 | m.dsw[RC_DIP_DSW1];
    case 0xc008: /* an 8751's data on other games */
    case 0x0000: /* AN0, AN1: the rotary joysticks of other games */
    case 0x0008:
        return 0;
    case 0xc006:
    case 0xc00a:
        return 0xffff;
    }
    return 0;
}

static void io_write(unsigned a, unsigned v, unsigned mask)
{
    switch (a & 0xffff)
    {
    case 0xc010: /* playfield and sprite priority */
        combine(&m.pri, v, mask);
        break;
    case 0xc012: /* sprite DMA */
        memcpy(m.sprbuf, &m.ram[0x2000], sizeof(m.sprbuf));
        break;
    case 0xc014: /* the sound latch: the 65C02's NMI */
        if (mask & 0xff)
        {
            m.to_sound = (uint8_t)v;
            add_event(RC_EV_LATCH, (uint8_t)v);
            m.stats.latch_writes++;
        }
        break;
    case 0xc018: /* vblank acknowledge */
        irq_lines &= (uint8_t) ~(1 << 6);
        update_irq();
        break;
    default:
        break;
    }
}

#ifndef PICO_ON_DEVICE
uint32_t rc_slow_count[256][2]; /* host harness: slow reads, writes per page */
#endif

static unsigned RC_HOT(read_word)(unsigned a)
{
#ifndef PICO_ON_DEVICE
    rc_slow_count[(a >> 16) & 0xff][0]++;
#endif
    switch (rc_rd[a >> 16].type)
    {
    case RC_PG_MBOX:
        if ((a & 0xffff) < 0x1000)
            return mbox_read((a >> 1) & 0x7ff);
        return 0;
    case RC_PG_VIDEO:
    {
        int is_reg;
        rc_bac06_t *pf;
        unsigned reg;
        const uint16_t *p = video_ram(a, &is_reg, &pf, &reg);
        return p ? *p : 0;
    }
    case RC_PG_IO:
        return io_read(a);
    case RC_PG_PAL:
    {
        const unsigned o = a & 0xffff;
        if (o < 0x800)
            return m.pal[o >> 1];
        if (o >= 0x4000 && o < 0x4800)
            return m.pal_ext[(o - 0x4000) >> 1];
        if (o >= 0x8000 && o < 0xc800)
            return m.ram[(o - 0x8000) >> 1];
        return 0;
    }
    }
    return 0;
}

unsigned RC_HOT(rc_m68k_read16_slow)(unsigned a)
{
    RC_PROF_START(t0);
    const unsigned w = read_word(a);
    RC_PROF_ADD(12, t0);
    return w;
}

unsigned RC_HOT(rc_m68k_read8_slow)(unsigned a)
{
    RC_PROF_START(t0);
    unsigned r;
    if (rc_rd[a >> 16].type == RC_PG_MBOX)
        r = (a & 1) && (a & 0xffff) < 0x1000 ? mbox_read((a >> 1) & 0x7ff) : 0;
    else
    {
        const unsigned w = read_word(a & ~1u);
        r = (a & 1) ? (w & 0xff) : (w >> 8);
    }
    RC_PROF_ADD(12, t0);
    return r;
}

/* a write of 16 bits or 8 (mask: the byte lanes, 0xff00 the high one) */
static void RC_HOT(write_slow)(unsigned a, unsigned v, unsigned mask)
{
#ifndef PICO_ON_DEVICE
    rc_slow_count[(a >> 16) & 0xff][1]++;
#endif
    switch (rc_wr[a >> 16].type)
    {
    case RC_PG_MBOX:
        if ((mask & 0xff) && (a & 0xffff) < 0x1000)
            mbox_write((a >> 1) & 0x7ff, v & 0xff);
        break;
    case RC_PG_VIDEO:
    {
        int is_reg;
        rc_bac06_t *pf;
        unsigned reg;
        uint16_t *p = video_ram(a, &is_reg, &pf, &reg);
        if (is_reg == 1)
            combine(&pf->ctrl[reg], v, mask);
        else if (is_reg == 2)
            combine(&pf->scroll[reg], v, mask);
        else if (p)
            combine(p, v, mask);
        rc_m68k_changes++;
        break;
    }
    case RC_PG_IO:
        rc_m68k_changes++;
        io_write(a, v, mask);
        break;
    case RC_PG_PAL:
    {
        const unsigned o = a & 0xffff;
        if (o < 0x800)
        {
            combine(&m.pal[o >> 1], v, mask);
            m.palette_dirty = 1;
        }
        else if (o >= 0x4000 && o < 0x4800)
        {
            combine(&m.pal_ext[(o - 0x4000) >> 1], v, mask);
            m.palette_dirty = 1;
        }
        else if (o >= 0x8000 && o < 0xc800)
        {
            uint16_t *p = &m.ram[(o - 0x8000) >> 1];
            rc_m68k_log(p);
            combine(p, v, mask);
        }
        break;
    }
    default:
        break;
    }
}

void RC_HOT(rc_m68k_write16_slow)(unsigned a, unsigned v)
{
    RC_PROF_START(t0);
    write_slow(a, v & 0xffff, 0xffff);
    RC_PROF_ADD(12, t0);
}

void RC_HOT(rc_m68k_write8_slow)(unsigned a, unsigned v)
{
    RC_PROF_START(t0);
    v &= 0xff;
    if (a & 1)
        write_slow(a & ~1u, v, 0x00ff);
    else
        write_slow(a, v << 8, 0xff00);
    RC_PROF_ADD(12, t0);
}

/* ---------------------------------------------------------------------------
 * Life cycle
 * ------------------------------------------------------------------------ */

void rc_init(rc_fmt_t fmt, int samplerate)
{
    m.fmt = fmt;
    m.samplerate = samplerate;
    m.set = -1;
    for (int p = 0; p < 256; p++)
        rc_fetch_page[p] = zero_page;
    rc_video_init();
}

int rc_start(rc_set_id_t set, int variant, const uint8_t *const *parts, const uint32_t *part_sizes,
             rc_alloc_fn fast, rc_alloc_fn slow)
{
    (void)slow;
    if ((int)set < 0 || set >= RC_SET_COUNT || variant < 0 || variant >= rc_sets[set].nvariants)
        return 0;
    m.set = -1;
    m.fast_bytes = 0;
    for (int p = 0; p < RC_P_COUNT; p++)
    {
        m.part[p] = parts[p];
        m.part_size[p] = part_sizes[p];
    }

    /* the hottest pages of the program ROM, copied into SRAM */
    for (int i = 0; i < 96; i++)
        hot_copy[i] = NULL;
    for (int i = 0; i < nhot; i++)
    {
        const uint32_t ro = (uint32_t)hot_pages[i] << 12;
        if (ro + 4096 > part_sizes[RC_P_MAIN])
            continue;
        uint16_t *copy = fast ? (uint16_t *)fast(4096) : NULL;
        if (!copy)
            break;
        memcpy(copy, parts[RC_P_MAIN] + ro, 4096);
        hot_copy[ro >> 12] = copy;
        m.fast_bytes += 4096;
    }

    uint8_t dips[RC_DIP_PORTS];
    rc_dip_defaults(set, variant, dips);
    rc_set_dips(dips);
    m.set = set;
    m.variant = variant;

    static int cpu_done;
    if (!cpu_done)
    {
        m68k_init();
        m68k_set_cpu_type(M68K_CPU_TYPE_68000);
        cpu_done = 1;
    }
    rc_sub_start(parts[RC_P_SUB], part_sizes[RC_P_SUB]);
    rc_sound_start();
    rc_reset();
    return 1;
}

int rc_running(void)
{
    return m.set;
}

uint32_t rc_fast_bytes(void)
{
    return m.fast_bytes;
}

const rc_stats_t *rc_stats(void)
{
    m.stats.main_pc = m68k_get_reg(NULL, M68K_REG_PC);
    m.stats.sub_pc = rc_sub_pc();
    m.stats.sound_pc = rc_sound_pc();
    extern uint32_t rc_m68k_spins;
    m.stats.m68k_spins = rc_m68k_spins;
    return &m.stats;
}

void rc_set_dips(const uint8_t *ports)
{
    for (int p = 0; p < RC_DIP_PORTS; p++)
        m.dsw[p] = ports[p];
}

void rc_reset(void)
{
    if (m.set < 0)
        return;
    memset(m.ram, 0, sizeof(m.ram));
    memset(m.sprbuf, 0, sizeof(m.sprbuf));
    memset(m.extra_ram, 0, sizeof(m.extra_ram));
    memset(m.pf, 0, sizeof(m.pf));
    memset(m.vram0, 0, sizeof(m.vram0));
    memset(m.vram1, 0, sizeof(m.vram1));
    memset(m.vram2, 0, sizeof(m.vram2));
    memset(m.pal, 0, sizeof(m.pal));
    memset(m.pal_ext, 0, sizeof(m.pal_ext));
    memset(m.mbox, 0, sizeof(m.mbox));
    m.intl = m.intr = 0;
    m.pri = 0;
    m.to_sound = 0;
    m.palette_dirty = 1;
    m.nevents = 0;
    m.frame = 0;
    done = debt = 0;
    irq_lines = 0;
    memset(&m.stats, 0, sizeof(m.stats));
    map_pages();
    rc_video_reset();
    rc_sub_reset();
    m68k_set_irq(0);
    m68k_pulse_reset();
}

/* ---------------------------------------------------------------------------
 * Running
 * ------------------------------------------------------------------------ */

/* The 68000 and the HuC6280 in turn up to cycle `target` of the frame. */
static void RC_HOT(run_to)(int32_t target)
{
    while (done < target)
    {
        int32_t next = done + RC_SUB_SLICE;
        if (next > target)
            next = target;
        while (done < next)
        {
            RC_PROF_START(t0);
            done += m68k_execute(next - done);
            RC_PROF_ADD(11, t0);
        }
        rc_sub_run_to((uint32_t)done);
    }
}

void RC_HOT(rc_run_frame)(uint32_t inputs)
{
    if (m.set < 0)
        return;
    m.inputs = inputs;
    m.nevents = 0;
    RC_PROF_START(t0);

    /* the start of vblank: IRQ 6, held until acknowledged */
    rc_sub_frame_start();
    irq_lines |= 1 << 6;
    update_irq();
    m.stats.main_irqs++;

    done = debt;
    /* the end of vblank ends a run: the vblank bit is the same within one */
    run_to(RC_VBLANK_CYCLES);
    run_to(RC_MAIN_PER_FRAME);
    rc_sub_run_to(RC_MAIN_PER_FRAME);
    debt = done - RC_MAIN_PER_FRAME;
    m.frame++;
    RC_PROF_ADD(0, t0);
    if (m.nevents > (int)m.stats.max_events)
        m.stats.max_events = (uint32_t)m.nevents;
}

int rc_take_events(const rc_event_t **events)
{
    *events = m.events;
    return m.nevents;
}
