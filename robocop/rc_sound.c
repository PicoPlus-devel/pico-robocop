/*
 * RoboCop: the sound board, after MAME's dataeast/dec0.cpp (dec0_s_map and
 * the dec0 machine config; license BSD-3-Clause, Bryan McPhail).
 *
 * Sound CPU (R65C02, 12 MHz / 8 = 1.5 MHz):
 *   0000-07ff  RAM
 *   0800-0801  YM2203 (1.5 MHz)
 *   1000-1001  YM3812 (3 MHz)
 *   3000  (r)  the latch the main CPU writes; the read takes its NMI back
 *   3800       OKI6295 (1 MHz, pin 7 high)
 *   8000-ffff  ROM
 * Interrupts: NMI while the latch holds a byte not read yet (MAME's
 * generic_latch_8 data_pending), IRQ from the YM3812's timers (the YM2203's
 * IRQ is wired too, but only Bandit programs it). The program writes the FM
 * chips through one routine and never reads their status; its tempo is the
 * YM3812's timer interrupt.
 *
 * The main CPU only ever reaches this board through the latch, so the board
 * runs a frame at a time after the main CPU, from that frame's writes,
 * timestamped in main CPU cycles (20 to 3 of the 65C02's). That is exact,
 * and lets the board run on core1 a frame behind.
 *
 * The YM3812's timers are kept here (emu8950 has none): a run of the 65C02
 * ends at the next timer overflow, where the flag and the IRQ are raised.
 * The chips are rendered up to the 65C02's current cycle (the cycle of the
 * access, r65c02_cycles) before each write.
 *
 * MAME's mix into one speaker: the YM2203's three SSG channels at 0.81, its
 * FM at 0.32, the YM3812 at 0.32, the OKI6295 at 0.66.
 *
 * The output keeps the chips' pitch: a frame of the board (1 / 57.44 s) is
 * played in a frame of the display (1 / 60 s), so the music is 4.5% faster
 * in tempo, not in pitch.
 *
 * From pico-1943's c1943_sound.c and pico-ddragon's dd_sound.cpp.
 */
#include "rc_internal.h"

#include "emu8950.h"
#include "oki6295.h"
#include "r65c02.h"
#include "ym2203.h"

#define YM2203_CLOCK 1500000
#define YM3812_CLOCK 3000000
#define OKI_CLOCK 1000000

/* The YM2203's FM is made at half the output rate and doubled by linear
 * interpolation (its own rate is 1.5 MHz / 72 = 20833 Hz); the YM3812 at its
 * own rate, 3 MHz / 72 = 41667 Hz, and stepped to the output rate. */
#define FM_DIV 2
#define OPL_RATE (YM3812_CLOCK / 72)

/* MAME's levels, of the chips' own full scale: fm.cpp's 16 bits for the FM,
 * 16382 for an SSG channel at full volume, emu8950's 16 bits for the YM3812,
 * the OKI6295 as oki6295_render gives it (x 32768) */
#define FM_GAIN_Q8 82     /* 0.32 */
#define SSG_GAIN_Q15 26542 /* 0.81 */
#define OPL_GAIN_Q8 161 /* 0.32 of ymfm, which is 1.97 times emu8950 (its fast form; the same notes) */
#define OKI_GAIN_Q8 101   /* 0.66, x 0.6 (see MUSIC_Q8) */

/* MAME's levels give the music (the YM2203 and the YM3812) half the loudness
 * of the OKI6295's effects; heard on the board, the music was too soft: it
 * gets 2 times MAME's level, the effects 0.6 times (then about as loud as
 * each other; the mix peaks at 27900 in attract and play) */
#define MUSIC_Q8 512

/* the whole mix, in Q8 */
#define MASTER_Q8 256

#define MAX_FM_CHUNK 64

/* The YM3812's timer steps in 65C02 cycles: timer 1 counts every 4 x 72
 * clocks of the chip, timer 2 every 16 x 72, and the chip's clock is twice
 * the CPU's. */
#define OPL_T1_STEP 144
#define OPL_T2_STEP 576

