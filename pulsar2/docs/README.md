# Documentation index

All notes are in English.  Start with the packaging and port-rules notes;
the older notes are reference material and several of their terrain sections
are superseded.

| Note | Content | Status |
|---|---|---|
| [`10-terrain-painter-port.md`](10-terrain-painter-port.md) | the machine's painter and driver (`$BE2D`, `$BF4A..$C0BE`), translated and proven byte for byte | **current, authoritative** |
| [`11-rom-loader-and-pack-v6.md`](11-rom-loader-and-pack-v6.md) | reading `pulsar.bin` at run time, removing all original data from packages, generated-level fallback | **plan** |
| [`12-packaging.md`](12-packaging.md) | release build, per-target builds, checklist | **current** |
| [`13-port-rules.md`](13-port-rules.md) | port decisions: states, lives, difficulty, level transitions, input | **current** |
| [`01-k7-format.md`](01-k7-format.md) | the `.k7` cassette container | reference |
| [`02-to7-machine.md`](02-to7-machine.md) | TO7/TO7-70 memory map, video format, palette, I/O | reference |
| [`03-pulsar-analysis.md`](03-pulsar-analysis.md) | first static analysis, title/menu, keys, RLE, harness | reference |
| [`04-data-map.md`](04-data-map.md) | binary map, descriptor table, extracted regions | reference; **stream arithmetic superseded by 10** |
| [`05-video-analysis.md`](05-video-analysis.md) | the recorded playthrough, level windows, Scramble/Zaxxon lineage | reference |
| [`06-terrain-renderer.md`](06-terrain-renderer.md) | annotated disassembly of `$BF4A` | reference; **the `$C5A1` model is another routine; see 10** |
| [`07-terrain-decoded.md`](07-terrain-decoded.md) | first decoding of the streams, measurements | reference; **semantics superseded by 10** |
| [`08-bios-source-alignment.md`](08-bios-source-alignment.md) | BIOS entry points and the monitor listing | reference |
| [`09-sprites.md`](09-sprites.md) | sprite block format, inventory, per-level sets, object tables | **current** |
| [`thomson-to-kb/`](thomson-to-kb/) | extracted Thomson documentation | reference |
| [`ocr/`, `djvu/`](.) | OCR output and page images | reference |

The project skill `.opencode/skills/pulsar-port/SKILL.md` summarises the
working rules, commands and traps for an agent resuming the repository.
