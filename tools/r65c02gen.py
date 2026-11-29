#!/usr/bin/env python3
# license:BSD-3-Clause
# copyright-holders:Olivier Galibert
"""
Generates r65c02_ops.h, the instruction bodies of the R65C02 core in
r65c02.c, from MAME's opcode lists.

Input, as MAME builds its r65c02_device (scripts/src/cpu.lua at MAME commit
ea0662dec1316990a89ded890d4f6a11bb24797e): dr65c02.lst maps the 256 opcodes
and the reset to handler names; r65c02_device inherits the handlers from
w65c02_device (ow65c02.lst), which inherits the rest from m6502_device
(om6502.lst). A name in ow65c02.lst takes precedence, as in C++.

The parser is MAME's m6502make.py (load_opcodes, load_disp). The output
stage is new and emits plain C for r65c02.c:

  - whole instructions. MAME's generated code can stop after any bus access
    when the cycle budget runs out and resume there later (the substates);
    here an instruction runs to its end. Every bus access still costs one
    cycle and happens in MAME's order: RD()/WR() call the board and count
    the cycle, so a callback can read the cycle of its own access.
  - a step ends with the opcode fetch of the next instruction (MAME's
    prefetch_start() and read_sync()); MAME's prefetch_end(), the interrupt
    decision and PC increment, is done at the start of the next step in
    r65c02.c. That is where MAME does it when its time slice ends on the
    fetch, so an input line change between two steps is seen by the
    decision as MAME sees a change at that cycle.
  - code that follows prefetch() in the list (CLI, SEI and PLP change P after
    the decision) is deferred with it: the step ends in a state (ST_CLI,
    ST_SEI, ST_PLP) that r65c02.c finishes after the decision. The
    `m_inst_state = -1` after BRK and the reset only leaves MAME's reset
    state and has no counterpart.
  - eat-all-cycles (WAI, STP) uses up the run's remaining cycles, or one
    cycle in r65c02_step(), and leaves the CPU in ST_WAI or ST_STP; the WAI
    loop condition is checked again at the start of each step.
  - MAME's temporaries m_TMP/m_TMP2 and m_irq_taken become locals (every
    handler writes them before reading them; PLP's value is kept in
    cpu->plp_p across the step end), m_inst_state in the bit instructions
    becomes the opcode being executed, and standard_irq_callback() (the
    interrupt acknowledge, used for HOLD_LINE) is dropped.
  - opcodes whose C is the same share one case.

Usage: tools/r65c02gen.py om6502.lst ow65c02.lst dr65c02.lst r65c02_ops.h
"""
import io
import re
import sys


# --- MAME's m6502make.py parser (prefetch(); is kept as one line) ------------

def load_opcodes(fname):
    """Load opcodes from .lst file"""
    opcodes = []
    with io.open(fname, "r") as f:
        for line in f:
            if line.startswith("#"):
                continue
            line = line.rstrip()
            if not line:
                continue
            if line.startswith(" ") or line.startswith("\t"):
                # append instruction to last opcode
                opcodes[-1][1].append(line)
            else:
                # add new opcode
                opcodes.append((line, []))
    return opcodes


def load_disp(fname):
    states = []
    with io.open(fname, "r") as f:
        for line in f:
            if line.startswith("#"):
                continue
            line = line.strip()
            if not line:
                continue
            states += line.split()
    return states


# --- C translation -----------------------------------------------------------

