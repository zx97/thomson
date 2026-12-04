#!/usr/bin/env python3
"""Render a level by running the game's own per-frame renderer.

No model of mine is involved: the level set-up at `$BD2F` loads the descriptor
into the machine variables, then the renderer at `$BE2D` is called once per
frame and scrolls the world itself, exactly as during play.  The result is read
back from the video planes.

    python3 render_true.py PULSAR.bin 1 out.png [--frames 200] [--rom to770.rom]
"""

import sys

import png
from analyze import load
from trace import Machine

DP = 0xCC00
PLAYER_RECORD = 0x2E00      # <$46>: byte 3 holds the level number
STOP_PC = 0x2FFE


def call(machine, entry, limit=2_000_000):
    cpu = machine.cpu
    cpu.push16(STOP_PC)
    cpu.pc = entry
    while cpu.pc != STOP_PC:
        try:
            cpu.step()
        except Exception as exc:
            raise RuntimeError(f"at ${cpu.pc:04X}: {exc} "
                               f"(D={cpu.d:04X} X={cpu.x:04X} Y={cpu.y:04X} "
                               f"U={cpu.u:04X} S={cpu.s:04X})") from exc
        if cpu.steps > limit:
            raise RuntimeError(f"routine ${entry:04X} did not return")


def render(binary, level, frames, rom=None):
    code, base = load(binary)
    machine = Machine(code, base)
    machine.fast_delays = True
    if rom:
        image = open(rom, "rb").read()
        machine.rom[0x800:0x800 + len(image)] = image[:0x1800]
    else:
        machine.load_font("../work/reference/font/8x8.bin")

    cpu = machine.cpu
    cpu.dp = DP >> 8
    cpu.s = 0x3F00

    # a minimal player record: byte 3 is the level number
    machine.mem[PLAYER_RECORD + 3] = level
    machine.mem[DP + 0x46] = PLAYER_RECORD >> 8
    machine.mem[DP + 0x47] = PLAYER_RECORD & 0xFF
    machine.mem[DP + 0x48] = 1            # "in game"
    machine.mem[DP + 0x0C] = 0            # no game port

    # Perform the descriptor walk $BD2F does at $BD64-$BD95, without the HUD:
    # <$2F>/<$2B> edge 1, <$33>/<$2D> edge 2, <$1D> colour, <$3B> timing.
    table = 0xBBEF
    a = table + 14 * (level - 1)
    w = lambda off: (machine.mem[a + off] << 8) | machine.mem[a + off + 1]
    stream1, objects, stream2, ptr4 = w(0), w(2), w(4), w(6)
    vram1, vram2 = w(8), w(10)
    timing, colour = machine.mem[a + 12], machine.mem[a + 13]

    def poke16(addr, value):
        machine.mem[DP + addr] = (value >> 8) & 0xFF
        machine.mem[DP + addr + 1] = value & 0xFF

    poke16(0x2F, stream1)
    machine.mem[DP + 0x39] = machine.mem[stream1]
    poke16(0x22, objects)
    poke16(0x33, stream2)
    machine.mem[DP + 0x3A] = machine.mem[stream2] if stream2 else 0
    poke16(0x20, ptr4)
    poke16(0x2B, vram1)
    poke16(0x2D, vram2)
    poke16(0x02, vram1)
    machine.mem[DP + 0x3B] = timing
    machine.mem[DP + 0x1D] = colour
    machine.mem[DP + 0x36] = 40
    machine.mem[DP + 0x37] = 40
    machine.mem[DP + 0x35] = 0
    machine.mem[DP + 0x04] = 0
    machine.prc = 0x04          # as the game's init does ($A012: ORA #$04)

    for _ in range(frames):
        call(machine, 0xBE2D)
    return machine


def dump(machine, path):
    shape = machine.banks[5]
    colour = machine.banks[4]
    pixels = bytearray(320 * 200)
    for i in range(8000):
        s = shape[i]
        c = colour[i]
        on = (c >> 3) & 7
        off = c & 7
        row, col = divmod(i, 40)
        for bit in range(8):
            pixels[row * 320 + col * 8 + bit] = on if s & (0x80 >> bit) else off
    png.write_indexed(path, 320, 200, pixels, scale=2)
    print(f"  shape: {sum(1 for b in shape if b)} non-zero bytes, "
          f"colour: {sum(1 for b in colour if b)} -> {path}")


def main(argv):
    binary = argv[0] if argv else "../work/extract/PULSAR.bin"
    level = int(argv[1]) if len(argv) > 1 else 1
    out = argv[2] if len(argv) > 2 else "/dev/shm/opencode/true.png"
    frames = 200
    if "--frames" in argv:
        frames = int(argv[argv.index("--frames") + 1])
    rom = None
    if "--rom" in argv:
        rom = argv[argv.index("--rom") + 1]
    machine = render(binary, level, frames, rom)
    dump(machine, out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
