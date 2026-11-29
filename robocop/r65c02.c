// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
/*
 * Rockwell R65C02 CPU core, ported from MAME's src/devices/cpu/m6502
 * (m6502.cpp, w65c02.cpp, r65c02.cpp; MAME commit
 * ea0662dec1316990a89ded890d4f6a11bb24797e). See r65c02.h. The instruction
 * bodies are r65c02_ops.h, generated from MAME's opcode lists by
 * tools/r65c02gen.py.
 */
#include "rc_port.h" /* pico-robocop: M6502_HOT, M6502_RODATA on the board */
#include "r65c02.h"

#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;

#if defined(__GNUC__)
#define R65C02_INLINE static inline __attribute__((always_inline))
#else
#define R65C02_INLINE static inline
#endif

enum
{
    ST_FETCHED = R65C02_ST_FETCHED,
    ST_CLI = R65C02_ST_CLI,
    ST_SEI = R65C02_ST_SEI,
    ST_PLP = R65C02_ST_PLP,
    ST_WAI = R65C02_ST_WAI,
    ST_STP = R65C02_ST_STP,
    ST_RESET = R65C02_ST_RESET
};

/* flags, as m6502_device */
#define F_N 0x80
#define F_V 0x40
#define F_E 0x20
#define F_B 0x10
#define F_D 0x08
#define F_I 0x04
#define F_Z 0x02
#define F_C 0x01

/* ---------------------------------------------------------------------------
 * The bus: one cycle per access. During the callback, cpu->cycles is the
 * cycle of the access; it is counted when the access is done (MAME's
 * m_icount-- after the access).
 * ------------------------------------------------------------------------ */

/* pico-robocop: one function each, not inlined at every access of the
 * generated instructions (that doubled their size, in SRAM) */
static __attribute__((noinline)) u8 M6502_HOT(rd)(r65c02_t *cpu, u16 adr)
{
    const u8 *p = cpu->rd_page[adr >> 8];
    u8 v = p ? p[adr & 0xff] : cpu->read(cpu->user, adr);
    cpu->cycles++;
    return v;
}

static __attribute__((noinline)) void M6502_HOT(wr)(r65c02_t *cpu, u16 adr, u8 val)
{
    u8 *p = cpu->wr_page[adr >> 8];
    if (p)
        p[adr & 0xff] = val;
    else
        cpu->write(cpu->user, adr, val);
    cpu->cycles++;
}

#define RD(a) rd(cpu, (u16)(a))
#define WR(a, v) wr(cpu, (u16)(a), (u8)(v))

/* MAME's prefetch() up to the opcode read: prefetch_start() and read_sync().
 * prefetch_end() is done at the start of the next step (exec()). */
#define PREFETCH()                  \
    do                              \
    {                               \
        cpu->npc = cpu->pc;         \
        cpu->ir = RD(cpu->pc);      \
    } while (0)

/* MAME's eat-all-cycles: the rest of the run (MAME's time slice); one cycle
 * in r65c02_step(), as MAME given a one-cycle slice. */
R65C02_INLINE void eat(r65c02_t *cpu)
{
    s32 left = (s32)(cpu->target - cpu->cycles);
    if (cpu->stepping)
        cpu->cycles++;
    else if (left > 0)
        cpu->cycles = cpu->target;
}
#define EAT() eat(cpu)

/* ---------------------------------------------------------------------------
 * m6502_device / w65c02_device helpers
 * ------------------------------------------------------------------------ */

R65C02_INLINE int page_changing(u16 base, int delta)
{
    return ((base + delta) ^ base) & 0xff00;
}
R65C02_INLINE u16 set_l(u16 base, u8 val)
{
    return (u16)((base & 0xff00) | val);
}
R65C02_INLINE u16 set_h(u16 base, u8 val)
{
    return (u16)((base & 0x00ff) | (val << 8));
}

R65C02_INLINE void dec_sp(r65c02_t *cpu)
{
    cpu->sp = set_l(cpu->sp, (u8)(cpu->sp - 1));
}
R65C02_INLINE void inc_sp(r65c02_t *cpu)
{
    cpu->sp = set_l(cpu->sp, (u8)(cpu->sp + 1));
}

R65C02_INLINE void set_nz(r65c02_t *cpu, u8 v)
{
    cpu->p &= (u8)~(F_Z | F_N);
    if (v & 0x80)
        cpu->p |= F_N;
    if (!v)
        cpu->p |= F_Z;
}

static void M6502_HOT(do_adc_d)(r65c02_t *cpu, u8 val)
{
    u8 c = cpu->p & F_C ? 1 : 0;
    cpu->p &= (u8)~(F_N | F_V | F_Z | F_C);
    u8 al = (u8)((cpu->a & 15) + (val & 15) + c);
    if (al > 9)
        al += 6;
    u8 ah = (u8)((cpu->a >> 4) + (val >> 4) + (al > 15));
    if (!(u8)(cpu->a + val + c))
        cpu->p |= F_Z;
    else if (ah & 8)
        cpu->p |= F_N;
    if (~(cpu->a ^ val) & (cpu->a ^ (ah << 4)) & 0x80)
        cpu->p |= F_V;
    if (ah > 9)
        ah += 6;
    if (ah > 15)
        cpu->p |= F_C;
    cpu->a = (u8)((ah << 4) | (al & 15));
}