typedef struct
{
    r65c02_t cpu;
    uint8_t ram[0x800];
    const uint8_t *rom; /* the 65C02's 64 KB */
    uint8_t latch;
    uint8_t latch_full; /* written and not read yet: the NMI */

    ym2203_t ym;
    OPL *opl;
    oki6295_t oki;

    /* the YM3812's address, timers and status */
    uint8_t opl_addr;
    uint8_t t1, t2, opl_ctrl, opl_status;
    uint8_t t1_on, t2_on;
    uint32_t t1_due, t2_due; /* the 65C02 cycle of the next overflow */

    /* the frame being made */
    uint32_t frame_base; /* the 65C02's cycle at the start of the frame */
    int32_t *acc;        /* the mix of the frame so far */
    int nout, pos;       /* samples in the frame, and made so far */

    /* the YM2203 FM's interpolation */
    int32_t fm_prev, fm_cur;
    int fm_half;
    /* the YM3812's step to the output rate: 16.16 position between its last
     * two samples */
    uint32_t opl_pos, opl_step;
    int32_t opl_prev, opl_cur;
} sound_t;

static sound_t snd;

/* RC_SND_HASH: a checksum of each chip's output and of the commands, printed
 * every 60 frames, to compare the board with the host harness */
#ifndef RC_SND_HASH
#define RC_SND_HASH 0
#endif
#if RC_SND_HASH
#include <stdio.h>
static uint32_t hash_ev, hash_ssg, hash_fm, hash_opl, hash_oki;
#define SND_HASH(h, v) ((h) = ((h) ^ (uint32_t)(v)) * 16777619u)
#else
#define SND_HASH(h, v) ((void)0)
#endif

/* the host harness: which chips are heard (bit 0 the YM2203's SSG, 1 its FM,
 * 2 the YM3812, 3 the OKI6295), and a count of the writes to each */
int rc_snd_mask = 0xf;
uint32_t rc_snd_writes[4];
/* the host harness's log of the YM3812's writes: the output sample they come
 * at (counted from the start), the register and the value; NULL on the
 * board */
void (*rc_opl_log)(uint32_t sample, uint8_t reg, uint8_t value);
/* the host harness's --sndprofile: instructions run per address */
uint32_t *rc_snd_pcs;
static uint32_t frames_made;

/* ---------------------------------------------------------------------------
 * Audio
 * ------------------------------------------------------------------------ */

