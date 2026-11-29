/*
 * The 68000's bus: what Musashi reads and writes, inline, through page
 * tables (rc.c). Included by m68kconf.h, so every file of Musashi sees it.
 *
 *   - rc_rd and rc_wr: a page of 64 KB each, with a pointer to the words
 *     it reaches (ROM, RAM, with its mirroring as an address mask), or NULL
 *     where the slow side of rc.c answers (the MB8421, the playfields, the
 *     I/O, the palette, writes to ROM).
 *   - rc_fetch_page: for instruction fetches in the first megabyte (where
 *     the game has its ROM), a page of 4 KB each: the ROM (its pages read
 *     most copied into SRAM), a page of zeros for the rest. Above it,
 *     fetches go through rc_rd.
 * The memory is 16-bit words in the host's byte order, so a byte at address
 * A is at byte A ^ 1 of its word (both the host and the board are
 * little-endian).
 *
 * From pico-system16's s16_bus.h (from pico-tmnt's, pico-rastan's and
 * pico-salamander's).
 */
#ifndef RC_BUS_H
#define RC_BUS_H

#include <stdint.h>

#include "rc_internal.h"

extern rc_page_t rc_rd[256];
extern rc_wpage_t rc_wr[256];
extern const uint16_t *rc_fetch_page[256];

/* musashi/m68kcpu.c: for the polling loop detector, the I/O changes and the
 * words of RAM written since its last check, with what they held then */
extern uint32_t rc_m68k_changes;
typedef struct
{
    uint16_t *p[16];
    uint16_t old[16];
    uint8_t n, overflow;
} rc_m68k_wlog_t;
extern rc_m68k_wlog_t rc_m68k_wlog;

/* a word about to change */
static inline RC_INLINE_HOT void rc_m68k_log(uint16_t *p)
{
    if (rc_m68k_wlog.overflow)
        return;
    for (int i = 0; i < rc_m68k_wlog.n; i++)
        if (rc_m68k_wlog.p[i] == p)
            return;
    if (rc_m68k_wlog.n == 16)
    {
        rc_m68k_wlog.overflow = 1;
        return;
    }
    rc_m68k_wlog.p[rc_m68k_wlog.n] = p;
    rc_m68k_wlog.old[rc_m68k_wlog.n++] = *p;
}

/* rc.c: the interrupt acknowledge, and the slow side of the bus */
int rc_m68k_int_ack(int level);
unsigned rc_m68k_read16_slow(unsigned a);
unsigned rc_m68k_read8_slow(unsigned a);
void rc_m68k_write16_slow(unsigned a, unsigned v);
void rc_m68k_write8_slow(unsigned a, unsigned v);

static inline RC_INLINE_HOT unsigned rc_m68k_fetch16(unsigned a)
{
    a &= 0xffffff;
    if (a < 0x100000)
        return rc_fetch_page[a >> 12][(a & 0xfff) >> 1];
    const rc_page_t *p = &rc_rd[a >> 16];
    return p->ptr ? p->ptr[(a & p->mask) >> 1] : 0;
}

static inline RC_INLINE_HOT unsigned rc_m68k_fetch32(unsigned a)
{
    return (rc_m68k_fetch16(a) << 16) | rc_m68k_fetch16(a + 2);
}

static inline RC_INLINE_HOT unsigned rc_m68k_read16(unsigned a)
{
    const rc_page_t *p = &rc_rd[(a >> 16) & 0xff];
    if (p->ptr)
        return p->ptr[(a & p->mask) >> 1];
    return rc_m68k_read16_slow(a & 0xffffff);
}

static inline RC_INLINE_HOT unsigned rc_m68k_read8(unsigned a)
{
    const rc_page_t *p = &rc_rd[(a >> 16) & 0xff];
    if (p->ptr)
        return ((const uint8_t *)p->ptr)[(a & p->mask) ^ 1];
    return rc_m68k_read8_slow(a & 0xffffff);
}

static inline RC_INLINE_HOT unsigned rc_m68k_read32(unsigned a)
{
    return (rc_m68k_read16(a) << 16) | rc_m68k_read16(a + 2);
}

static inline RC_INLINE_HOT void rc_m68k_write16(unsigned a, unsigned v)
{
    const rc_wpage_t *w = &rc_wr[(a >> 16) & 0xff];
    if (w->ptr)
    {
        uint16_t *p = &w->ptr[(a & w->mask) >> 1];
        if (*p != (uint16_t)v)
        {
            rc_m68k_log(p);
            *p = (uint16_t)v;
        }
        return;
    }
    rc_m68k_write16_slow(a & 0xffffff, v);
}

static inline RC_INLINE_HOT void rc_m68k_write8(unsigned a, unsigned v)
{
    const rc_wpage_t *w = &rc_wr[(a >> 16) & 0xff];
    if (w->ptr)
    {
        uint16_t *p = &w->ptr[(a & w->mask) >> 1];
        uint8_t *b = &((uint8_t *)p)[(a & 1) ^ 1];
        if (*b != (uint8_t)v)
        {
            rc_m68k_log(p);
            *b = (uint8_t)v;
        }
        return;
    }
    rc_m68k_write8_slow(a & 0xffffff, v);
}

static inline RC_INLINE_HOT void rc_m68k_write32(unsigned a, unsigned v)
{
    rc_m68k_write16(a, v >> 16);
    rc_m68k_write16(a + 2, v & 0xffff);
}

#endif