SUBST = [
    # accesses: read_pc() is read_arg(m_PC); read, read_arg, read_sync go to the
    # same program space in MAME's default memory interface
    (re.compile(r"\bread_pc(_noirq)?\(\)"), "RD(m_PC)"),
    (re.compile(r"\bread_(arg|sync)(_noirq)?\("), "RD("),
    (re.compile(r"\bread\("), "RD("),
    (re.compile(r"\bwrite\("), "WR("),
    # helpers taking the CPU
    (re.compile(r"\b(set_nz|do_adc|do_sbc_c|do_cmp|do_bit|do_asl|do_lsr|do_rol|do_ror)\("), r"\1(cpu, "),
    (re.compile(r"\bdec_SP\(\)"), "dec_sp(cpu)"),
    (re.compile(r"\binc_SP\(\)"), "inc_sp(cpu)"),
    # C++ functional casts
    (re.compile(r"\b(u?int(?:8|16|32)_t)\("), r"(\1)("),
    # state
    (re.compile(r"\bm_TMP2\b"), "tmp2"),
    (re.compile(r"\bm_TMP\b"), "tmp"),
    (re.compile(r"\bm_irq_taken\b"), "irq_taken"),
    (re.compile(r"\bm_(A|X|Y|P|PC|SP|IR|NPC)\b"), lambda m: "cpu->" + m.group(1).lower()),
    (re.compile(r"\bm_(nmi_pending|irq_state)\b"), r"cpu->\1"),
    (re.compile(r"\bfalse\b"), "0"),
    (re.compile(r"\btrue\b"), "1"),
]

# trailing code after prefetch(): the state the step ends in
TRAILING = {
    "m_P &= ~F_I; // Do *not* move it before the prefetch": ("ST_CLI", None),
    "m_P |= F_I; // Do *not* move it before the prefetch": ("ST_SEI", None),
    "m_P = m_TMP; // Do *not* move it before the prefetch": ("ST_PLP", "cpu->plp_p = (u8)tmp;"),
    "m_inst_state = -1;": (None, None),
}

ALLOWED_MEMBERS = {"m_A", "m_X", "m_Y", "m_P", "m_PC", "m_SP", "m_IR", "m_NPC", "m_TMP", "m_TMP2",
                   "m_irq_taken", "m_nmi_pending", "m_irq_state", "m_inst_state"}


def c_line(s, opcode):
    for m in re.findall(r"\bm_\w+", s):
        if m not in ALLOWED_MEMBERS:
            sys.exit("unknown member %s in: %s" % (m, s))
    if "m_inst_state" in s:
        if opcode is None:
            sys.exit("m_inst_state outside an opcode: " + s)
        # the opcode being executed (m_IR | m_inst_state_base, base 0): the
        # eight variants of RMB, SMB, BBR and BBS then share one body
        s = re.sub(r"\bm_inst_state\b", "op", s)
    for rx, rep in SUBST:
        s = rx.sub(rep, s)
    if s.count("RD(") + s.count("WR(") > 1:
        sys.exit("more than one access on a line: " + s)
    return s


def translate(name, body, opcode):
    """C lines of one handler; returns (lines, uses_tmp, uses_tmp2)."""
    out = []
    lines = [l for l in body]
    # the bodies whose control flow depends on eat-all-cycles
    if any("eat-all-cycles" in l for l in lines):
        return special(name, lines, opcode)
    if "\tprefetch();" not in lines:
        sys.exit("%s: no prefetch" % name)
    k = lines.index("\tprefetch();")
    for l in lines[:k]:
        if "standard_irq_callback" in l:
            ind = l[:len(l) - len(l.lstrip())]
            # an empty statement: the call can be the body of an if
            out.append(ind + "(void)0; /* " + l.strip() + " (dropped: no HOLD_LINE) */")
            continue
        out.append(c_line(l, opcode))
    out.append("\tPREFETCH();")
    state = None
    for l in lines[k + 1:]:
        t = l.strip()
        if t not in TRAILING:
            sys.exit("%s: unexpected code after prefetch: %s" % (name, t))
        st, extra = TRAILING[t]
        if st:
            if extra:
                out.append("\t" + extra)
            state = st
    if state:
        out.append("\tcpu->state = %s;" % state)
    out.append("\treturn;")
    return out


WAI_BODY = ["\tread_pc();", "\tread_pc();", "\twhile(!m_nmi_pending && !m_irq_state) {", "\t\teat-all-cycles;", "\t}",
            "\tprefetch();"]
STP_BODY = ["\tfor(;;) {", "\t\teat-all-cycles;", "\t}"]


