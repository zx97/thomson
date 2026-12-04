#!/usr/bin/env python3
"""Run a Thomson binary in the analysis harness and dump what it draws.

Offline tool only — see m6809.py.  It boots the program from its load address,
stubs the three BIOS entry points the games use, and lets every write to the
video window land in a separate bank keyed by the PRC low bits.  That way the
plane selection does not have to be known in advance: the banks are dumped side
by side and the real shape plane stands out.

    python3 trace.py ../../work/extract/PULSAR.bin --steps 2000000 --dump /dev/shm/opencode
"""

import argparse
import os
import sys
from collections import Counter, deque

import d6809
import png
from analyze import load
from m6809 import CPU, Halt, IllegalInstruction

VRAM_LO, VRAM_HI = 0x4000, 0x5FFF
IO_LO, IO_HI = 0xE7C0, 0xE7CF
ROM_LO = 0xE800

BIOS_ENTRIES = (0xE803, 0xE806, 0xE809)


class Machine:
    def __init__(self, code, base):
        self.mem = bytearray(0x10000)
        self.mem[base:base + len(code)] = code
        self.load_base = base
        self.image_len = len(code)
        self.prc = 0
        # One 8 KB bank per PRC low-nibble value seen.  Assumption free.
        self.prc_mask = 0x1F
        self.banks = {i: bytearray(VRAM_HI - VRAM_LO + 1) for i in range(32)}
        self.bank_writes = Counter()
        self.io = {}
        self.no_gameport = False
        # Fake ROM window at $E000-$FFFF: filled with 0xFF, then a character
        # generator at $E845 (glyph c lives at $E745+8c, read backwards by the
        # game's text routine at $A1E4).
        self.rom = bytearray([0xFF]) * 0x2000
        self.rom_image = False
        # Video access mode: when PRC bit 2 is set, the machine addresses the
        # video memory through an auto-incrementing counter instead of the CPU
        # address (this is how the scroll copy at $A50B shifts the screen).
        self.vram_counter = None
        self.vram_autoincrement = False   # experimental, off by default
        # System PIA (6821) at $E7C8-$E7CB: port A reads the keyboard matrix,
        # port B selects the row (active low).  Keys are (row, bit) pairs.
        self.keyboard = set()
        self.pia0_orb = 0xFF
        self.pia0_ddrb = 0xFF
        self.io_writes = Counter()
        self.bios_calls = Counter()
        self.bios_log = []
        self.last_pc = 0
        self.hist = deque(maxlen=48)
        self.shadow = []
        self.shape_bank = 5
        self.colour_bank = 4
        self.key = 0x00
        self.joy = 0x0F          # game port direction bits, active low
        self.fire = 0x40        # game port button bits
        self.joy_after = 0      # only inject the joystick after this step
        self.key_schedule = []
        self.screens = {}          # fingerprint -> (steps, path)
        self.log_pcs = set()
        self.fast_delays = False
        self.irq_period = 0        # raise an IRQ every N instructions
        self.irq_count = 0
        self.delay_pcs = {0xA109, 0xADAD}   # LEAX -1,X / BNE busy loops
        self.pc_log = []
        self.bios_sites = {}     # BIOS entry -> Counter(return addr)
        self.cpu = CPU(self.read, self.write)
        self.cpu.read_mem = self.mem
        self.cpu.pc = base

    # ---- bus -------------------------------------------------------------
    def vram_offset(self, addr):
        if self.vram_autoincrement and (self.prc & 0x04):
            if self.vram_counter is None:
                self.vram_counter = addr - VRAM_LO
            off = self.vram_counter % 8000
            self.vram_counter = (self.vram_counter + 1) % 8000
            return off
        return addr - VRAM_LO

    def read(self, addr):
        if VRAM_LO <= addr <= VRAM_HI:
            return self.banks[self.prc & self.prc_mask][self.vram_offset(addr)]
        if addr == 0xE7C8:
            # keyboard columns: the AND of the rows currently selected
            value = 0xFF
            selected = self.pia0_orb & self.pia0_ddrb
            for row in range(8):
                if not (selected & (1 << row)):
                    mask = 0xFF
                    for (r, bit) in self.keyboard:
                        if r == row:
                            mask &= ~(1 << bit) & 0xFF
                    value &= mask
            return value
        if IO_LO <= addr <= IO_HI:
            if self.no_gameport and 0xE7CC <= addr <= 0xE7CF:
                return 0x00
            if addr == 0xE7CC and self.cpu.steps >= self.joy_after:
                if self.joy is not None:
                    return self.joy
            if addr == 0xE7CD and self.cpu.steps >= self.joy_after:
                if self.fire is not None:
                    return self.fire
            return self.io.get(addr, 0)
        if addr >= 0xE000:
            return self.rom[addr - 0xE000]
        return self.mem[addr]

    def write(self, addr, value):
        if VRAM_LO <= addr <= VRAM_HI:
            self.banks[self.prc & self.prc_mask][self.vram_offset(addr)] = value
            self.bank_writes[self.prc & self.prc_mask] += 1
            return
        if IO_LO <= addr <= IO_HI:
            self.io[addr] = value
            self.io_writes[addr] += 1
            if addr == 0xE7C9:
                self.pia0_orb = value
            if addr == 0xE7CB:
                self.pia0_ddrb = value
            if addr == 0xE7C3:
                if not (value & 0x04):
                    self.vram_counter = None
                self.prc = value
            return
        if addr >= 0xE000:
            return
        self.mem[addr] = value

    # ---- BIOS stubs ------------------------------------------------------
    def sync_fetch(self):
        """Instruction fetch reads a flat window; mirror the ROM into it."""
        self.mem[0xE000:0x10000] = self.rom[:0x2000]

    def load_font(self, path):
        data = open(path, "rb").read()
        for code in range(256):
            for row in range(8):
                self.rom[0x74C + code * 8 - row] = data[(code * 8 + row) % len(data)]
        self.sync_fetch()

    def bios_call(self, entry):
        cpu = self.cpu
        self.bios_calls[entry] += 1
        self.bios_sites.setdefault(entry, Counter())[cpu.read16(cpu.s)] += 1
        if len(self.bios_log) < 200:
            self.bios_log.append((entry, cpu.steps, cpu.d, cpu.x, cpu.y,
                                  cpu.u, cpu.dp, cpu.cc))
        if entry == 0xE803:
            pass                      # system init: nothing observable yet
        elif entry == 0xE806:
            cpu.set_b(self.key)       # scripted key code (0 = none)
        elif entry == 0xE809:
            cpu.set_flag(0x01, False)  # carry clear: "nothing happened"
        cpu.pc = cpu.pop16()

    # ---- main loop -------------------------------------------------------
    def in_image(self, pc):
        return self.load_base <= pc < self.load_base + len(self.mem) - self.load_base and \
            self.load_base <= pc < self.load_base + self.image_len

    def run(self, max_steps, idle_limit=200000, watchdog=True, check_stack=False,
            snap_every=0, snap_dir=None, stop_at=(), auto_snap=0):
        cpu = self.cpu
        snaps = []
        if snap_dir:
            os.makedirs(snap_dir, exist_ok=True)
        idle = 0
        last_writes = 0
        try:
            while cpu.steps < max_steps:
                if cpu.pc in BIOS_ENTRIES and not self.rom_image:
                    self.bios_call(cpu.pc)
                    continue
                self.last_pc = cpu.pc
                if cpu.pc in self.log_pcs and len(self.pc_log) < 300000:
                    self.pc_log.append((cpu.steps, cpu.pc, cpu.get_a(),
                                        cpu.u, cpu.d, cpu.x, cpu.y))
                if cpu.pc in stop_at:
                    return f"reached breakpoint ${cpu.pc:04X}"
                if self.key_schedule and self.bios_calls[0xE806] < len(self.key_schedule):
                    self.key = self.key_schedule[self.bios_calls[0xE806]]
                if auto_snap and cpu.steps % auto_snap == 0 and snap_dir:
                    fp = hash(bytes(self.banks[self.shape_bank]) +
                              bytes(self.banks[self.colour_bank]))
                    if fp not in self.screens:
                        path = os.path.join(snap_dir,
                                            f"screen_{cpu.steps:08d}.png")
                        self.composite(path, self.shape_bank, self.colour_bank, 1)
                        self.screens[fp] = (cpu.steps, path)
                        print(f"  new screen at {cpu.steps:8d} instructions "
                              f"-> {path}")
                if snap_every and cpu.steps % snap_every == 0 and snap_dir:
                    path = os.path.join(snap_dir, f"snap_{cpu.steps:08d}.png")
                    self.composite(path, self.shape_bank, self.colour_bank, 1)
                    snaps.append((cpu.steps, path,
                                  sum(1 for b in self.banks[self.shape_bank] if b)))
                if check_stack:
                    peek = d6809.decode(cpu.read_mem, cpu.pc, cpu.pc)
                    if peek.mnem in ("JSR", "BSR", "LBSR"):
                        self.shadow.append((cpu.pc + len(peek.raw)) & 0xFFFF)
                    elif peek.mnem == "RTS":
                        top = cpu.read16(cpu.s)
                        expect = self.shadow[-1] if self.shadow else None
                        if expect != top:
                            return (f"stack imbalance at ${cpu.pc:04X}: RTS to "
                                    f"${top:04X}, expected "
                                    f"{'$%04X' % expect if expect else 'none'} "
                                    f"(depth {len(self.shadow)})")
                        self.shadow.pop()
                    elif peek.mnem in ("PULS", "PULU") and peek.raw[1] & 0x80:
                        # PULS PC is a return too; the target is dynamic so the
                        # shadow stack cannot be checked, only unwound.
                        if self.shadow:
                            self.shadow.pop()
                if watchdog and cpu.pc < 0xE800 and not self.in_image(cpu.pc):
                    return f"left the image: about to execute $%04X" % cpu.pc
                cpu.step()
                insn = cpu.last_insn
                self.hist.append((insn.addr, insn.text, cpu.d, cpu.x, cpu.y,
                                  cpu.u, cpu.s, cpu.dp))
                total = sum(self.bank_writes.values())
                if total != last_writes:
                    last_writes = total
                    idle = 0
                else:
                    idle += 1
                    if idle > idle_limit:
                        return "idle (no video write for %d steps)" % idle_limit
        except Halt as exc:
            return f"halt: {exc}"
        except IllegalInstruction as exc:
            return f"illegal instruction at ${cpu.pc:04X}: {exc}"
        return "step budget exhausted"

    # ---- output ----------------------------------------------------------
    def composite(self, path, shape_bank, colour_bank, scale=2, invert=True,
                  shift=0):
        """`shift` rotates every line left by that many pixels, which is what
        the PRC "MOT" field does on the real machine."""
        shape = self.banks[shape_bank]
        colour = self.banks[colour_bank]
        pixels = bytearray(320 * 200)
        for i in range(8000):
            sbyte = shape[i]
            cbyte = colour[i]
            # Colour byte: bits 5-3 = colour of the pixels whose shape bit is
            # 1, bits 2-0 = colour of the others.  Verified against a
            # reference screenshot: $D0 -> green (2) on black, $E0 -> blue (4).
            c1 = (cbyte >> 3) & 0x07
            c0 = cbyte & 0x07
            if invert:
                c0, c1 = c1, c0
            row, col = divmod(i, 40)
            for bit in range(8):
                on = sbyte & (0x80 >> bit)
                x = (col * 8 + bit - shift) % 320
                pixels[row * 320 + x] = c1 if on else c0
        png.write_indexed(path, 320, 200, pixels, scale=scale)

    def dump(self, prefix, limit=4):
        os.makedirs(prefix, exist_ok=True)
        ordered = [b for b, _ in self.bank_writes.most_common(limit)]
        for bank in ordered:
            data = self.banks[bank]
            pixels = bytearray((VRAM_HI - VRAM_LO + 1) * 8)
            for row in range(8000 // 40):
                for col in range(40):
                    byte = data[row * 40 + col]
                    for bit in range(8):
                        pixels[row * 320 + col * 8 + bit] = \
                            1 if byte & (0x80 >> bit) else 0
            path = os.path.join(prefix, f"vram_prc{bank:02x}.png")
            png.write_mono(path, 320, 200, pixels, scale=2)
            nonblank = sum(1 for b in data if b)
            print(f"  bank {bank:#04x}: {self.bank_writes[bank]:8d} writes, "
                  f"{nonblank:5d} non-zero bytes -> {path}")


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--steps", type=int, default=2_000_000)
    ap.add_argument("--dump-banks", default="",
                    help="write the raw VRAM banks as binary files")
    ap.add_argument("--dump", default="")
    ap.add_argument("--idle", type=int, default=200_000)
    ap.add_argument("--history", action="store_true")
    ap.add_argument("--no-watchdog", action="store_true")
    ap.add_argument("--check-stack", action="store_true")
    ap.add_argument("--shape-bank", type=int, default=5)
    ap.add_argument("--colour-bank", type=int, default=4)
    ap.add_argument("--snap-every", type=int, default=0)
    ap.add_argument("--scale", type=int, default=2)
    ap.add_argument("--auto-snap", type=int, default=0,
                    help="check the screen every N instructions "
                         "(1) and save each new one")
    ap.add_argument("--scroll", default="none",
                    choices=("none", "auto", "pixels", "bytes"),
                    help="apply the PRC scroll offset when compositing")
    ap.add_argument("--prc-mask", type=lambda v: int(v, 0), default=0x1F,
                    help="mask applied to the PRC to select a video bank")
    ap.add_argument("--rom", default="",
                    help="TO7 BIOS image, 6144 bytes mapped at $E800 (analysis only)")
    ap.add_argument("--font", default="work/reference/font/8x8.bin",
                    help="8x8 glyph table injected as the character generator")
    ap.add_argument("--joy", type=lambda v: int(v, 0), default=None,
                    help="value returned by the game port, direction bits")
    ap.add_argument("--fire", type=lambda v: int(v, 0), default=None,
                    help="value returned by the game port, button bits")
    ap.add_argument("--joy-after", type=int, default=0,
                    help="start injecting the game port after N instructions")
    ap.add_argument("--no-gameport", action="store_true",
                    help="make the game-port PIA read back 0 (extension absent)")
    ap.add_argument("--key", type=lambda v: int(v, 0), default=0,
                    help=r"key code returned by the $E806 stub")
    ap.add_argument("--keys", default="",
                    help=r"comma separated key codes, one per $E806 call")
    ap.add_argument("--stop-at", default="")
    ap.add_argument("--irq-period", type=int, default=0,
                    help="raise an IRQ every N instructions (BIOS timer model)")
    ap.add_argument("--fast-delays", action="store_true",
                    help="skip the LEAX -1,X busy-wait loops")
    ap.add_argument("--log-bios", action="store_true",
                    help="report, per BIOS entry, the callers seen")
    ap.add_argument("--log-pc", default="",
                    help="comma separated hex addresses: log A/U/D/X/Y on entry")
    ap.add_argument("--log-out", default="")
    args = ap.parse_args(argv)

    code, base = load(args.binary)
    m = Machine(code, base)
    m.shape_bank = args.shape_bank
    m.colour_bank = args.colour_bank
    m.log_pcs = {int(a, 16) for a in args.log_pc.split(",") if a.strip()}
    m.prc_mask = args.prc_mask
    m.fast_delays = args.fast_delays
    m.irq_period = args.irq_period
    m.no_gameport = args.no_gameport
    m.joy = args.joy
    m.fire = args.fire
    m.joy_after = args.joy_after
    if args.rom and os.path.exists(args.rom):
        rom = open(args.rom, "rb").read()
        if len(rom) != 6144:
            print(f"warning: {args.rom} is {len(rom)} bytes, expected 6144")
        m.rom[0x800:0x800 + len(rom)] = rom[:0x1800]
        m.rom_image = True
        m.sync_fetch()
        print(f"ROM {args.rom} mapped at $E800-$FFFF")
    elif args.font and os.path.exists(args.font):
        m.load_font(args.font)
    m.key = args.key
    m.key_schedule = [int(k, 0) for k in args.keys.split(",") if k.strip()]
    stop_at = {int(a, 16) for a in args.stop_at.split(",") if a.strip()}
    if args.snap_every and not args.dump:
        args.dump = "snaps"
    reason = m.run(args.steps, args.idle, watchdog=not args.no_watchdog,
                   check_stack=args.check_stack, snap_every=args.snap_every,
                   snap_dir=args.dump or None, stop_at=stop_at,
                   auto_snap=args.auto_snap)

    if args.history:
        print("last instructions:")
        for addr, text, d, x, y, u, s, dp in m.hist:
            print(f"  ${addr:04X}  {text:<22} D={d:04X} X={x:04X} Y={y:04X} "
                  f"U={u:04X} S={s:04X} DP={dp:02X}")
    print(f"stopped: {reason}")
    print(f"instructions: {m.cpu.steps}  last PC: ${m.last_pc:04X}")
    print(f"PRC values written: "
          + ", ".join(f"${a:02X}x{n}" for a, n in m.io_writes.most_common(6)))
    print("BIOS calls: "
          + ", ".join(f"${e:04X}x{n}" for e, n in m.bios_calls.most_common()))
    if args.log_bios:
        for entry, sites in sorted(m.bios_sites.items()):
            print(f"BIOS ${entry:04X} called from:")
            for ret, count in sites.most_common(12):
                print(f"  return ${ret:04X}  x{count}")
    if m.pc_log:
        rows = m.pc_log
        if args.log_out:
            with open(args.log_out, "w") as fh:
                for step, pc, a, u, d, x, y in rows:
                    fh.write(f"{step} ${pc:04X} A={a:02X} U={u:04X} "
                             f"D={d:04X} X={x:04X} Y={y:04X}\n")
            print(f"pc log -> {args.log_out} ({len(rows)} entries)")
        else:
            for step, pc, a, u, d, x, y in rows[:40]:
                print(f"  {step} ${pc:04X} A={a:02X} U={u:04X} D={d:04X}")
    if args.dump_banks:
        os.makedirs(args.dump_banks, exist_ok=True)
        for bank in sorted(m.bank_writes):
            path = os.path.join(args.dump_banks, f"bank{bank:02x}.bin")
            with open(path, "wb") as fh:
                fh.write(m.banks[bank])
            print(f"  bank {bank:#04x} -> {path} "
                  f"({m.bank_writes[bank]} writes)")
    if args.dump:
        m.dump(args.dump)
        mot = (m.prc >> 4) & 0x07
        shift = 0
        if args.scroll == "auto" or args.scroll == "pixels":
            shift = mot
        elif args.scroll == "bytes":
            shift = mot * 8
        print(f"  PRC=${m.prc:02X} -> mot={mot} shift={shift}px")
        for name, inv in (("screen.png", False), ("screen_inv.png", True)):
            out = os.path.join(args.dump, name)
            m.composite(out, args.shape_bank, args.colour_bank,
                        scale=args.scale, invert=inv, shift=shift)
            print(f"  composite -> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