/* Renders the chips into acc up to sample `upto` of the frame. */
static void RC_HOT(render_upto)(int upto)
{
    if (upto > snd.nout)
        upto = snd.nout;
    int n = upto - snd.pos;
    if (n <= 0)
        return;
    int32_t *acc = snd.acc + snd.pos;

    /* the SSG, at the output rate */
    RC_PROF_START(t0);
    {
        int16_t ssg[MAX_FM_CHUNK];
        for (int i = 0; i < n;)
        {
            const int k = n - i < MAX_FM_CHUNK ? n - i : MAX_FM_CHUNK;
            for (int j = 0; j < k; j++)
                ssg[j] = 0;
            ym2203_render_ssg(&snd.ym, ssg, k, (rc_snd_mask & 1) ? SSG_GAIN_Q15 : 0);
            for (int j = 0; j < k; j++)
                SND_HASH(hash_ssg, ssg[j]);
            for (int j = 0; j < k; j++)
                acc[i + j] += (ssg[j] * MUSIC_Q8) >> 8;
            i += k;
        }
    }
    /* the FM, at half the output rate */
    {
        int32_t fm[MAX_FM_CHUNK];
        for (int i = 0; i < n;)
        {
            const int left = n - i;
            int need = (left + (snd.fm_half ? 0 : 1)) / 2;
            if (need > MAX_FM_CHUNK)
                need = MAX_FM_CHUNK;
            for (int k = 0; k < need; k++)
                fm[k] = 0;
            if (need)
                ym2203_render_fm(&snd.ym, fm, need, (rc_snd_mask & 2) ? (FM_GAIN_Q8 * MUSIC_Q8) >> 8 : 0);
            for (int k = 0; k < need; k++)
                SND_HASH(hash_fm, fm[k]);
            int f = 0;
            for (; i < n; i++)
            {
                int32_t s;
                if (!snd.fm_half)
                {
                    if (f == need)
                        break;
                    snd.fm_prev = snd.fm_cur;
                    snd.fm_cur = fm[f++];
                    s = (snd.fm_prev + snd.fm_cur) >> 1;
                }
                else
                    s = snd.fm_cur;
                snd.fm_half ^= 1;
                acc[i] += s;
            }
        }
    }
    RC_PROF_ADD(2, t0);

    /* the YM3812 at its own rate, stepped to the output rate: a chunk's
     * samples of the chip made first (OPL_calc_buffer_stereo: without its
     * rate converter emu8950's OPL_calc makes none), exactly as many as the
     * chunk uses */
    RC_PROF_START(t1);
    for (int i = 0; i < n;)
    {
        const int k = n - i < MAX_FM_CHUNK ? n - i : MAX_FM_CHUNK;
        int need = 0;
        uint32_t pos = snd.opl_pos;
        for (int j = 0; j < k; j++)
        {
            while (pos >= 0x10000)
            {
                pos -= 0x10000;
                need++;
            }
            pos += snd.opl_step;
        }
        int32_t chip[MAX_FM_CHUNK + 2]; /* emu8950's two channels, the same */
        if (need)
            OPL_calc_buffer_stereo(snd.opl, chip, (uint32_t)need);
        for (int j = 0; j < need; j++)
            SND_HASH(hash_opl, chip[j]);
        int c = 0;
        for (int j = 0; j < k; j++)
        {
            while (snd.opl_pos >= 0x10000)
            {
                snd.opl_pos -= 0x10000;
                snd.opl_prev = snd.opl_cur;
                snd.opl_cur = (int16_t)(chip[c++] & 0xffff);
            }
            const int32_t f = (int32_t)(snd.opl_pos >> 4); /* 12 bits */
            const int32_t sm = snd.opl_prev + (((snd.opl_cur - snd.opl_prev) * f) >> 12);
            acc[i + j] += (rc_snd_mask & 4) ? (sm * ((OPL_GAIN_Q8 * MUSIC_Q8) >> 8)) >> 8 : 0;
            snd.opl_pos += snd.opl_step;
        }
        i += k;
    }
    RC_PROF_ADD(3, t1);

    /* the OKI6295 */
    RC_PROF_START(t2);
    {
        int32_t a[MAX_FM_CHUNK];
        for (int i = 0; i < n;)
        {
            const int k = n - i < MAX_FM_CHUNK ? n - i : MAX_FM_CHUNK;
            for (int j = 0; j < k; j++)
                a[j] = 0;
            oki6295_render(&snd.oki, a, k);
            for (int j = 0; j < k; j++)
                SND_HASH(hash_oki, a[j]);
            for (int j = 0; j < k; j++)
                acc[i + j] += (rc_snd_mask & 8) ? (a[j] * OKI_GAIN_Q8) >> 8 : 0;
            i += k;
        }
    }
    RC_PROF_ADD(5, t2);
    snd.pos = upto;
}

/* The sample of the frame the 65C02 is at now (in a callback: its access). */
static inline int RC_HOT(sample_now)(void)
{
    const uint32_t cycle = r65c02_cycles(&snd.cpu) - snd.frame_base;
    if ((int32_t)cycle <= 0)
        return 0;
    /* 26112 * 735 fits in 32 bits */
    return (int)((cycle * (uint32_t)snd.nout) / RC_SOUND_PER_FRAME);
}

/* ---------------------------------------------------------------------------
 * The YM3812's timers
 * ------------------------------------------------------------------------ */

static void RC_HOT(opl_update_irq)(void)
{
    const uint8_t was = snd.opl_status & 0x80;
    if (snd.opl_status & 0x60)
        snd.opl_status |= 0x80;
    else
        snd.opl_status &= 0x7f;
    if ((snd.opl_status & 0x80) && !was)
        m.stats.sound_irqs++;
    r65c02_set_irq_line(&snd.cpu, (snd.opl_status & 0x80) != 0);
}

/* the overflows up to cycle `now` */
static void RC_HOT(opl_timers)(uint32_t now)
{
    while (snd.t1_on && (int32_t)(now - snd.t1_due) >= 0)
    {
        if (!(snd.opl_ctrl & 0x40))
            snd.opl_status |= 0x40;
        snd.t1_due += (uint32_t)(256 - snd.t1) * OPL_T1_STEP;
        opl_update_irq();
    }
    while (snd.t2_on && (int32_t)(now - snd.t2_due) >= 0)
    {
        if (!(snd.opl_ctrl & 0x20))
            snd.opl_status |= 0x20;
        snd.t2_due += (uint32_t)(256 - snd.t2) * OPL_T2_STEP;
        opl_update_irq();
    }
}

