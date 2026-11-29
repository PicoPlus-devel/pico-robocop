/*
 * RoboCop: the HuC6280 sub CPU, the protection, after MAME's
 * dataeast/dec0.cpp (robocop_state::sub_map, the robocop machine config;
 * license BSD-3-Clause, Bryan McPhail) and machine/mb8421.cpp (hap, AJR).
 *
 * At 21.477272 MHz / 16 = 1.342 MHz, its program a 512-byte PROM at 0x1e00
 * of its ROM. Its physical map:
 *   000000-00ffff  ROM (the PROM; the rest reads 0)
 *   1f0000-1f1fff  RAM
 *   1f2000-1f27ff  the MB8421 dual-port RAM, the right side
 * Its IRQ1 is the MB8421's INTR: raised when the 68000 writes the last byte
 * (0x7ff), taken back when the HuC6280 reads it. Writing byte 0x7fe raises
 * INTL, the 68000's IRQ 4, which the 68000's read of that byte takes back
 * (rc.c).
 *
 * It runs in turn with the 68000 (rc.c) and is brought up to the 68000's
 * cycle before the 68000 reaches the MB8421.
 *
 * Waiting. The 68000 uploads the protection's code into the dual-port RAM;
 * the PROM copies it to the HuC6280's RAM and runs it, and between jobs it
 * polls three bytes of the dual-port RAM. Nothing changes those but the
 * 68000's writes. When the core finds such a loop (h6280.c's loop_check:
 * back at its branch target with its state as it was and no effect), the
 * HuC6280 waits instead of running: its slices are only counted. It is
 * brought up to date (catch_up: the whole turns at once, the rest run)
 * before the 68000 writes a byte of the dual-port RAM that it has read since
 * it last ran on from a wait (rc_sub_read_map: the loop reads only such
 * bytes) and before its IRQ line changes; the 68000's reads leave it waiting
 * (rc.c: it changes nothing there meanwhile). Such a write or change, while
 * it runs, voids the turn being checked (an effect): the check spans runs,
 * which in play are often shorter than a turn (each 68000 access to the
 * dual-port RAM ends one). Exact: nothing it reads changes while it waits,
 * and the timer is kept (h6280_burn_turns stops short of its running out).
 */
#include "rc_internal.h"
#include "rc_bus.h" /* rc_m68k_changes */
#include "h6280.h"

static h6280_t RC_RAM_DATA cpu;
static uint8_t RC_RAM_DATA sub_ram[0x2000];
/* the HuC6280's cycle of the frame its last run was given up to: it is at
 * sub_base - icount */
static int32_t sub_base;

static int present;
/* waiting in a loop of `period` clocks, owing `owed` */
static struct
{
    int32_t period, owed;
} wait;
uint8_t rc_sub_waiting;
/* the dual-port RAM's bytes read since the HuC6280 last ran on from a wait,
 * a bit each */
uint8_t RC_RAM_DATA rc_sub_read_map[0x800 / 8];

static int RC_HOT(loop_found)(void *user, int period)
{
    (void)user;
    wait.period = period;
    wait.owed = 0;
    rc_sub_waiting = 1;
    return 1;
}

/* the waiting HuC6280 brought up to date: at its loop's start with icount
 * clocks to run, the whole turns at once (where the timer lets), the rest
 * run */
static void RC_HOT(catch_up)(void)
{
    if (!rc_sub_waiting)
        return;
    RC_PROF_START(t0);
    rc_sub_waiting = 0;
    memset(rc_sub_read_map, 0, sizeof(rc_sub_read_map));
    cpu.icount += wait.owed;
    wait.owed = 0;
    const int turns = (cpu.icount - 1) / wait.period;
    if (turns > 0)
        h6280_burn_turns(&cpu, wait.period, turns);
    cpu.loop_off = 1;
    h6280_run(&cpu, 0);
    cpu.loop_off = 0;
    RC_PROF_ADD(7, t0);
}

static uint8_t RC_HOT(sub_read)(void *user, uint32_t addr)
{
    (void)user;
    if (addr >= 0x1f2000 && addr < 0x1f2800)
    {
        const unsigned o = addr & 0x7ff;
        rc_sub_read_map[o >> 3] |= (uint8_t)(1u << (o & 7));
        if (o == 0x7ff && m.intr)
        {
            m.intr = 0;
            cpu.effects++; /* the loop skip: a read that changes something */
            h6280_set_irq_line(&cpu, H6280_IRQ1_LINE, 0);
        }
        return m.mbox[o];
    }
    return 0;
}

static void RC_HOT(sub_write)(void *user, uint32_t addr, uint8_t data)
{
    (void)user;
    if (addr >= 0x1f2000 && addr < 0x1f2800)
    {
        const unsigned o = addr & 0x7ff;
        m.mbox[o] = data;
        rc_m68k_changes++; /* the 68000 may be polling it */
        if (o == 0x7fe)
        {
            m.intl = 1;
            m.stats.mailbox_sub++;
            rc_set_irq4(1);
        }
    }
}

void rc_sub_start(const uint8_t *rom, uint32_t size)
{
    present = rom != NULL && size >= 0x10000;
    if (!present)
        return;
    h6280_init(&cpu);
    cpu.read = sub_read;
    cpu.write = sub_write;
    cpu.user = NULL;
    cpu.loop_found = loop_found;
    h6280_map(&cpu, 0x000000, 0x10000, rom, NULL);
    h6280_map(&cpu, 0x1f0000, 0x2000, sub_ram, sub_ram);
}

void rc_sub_reset(void)
{
    sub_base = 0;
    memset(&wait, 0, sizeof(wait));
    rc_sub_waiting = 0;
    memset(rc_sub_read_map, 0, sizeof(rc_sub_read_map));
    if (!present)
        return;
    memset(sub_ram, 0, sizeof(sub_ram));
    h6280_reset(&cpu);
}

void rc_sub_frame_start(void)
{
    if (present)
        sub_base -= RC_SUB_PER_FRAME;
}

void RC_HOT(rc_sub_run_to)(uint32_t main_cycle)
{
    if (!present)
        return;
    /* RC_SUB_PER_FRAME / RC_MAIN_PER_FRAME = 2921 / 21760, in 32 bits */
    const int32_t target = (int32_t)((main_cycle * 2921u) / 21760u);
    if (target <= sub_base)
        return;
    if (rc_sub_waiting)
    {
        wait.owed += target - sub_base;
        sub_base = target;
        return;
    }
    RC_PROF_START(t0);
    h6280_run(&cpu, target - sub_base);
    sub_base = target;
    RC_PROF_ADD(7, t0);
}

void RC_HOT(rc_sub_wake)(unsigned offset)
{
    if (!present || !(rc_sub_read_map[offset >> 3] & (1u << (offset & 7))))
        return; /* not read since it last ran on from a wait: a loop it is in reads only bytes it read */
    if (rc_sub_waiting)
        catch_up();
    else
        cpu.effects++; /* the turn h6280.c is checking may have read it */
}

void RC_HOT(rc_sub_set_irq)(int state)
{
    if (present)
    {
        catch_up();
        cpu.effects++; /* not the same turn as before */
        h6280_set_irq_line(&cpu, H6280_IRQ1_LINE, state);
        if (state)
            m.stats.sub_irqs++;
    }
}

/* the host harness's --dumpram: the HuC6280's RAM and MPRs */
const uint8_t *rc_sub_ram(void)
{
    return sub_ram;
}

const uint8_t *rc_sub_mpr(void)
{
    return cpu.mmr;
}

uint32_t rc_sub_pc(void)
{
    return present ? h6280_get_pc(&cpu) : 0;
}
