/*
 * Build glue shared by the RoboCop core. The core has no Pico
 * dependencies, so the same sources build for the board and for the host
 * harness in hosttest/. On the board the hot paths go to SRAM.
 *
 * So do the tables they read: RC_RAM_DATA, the SDK's __not_in_flash (not
 * merely leaving out const: GCC puts a table that is never written in flash
 * all the same). Flash is read through the XIP cache, which the ROMs in PSRAM
 * and core1's sound code compete for; a table there misses all the time, and
 * each miss waits for the QSPI bus. The same goes for library calls (memset,
 * memcpy, 64-bit division), which live in flash: the hot paths use loops.
 *
 * From pico-system16's s16_port.h (from pico-contra's, pico-ddragon's and
 * pico-salamander's).
 */
#ifndef RC_PORT_H
#define RC_PORT_H

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "pico.h"
#define RC_HOT(f) __not_in_flash_func(f)
#define RC_RAM_DATA __not_in_flash("ra")
/* for const tables: a section of their own, as a read-only and a writable
 * object cannot share one */
#define RC_RAM_CONST __not_in_flash("raro")
/* the copy GCC makes of an inline helper where it does not inline it (the
 * 68000's immediate fetches, bus and addressing modes: musashi/m68kcpu.h,
 * rc_bus.h): in SRAM, beside the hot handlers that call it, not in flash */
#define RC_INLINE_HOT __attribute__((section(".time_critical.rc_inline")))
#else
#define RC_HOT(f) f
#define RC_RAM_DATA
#define RC_RAM_CONST
#define RC_INLINE_HOT
#endif

/* the CPU cores' hot functions and tables: the 65C02 (r65c02.c) in SRAM;
 * the HuC6280 (h6280.c), which runs a 512-byte program at 1.34 MHz, from
 * flash (its 23 KB of code are SRAM the heap needs) */
#define H6280_HOT(f) f
#define H6280_RODATA
#define M6502_HOT(f) RC_HOT(f)
#define M6502_RODATA RC_RAM_CONST

#endif