/* register 2, 3 or 4 written at cycle `now` */
static void RC_HOT(opl_timer_write)(uint8_t reg, uint8_t v, uint32_t now)
{
    switch (reg)
    {
    case 2:
        snd.t1 = v;
        break;
    case 3:
        snd.t2 = v;
        break;
    case 4:
        if (v & 0x80)
        {
            /* IRQ reset: the flags and the IRQ */
            snd.opl_status = 0;
            opl_update_irq();
            break;
        }
        snd.opl_ctrl = v;
        /* a masked timer's flag goes */
        snd.opl_status &= (uint8_t) ~(v & 0x60);
        if ((v & 1) && !snd.t1_on)
            snd.t1_due = now + (uint32_t)(256 - snd.t1) * OPL_T1_STEP;
        if ((v & 2) && !snd.t2_on)
            snd.t2_due = now + (uint32_t)(256 - snd.t2) * OPL_T2_STEP;
        snd.t1_on = v & 1;
        snd.t2_on = (v >> 1) & 1;
        opl_update_irq();
        break;
    }
}

/* ---------------------------------------------------------------------------
 * The 65C02's memory
 * ------------------------------------------------------------------------ */

static uint8_t RC_HOT(s_read)(void *user, uint16_t addr)
{
    (void)user;
    if (addr >= 0x8000)
        return snd.rom[addr];
    if (addr < 0x0800)
        return snd.ram[addr];
    switch (addr)
    {
    case 0x3000:
        /* the latch: the read takes the NMI back (dummy reads too, as MAME) */
        if (snd.latch_full)
        {
            snd.latch_full = 0;
            r65c02_set_nmi_line(&snd.cpu, 0);
        }
        return snd.latch;
    case 0x3800:
        render_upto(sample_now());
        return oki6295_read(&snd.oki);
    case 0x0800: /* the YM2203's status: never busy, no timers */
    case 0x0801:
        return 0;
    case 0x1000: /* the YM3812's status */
        return (uint8_t)(snd.opl_status | 0x06);
    }
    return 0;
}

static void RC_HOT(s_write)(void *user, uint16_t addr, uint8_t value)
{
    (void)user;
    if (addr < 0x0800)
    {
        snd.ram[addr] = value;
        return;
    }
    switch (addr)
    {
    case 0x0800:
        ym2203_write(&snd.ym, 0, value);
        break;
    case 0x0801:
        rc_snd_writes[0]++;
        render_upto(sample_now()); /* a register: up to now with the old value */
        ym2203_write(&snd.ym, 1, value);
        break;
    case 0x1000:
        snd.opl_addr = value;
        break;
    case 0x1001:
    {
        rc_snd_writes[1]++;
        if (rc_opl_log)
            rc_opl_log(frames_made * (uint32_t)snd.nout + (uint32_t)sample_now(), snd.opl_addr, value);
        const uint32_t now = r65c02_cycles(&snd.cpu);
        if (snd.opl_addr >= 2 && snd.opl_addr <= 4)
        {
            opl_timers(now);
            opl_timer_write(snd.opl_addr, value, now);
        }
        else
        {
            render_upto(sample_now());
            OPL_writeReg(snd.opl, snd.opl_addr, value);
        }
        break;
    }
    case 0x3800:
        rc_snd_writes[2]++;
        render_upto(sample_now());
        oki6295_write(&snd.oki, value);
        break;
    }
}

/* ---------------------------------------------------------------------------
 * Life cycle
 * ------------------------------------------------------------------------ */

uint32_t rc_sound_pc(void)
{
    return r65c02_get_pc(&snd.cpu);
}

void rc_sound_start(void)
{
    snd.rom = m.part[RC_P_SOUND];
    ym2203_init(&snd.ym, YM2203_CLOCK, (uint32_t)(m.samplerate / FM_DIV), (uint32_t)m.samplerate);
    if (!snd.opl)
        snd.opl = OPL_new(YM3812_CLOCK, OPL_RATE);
    oki6295_init(&snd.oki, m.part[RC_P_OKI], m.part_size[RC_P_OKI], OKI_CLOCK, 1, (uint32_t)m.samplerate);
    snd.opl_step = (uint32_t)(((uint64_t)OPL_RATE << 16) / (uint32_t)m.samplerate);
    rc_sound_reset();
}