R65C02_INLINE void do_adc_nd(r65c02_t *cpu, u8 val)
{
    u16 sum;
    sum = (u16)(cpu->a + val + (cpu->p & F_C ? 1 : 0));
    cpu->p &= (u8)~(F_N | F_V | F_Z | F_C);
    if (!(u8)sum)
        cpu->p |= F_Z;
    else if ((int8_t)sum < 0)
        cpu->p |= F_N;
    if (~(cpu->a ^ val) & (cpu->a ^ sum) & 0x80)
        cpu->p |= F_V;
    if (sum & 0xff00)
        cpu->p |= F_C;
    cpu->a = (u8)sum;
}

R65C02_INLINE void do_adc(r65c02_t *cpu, u8 val)
{
    if (cpu->p & F_D)
        do_adc_d(cpu, val);
    else
        do_adc_nd(cpu, val);
}

R65C02_INLINE void do_cmp(r65c02_t *cpu, u8 val1, u8 val2)
{
    cpu->p &= (u8)~(F_N | F_Z | F_C);
    u16 r = (u16)(val1 - val2);
    if (!r)
        cpu->p |= F_Z;
    else if ((int8_t)r < 0)
        cpu->p |= F_N;
    if (!(r & 0xff00))
        cpu->p |= F_C;
}

R65C02_INLINE void do_sbc_nd(r65c02_t *cpu, u8 val)
{
    u16 diff = (u16)(cpu->a - val - (cpu->p & F_C ? 0 : 1));
    cpu->p &= (u8)~(F_N | F_V | F_Z | F_C);
    if (!(u8)diff)
        cpu->p |= F_Z;
    else if ((int8_t)diff < 0)
        cpu->p |= F_N;
    if ((cpu->a ^ val) & (cpu->a ^ diff) & 0x80)
        cpu->p |= F_V;
    if (!(diff & 0xff00))
        cpu->p |= F_C;
    cpu->a = (u8)diff;
}

/* w65c02_device::do_sbc_cd(): SBC allows interdigit carry from decimal
 * adjustment on 65C02; N and Z are set by the instruction afterwards */
static void M6502_HOT(do_sbc_cd)(r65c02_t *cpu, u8 val)
{
    u8 c = cpu->p & F_C ? 0 : 1;
    cpu->p &= (u8)~(F_N | F_V | F_Z | F_C);
    u16 diff = (u16)(cpu->a - val - c);
    u8 al = (u8)((cpu->a & 15) - (val & 15) - c);
    u8 ah = (u8)((cpu->a >> 4) - (val >> 4) - ((int8_t)al < 0));
    if ((cpu->a ^ val) & (cpu->a ^ diff) & 0x80)
        cpu->p |= F_V;
    if (!(diff & 0xff00))
        cpu->p |= F_C;
    cpu->a = (u8)((ah << 4) | (al & 15));
    if ((int8_t)al < 0)
        cpu->a -= 6;
    if ((int8_t)ah < 0)
        cpu->a -= 0x60;
}

R65C02_INLINE void do_sbc_c(r65c02_t *cpu, u8 val)
{
    if (cpu->p & F_D)
        do_sbc_cd(cpu, val);
    else
        do_sbc_nd(cpu, val);
}

R65C02_INLINE void do_bit(r65c02_t *cpu, u8 val)
{
    cpu->p &= (u8)~(F_N | F_Z | F_V);
    u8 r = cpu->a & val;
    if (!r)
        cpu->p |= F_Z;
    if (val & 0x80)
        cpu->p |= F_N;
    if (val & 0x40)
        cpu->p |= F_V;
}

R65C02_INLINE u8 do_asl(r65c02_t *cpu, u8 v)
{
    cpu->p &= (u8)~(F_N | F_Z | F_C);
    u8 r = (u8)(v << 1);
    if (!r)
        cpu->p |= F_Z;
    else if ((int8_t)r < 0)
        cpu->p |= F_N;
    if (v & 0x80)
        cpu->p |= F_C;
    return r;
}

R65C02_INLINE u8 do_lsr(r65c02_t *cpu, u8 v)
{
    cpu->p &= (u8)~(F_N | F_Z | F_C);
    if (v & 1)
        cpu->p |= F_C;
    v >>= 1;
    if (!v)
        cpu->p |= F_Z;
    return v;
}

R65C02_INLINE u8 do_ror(r65c02_t *cpu, u8 v)
{
    int c = cpu->p & F_C;
    cpu->p &= (u8)~(F_N | F_Z | F_C);
    if (v & 1)
        cpu->p |= F_C;
    v >>= 1;
    if (c)
        v |= 0x80;
    if (!v)
        cpu->p |= F_Z;
    else if ((int8_t)v < 0)
        cpu->p |= F_N;
    return v;
}

