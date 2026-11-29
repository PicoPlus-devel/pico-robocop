// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
/*
 * Rockwell R65C02 CPU core: the CMOS 6502 with the Rockwell bit instructions
 * (RMB, SMB, BBR, BBS) and WAI/STP, as MAME's r65c02_device.
 *
 * A port of MAME's src/devices/cpu/m6502 (m6502.cpp, w65c02.cpp,
 * r65c02.cpp and the opcode lists om6502.lst, ow65c02.lst, dr65c02.lst;
 * MAME commit ea0662dec1316990a89ded890d4f6a11bb24797e) to plain C. The
 * instruction bodies are generated from MAME's lists by tools/r65c02gen.py
 * (r65c02_ops.h). Instruction semantics, decimal mode, every bus access in
 * MAME's order (dummy reads included), the cycles (one per access) and the
 * interrupt logic are MAME's. Dropped: the device framework, save states,
 * the debugger, the SYNC output, the RDY and SO inputs, the APU IRQ line
 * (NES), and the interrupt acknowledge callback (HOLD_LINE).
 *
 * Cycles are CPU cycles (one bus access each). An instruction always runs
 * to its end, the budget is checked between instructions, and the overshoot
 * is carried into the next r65c02_run() through icount.
 *
 * A step ends with the opcode fetch of the next instruction, as MAME's
 * instruction handlers do. The interrupt decision for that fetch (MAME's
 * prefetch_end()) is made at the start of the next step, so an input line
 * changed between two runs is seen there exactly as MAME sees a change at
 * that cycle.
 *
 * Use: r65c02_init(), fill in read, write and user, then run. The first step
 * after r65c02_init() or r65c02_reset() is the reset sequence (MAME's
 * reset_c: 8 cycles, ending with the first opcode fetch at the reset vector).
 */
#ifndef R65C02_H
#define R65C02_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The board build defines M6502_HOT to place the hot code in SRAM (for
 * example __not_in_flash_func), and M6502_RODATA for read-only tables. */
#ifndef M6502_HOT
#define M6502_HOT(f) f
#endif
#ifndef M6502_RODATA
#define M6502_RODATA
#endif

/* r65c02_t.state: where the next step starts */
enum
{
    R65C02_ST_FETCHED = 0, /* an opcode was fetched: decide on interrupts, then execute it */
    R65C02_ST_CLI,         /* as FETCHED, then clear I (CLI changes I after the decision) */
    R65C02_ST_SEI,         /* as FETCHED, then set I */
    R65C02_ST_PLP,         /* as FETCHED, then P = plp_p */
    R65C02_ST_WAI,         /* in WAI: waiting for NMI or IRQ (taken or not) */
    R65C02_ST_STP,         /* stopped by STP until a reset */
    R65C02_ST_RESET        /* the reset sequence is next */
};

typedef struct r65c02
{
    /* registers (MAME's m_PC, m_NPC, m_PPC, m_SP, m_A, m_X, m_Y, m_P, m_IR) */
    uint16_t pc;  /* program counter; at a step boundary, the address of the fetched opcode */
    uint16_t npc; /* address of the next instruction */
    uint16_t ppc; /* address of the instruction executed last */
    uint16_t sp;  /* stack pointer, 0100-01FF */
    uint8_t a, x, y;
    uint8_t p;  /* N V 1 B D I Z C; bits 5 and 4 always read 1 */
    uint8_t ir; /* the fetched opcode */

    /* input lines */
    uint8_t irq_state;   /* IRQ line asserted (level) */
    uint8_t nmi_state;   /* NMI line asserted */
    uint8_t nmi_pending; /* NMI edge seen, not yet taken */

    /* execution state */
    uint8_t state;    /* R65C02_ST_* */
    uint8_t plp_p;    /* the P that PLP sets after the decision */
    uint8_t stepping; /* in r65c02_step(): WAI/STP use one cycle */
    uint8_t started;  /* has run: NMI edges are accepted (MAME's total_cycles() != 0) */

    /* time */
    uint32_t cycles; /* cycles since r65c02_init(), wrapping; inside a callback, the cycle of that access */
    uint32_t target; /* the value of cycles at which the current run ends */
    int32_t icount;  /* cycles left in the current run; may end negative */

    /* the board. Both callbacks must be set. */
    uint8_t (*read)(void *user, uint16_t addr);
    void (*write)(void *user, uint16_t addr, uint8_t data);
    void *user;
    /* pico-robocop: 256-byte pages read (and written) directly, without the
     * callbacks: plain ROM and RAM only (NULL: the callback) */
    const uint8_t *rd_page[256];
    uint8_t *wr_page[256];
} r65c02_t;

/* MAME's init(): the power-on values (A=00, X=80, Y=00, P=36, SP=0100,
 * PC=0000), lines clear, the reset sequence next, cycles and icount 0. The
 * callbacks are left NULL for the caller to fill in. */
void r65c02_init(r65c02_t *cpu);

/* MAME's device_reset(): the reset sequence is next (an instruction in
 * progress, a pending interrupt decision and WAI/STP are abandoned) and a
 * pending NMI is dropped. Registers, the input lines and icount are kept. */
void r65c02_reset(r65c02_t *cpu);

/* Runs for at least `cycles` cycles: whole instructions until the budget is
 * used up. The overshoot (at most 7 cycles) is carried into the next call
 * through icount. In WAI or STP, the rest of the budget is used up. */
void r65c02_run(r65c02_t *cpu, int cycles);

/* One step: the interrupt decision for the fetched opcode, then one
 * instruction (or the interrupt entry) up to and including the next opcode
 * fetch; while in WAI or STP, one cycle. Returns the cycles used, which are
 * also taken off icount. */
int r65c02_step(r65c02_t *cpu);

/* Input lines, state 0 = clear, else asserted. IRQ is a level; NMI acts on
 * a rising edge (not at cycle 0, as MAME). They may be called between runs,
 * and from inside the read/write callbacks: a change made in the callback of
 * an access takes effect right after that access, which is where MAME
 * applies a change at that cycle (a change made by the access itself, or
 * one due at that cycle). */
void r65c02_set_irq_line(r65c02_t *cpu, int state);
void r65c02_set_nmi_line(r65c02_t *cpu, int state);

/* Cycles since r65c02_init(). Inside a read/write callback this is the
 * cycle of that access (the cycles before it): the access happens
 * r65c02_cycles() cycles after r65c02_init(). */
static inline uint32_t r65c02_cycles(const r65c02_t *cpu)
{
    return cpu->cycles;
}

/* the address of the next instruction (in WAI/STP, of that instruction) */
static inline uint16_t r65c02_get_pc(const r65c02_t *cpu)
{
    return cpu->npc;
}

#ifdef __cplusplus
}
#endif

#endif