void rc_sound_reset(void)
{
    memset(snd.ram, 0, sizeof(snd.ram));
    snd.latch = 0;
    snd.latch_full = 0;
    r65c02_t *cpu = &snd.cpu;
    r65c02_init(cpu);
    cpu->read = s_read;
    cpu->write = s_write;
    cpu->user = NULL;
    /* the ROM and the RAM read and written directly */
    for (int pg = 0; pg < 8; pg++)
    {
        cpu->rd_page[pg] = &snd.ram[pg << 8];
        cpu->wr_page[pg] = &snd.ram[pg << 8];
    }
    for (int pg = 0x80; pg < 0x100; pg++)
        cpu->rd_page[pg] = &snd.rom[pg << 8];
    r65c02_reset(cpu);
    snd.frame_base = r65c02_cycles(cpu);
    ym2203_reset(&snd.ym);
    OPL_reset(snd.opl);
    oki6295_reset(&snd.oki);
    snd.opl_addr = 0;
    snd.t1 = snd.t2 = snd.opl_ctrl = snd.opl_status = 0;
    snd.t1_on = snd.t2_on = 0;
    snd.fm_prev = snd.fm_cur = 0;
    snd.fm_half = 0;
    snd.opl_pos = 0x10000;
    snd.opl_prev = snd.opl_cur = 0;
}

/* ---------------------------------------------------------------------------
 * A frame
 * ------------------------------------------------------------------------ */

/* The 65C02 up to its cycle `target`, each run ending at the YM3812's next
 * timer overflow, where the IRQ is raised. */
static void RC_HOT(run_until)(uint32_t target)
{
    r65c02_t *cpu = &snd.cpu;
    while ((int32_t)(target - r65c02_cycles(cpu)) > 0)
    {
        uint32_t end = target;
        if (snd.t1_on && (int32_t)(snd.t1_due - end) < 0)
            end = snd.t1_due;
        if (snd.t2_on && (int32_t)(snd.t2_due - end) < 0)
            end = snd.t2_due;
        const int32_t n = (int32_t)(end - r65c02_cycles(cpu));
#ifndef PICO_ON_DEVICE
        if (rc_snd_pcs && n > 0)
        {
            /* the host harness's profile: instruction by instruction */
            cpu->icount += n;
            while (cpu->icount > 0)
            {
                rc_snd_pcs[cpu->pc]++;
                r65c02_step(cpu);
            }
        }
        else
#endif
        if (n > 0)
            r65c02_run(cpu, n);
        opl_timers(r65c02_cycles(cpu));
    }
}

void RC_HOT(rc_sound_frame)(const rc_event_t *events, int nevents, int16_t *audio, int n)
{
    RC_PROF_START(t0);
    static int32_t acc[1024];
    if (n > 1024)
        n = 1024;
    for (int i = 0; i < n; i++)
        acc[i] = 0;
    snd.acc = acc;
    snd.nout = n;
    snd.pos = 0;

    if (m.set >= 0)
    {
        for (int e = 0; e < nevents; e++)
        {
            const uint32_t at = snd.frame_base + events[e].cycle * 3 / 20;
            SND_HASH(hash_ev, events[e].cycle);
            SND_HASH(hash_ev, events[e].kind);
            SND_HASH(hash_ev, events[e].value);
            run_until(at);
            if (events[e].kind == RC_EV_LATCH)
            {
                snd.latch = events[e].value;
                if (!snd.latch_full)
                {
                    snd.latch_full = 1;
                    r65c02_set_nmi_line(&snd.cpu, 1);
                }
            }
        }
        run_until(snd.frame_base + RC_SOUND_PER_FRAME);
        render_upto(n);
        snd.frame_base += RC_SOUND_PER_FRAME;
        frames_made++;
#if RC_SND_HASH
        if (frames_made % 60 == 0)
        {
            printf("sndhash %lu ev %08lx ssg %08lx fm %08lx opl %08lx oki %08lx\n", (unsigned long)frames_made,
                   (unsigned long)hash_ev, (unsigned long)hash_ssg, (unsigned long)hash_fm, (unsigned long)hash_opl,
                   (unsigned long)hash_oki);
            hash_ev = hash_ssg = hash_fm = hash_opl = hash_oki = 0;
        }
#endif
    }

    for (int i = 0; i < n; i++)
    {
        int32_t s = (acc[i] * MASTER_Q8) >> 8;
        if (s > 32767)
            s = 32767;
        else if (s < -32768)
            s = -32768;
        audio[2 * i] = audio[2 * i + 1] = (int16_t)s;
    }
    RC_PROF_ADD(1, t0);
}