def special(name, lines, opcode):
    if lines == WAI_BODY:
        cond = c_line("!m_nmi_pending && !m_irq_state", opcode)
        out = [c_line(l, opcode) for l in lines[:2]]
        out += ["\tif(%s) {" % cond,
                "\t\tcpu->state = ST_WAI; /* in MAME's eat-all-cycles loop, resumed by exec_wai() */",
                "\t\tEAT();",
                "\t\treturn;",
                "\t}",
                "\tPREFETCH();",
                "\treturn;"]
        return out
    if lines == STP_BODY:
        return ["\tcpu->state = ST_STP; /* MAME's for(;;) eat-all-cycles, until a reset */",
                "\tEAT();",
                "\treturn;"]
    sys.exit("%s: eat-all-cycles in an unknown form" % name)


def wai_resume(lines):
    if lines != WAI_BODY:
        sys.exit("wai_imp changed")
    cond = c_line("!m_nmi_pending && !m_irq_state", 0xcb)
    return ["\tif(%s) {" % cond,
            "\t\tEAT();",
            "\t\treturn;",
            "\t}",
            "\tcpu->state = ST_FETCHED;",
            "\tPREFETCH();"]


def main(argv):
    if len(argv) != 5:
        sys.exit(__doc__)
    bodies = {}
    srcs = {}
    for fname, tag in ((argv[1], "om6502.lst"), (argv[2], "ow65c02.lst")):
        for name, body in load_opcodes(fname):
            bodies[name] = body  # later files override, as the derived class does
            srcs[name] = tag
    states = load_disp(argv[3])
    if len(states) != 257:
        sys.exit("dr65c02.lst: %d states, expected 257" % len(states))

    cases = {}  # generated text -> [opcodes]
    order = []
    for op in range(256):
        name = states[op]
        if name not in bodies:
            sys.exit("no handler %s" % name)
        text = "\n".join(translate(name, bodies[name], op))
        key = (name, text)
        if key not in cases:
            cases[key] = []
            order.append(key)
        cases[key].append(op)

    reset_name = states[256]
    reset_lines = translate(reset_name, bodies[reset_name], None)

    with open(argv[4], "w") as f:
        p = lambda s="": print(s, file=f)
        p("/* Generated by tools/r65c02gen.py from MAME's om6502.lst, ow65c02.lst and")
        p(" * dr65c02.lst (MAME commit ea0662dec1316990a89ded890d4f6a11bb24797e) - do not")
        p(" * edit. license:BSD-3-Clause, copyright-holders:Olivier Galibert.")
        p(" * Included by r65c02.c, which defines RD, WR, PREFETCH, EAT and the helpers. */")
        p()
        p("/* MAME's reset_c (%s): the reset sequence, up to the first opcode fetch */" % srcs[reset_name])
        p("static void M6502_HOT(exec_reset)(r65c02_t *cpu)")
        p("{")
        for l in reset_lines:
            p(l)
        p("}")
        p()
        p("/* resuming wai_imp's eat-all-cycles loop */")
        p("static void M6502_HOT(exec_wai)(r65c02_t *cpu)")
        p("{")
        for l in wai_resume(bodies["wai_imp"]):
            p(l)
        p("}")
        p()
        p("/* one instruction: cpu->ir is the opcode, or 00 (BRK) with irq_taken set for an")
        p(" * interrupt; it ends with the fetch of the next opcode */")
        p("static void M6502_HOT(exec_op)(r65c02_t *cpu, int irq_taken)")
        p("{")
        p("\tconst u8 op = cpu->ir;")
        p("\tu16 tmp;")
        p("\tu8 tmp2;")
        p("\t(void)irq_taken;")
        p("\t(void)op;")
        p("\tswitch(cpu->ir) {")
        for key in order:
            name, text = key
            ops = cases[key]
            for o in ops:
                p("\tcase 0x%02x:" % o)
            p("\t{ /* %s (%s) */" % (name, srcs[name]))
            for l in text.split("\n"):
                p("\t" + l)
            p("\t}")
        p("\t}")
        p("}")


if __name__ == "__main__":
    main(sys.argv)