R65C02_INLINE u8 do_rol(r65c02_t *cpu, u8 v)
{
    int c = cpu->p & F_C;
    cpu->p &= (u8)~(F_N | F_Z | F_C);
    if (v & 0x80)
        cpu->p |= F_C;
    v = (u8)(v << 1);
    if (c)
        v |= 0x01;
    if (!v)
        cpu->p |= F_Z;
    else if ((int8_t)v < 0)
        cpu->p |= F_N;
    return v;
}

#include "r65c02_ops.h"

/* ---------------------------------------------------------------------------
 * Execution
 * ------------------------------------------------------------------------ */

/* One step. MAME's execute_run() resumes an instruction that stopped on its
 * opcode fetch with prefetch_end() and the code after prefetch(), then
 * starts the next instruction (m_PPC = m_NPC, m_inst_state = m_IR). */
static void M6502_HOT(exec)(r65c02_t *cpu)
{
    int irq_taken = 0;
    u8 st = cpu->state;

    if (st > ST_PLP)
    {
        if (st == ST_WAI)
            exec_wai(cpu);
        else if (st == ST_STP)
            EAT();
        else
        {
            cpu->state = ST_FETCHED;
            exec_reset(cpu);
        }
        return;
    }

    /* w65c02_device::prefetch_end() (m_inhibit_interrupts is never set on
     * the R65C02) */
    if (cpu->nmi_pending || (cpu->irq_state && !(cpu->p & F_I)))
    {
        irq_taken = 1;
        cpu->ir = 0x00;
    }
    else
        cpu->pc++;

    /* what CLI, SEI and PLP do after prefetch() */
    if (st != ST_FETCHED)
    {
        if (st == ST_CLI)
            cpu->p &= (u8)~F_I;
        else if (st == ST_SEI)
            cpu->p |= F_I;
        else
            cpu->p = cpu->plp_p;
        cpu->state = ST_FETCHED;
    }

    cpu->ppc = cpu->npc;
    exec_op(cpu, irq_taken);
}

void r65c02_init(r65c02_t *cpu)
{
    /* m6502_device::init() */
    memset(cpu, 0, sizeof(*cpu));
    cpu->a = 0x00;
    cpu->x = 0x80;
    cpu->y = 0x00;
    cpu->p = 0x36;
    cpu->sp = 0x0100;
    cpu->state = ST_RESET;
}

void r65c02_reset(r65c02_t *cpu)
{
    /* m6502_device::device_reset(): m_inst_state = STATE_RESET with
     * m_inst_substate = 0, m_nmi_pending = false (m_irq_taken, the sampled
     * flags and SYNC have no counterpart here) */
    cpu->state = ST_RESET;
    cpu->nmi_pending = 0;
}

void M6502_HOT(r65c02_run)(r65c02_t *cpu, int cycles)
{
    cpu->icount += cycles;
    if (cpu->icount <= 0)
        return;
    cpu->target = cpu->cycles + (u32)cpu->icount;
    cpu->stepping = 0;
    do
    {
#ifndef R65C02_NO_IDLE_SKIP
        const u32 before = cpu->cycles;
#endif
        exec(cpu);
#ifndef R65C02_NO_IDLE_SKIP
        /* pico-robocop: a JMP to itself (RoboCop's sound program waits for
         * its interrupts in one) repeats unchanged, its accesses those of
         * the program, until an interrupt is taken; nothing raises one in a
         * run when none is pending now (the board changes the lines between
         * runs). Its turns to the end of the run pass at once, ending where
         * stepping them would. Only once it has run a turn: its state is
         * then what every turn leaves. */
        if (cpu->state == ST_FETCHED && cpu->ir == 0x4c && cpu->ppc == cpu->pc && !cpu->nmi_pending &&
            !(cpu->irq_state && !(cpu->p & F_I)))
        {
            const s32 left = (s32)(cpu->target - cpu->cycles);
            const u32 period = cpu->cycles - before;
            if (left > 0 && period > 0 &&
                ((u16)cpu->read(cpu->user, (u16)(cpu->pc + 1)) | (u16)(cpu->read(cpu->user, (u16)(cpu->pc + 2)) << 8)) ==
                    cpu->pc)
            {
                const u32 turns = ((u32)left + period - 1) / period;
                cpu->cycles += turns * period;
            }
        }
#endif
    } while ((s32)(cpu->target - cpu->cycles) > 0);
    cpu->icount = (s32)(cpu->target - cpu->cycles);
    cpu->started = 1;
}

int r65c02_step(r65c02_t *cpu)
{
    u32 start = cpu->cycles;
    cpu->target = start + 1;
    cpu->stepping = 1;
    exec(cpu);
    cpu->stepping = 0;
    int used = (int)(cpu->cycles - start);
    cpu->icount -= used;
    cpu->started = 1;
    return used;
}

/* m6502_device::execute_set_input() */
void r65c02_set_irq_line(r65c02_t *cpu, int state)
{
    cpu->irq_state = state != 0;
}

void r65c02_set_nmi_line(r65c02_t *cpu, int state)
{
    /* don't accept NMI edge at exactly the same time RESET is cleared */
    if (!cpu->nmi_state && state && (cpu->started || cpu->cycles))
        cpu->nmi_pending = 1;
    cpu->nmi_state = state != 0;
}
