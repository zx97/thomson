# 01 — Thomson `.k7` cassette container

The `.k7` files are *demodulated* tape images: the FSK audio is already decoded
into the byte stream that the machine's cassette loader sees. Two dumper
dialects are found in this repository.

## Block framing

```
leader/silence   0x01 (or 0x80) filler, variable length
sync             0x3C
[second sync]    0x5A            (only in the "3C 5A" dialect)
type             0x00 namefile | 0x01 data | 0xFF end of file
length           0..255, number of data bytes
data             <length> bytes
checksum         (type + length + sum(data)) & 0xFF
trailer          0x01
```

Between two blocks the dumper also emits a run of `0xFF` bytes followed by
`0x01 0x3C`, which is the physical resynchronisation gap. It carries no data.

Verified: 135/135 blocks of `pulsar-eliminator-yeti_to7.k7` and 194/194 blocks
of `coliseum_to7.k7` pass the checksum test.

## File assembly

A file on tape is a namefile block, one or more data blocks, then an end-of-file
block. Several files can follow each other on the same tape.

Namefile payload is 20 bytes:

```
 0.. 7  name
 8..10  extension  (BAS, BIN, DCL ...)
11      kind        (0x00 BASIC, 0x02 binary)
12..19  zero in these dumps (load/exec addresses were lost by the dumper)
```

## Container of a binary payload

Because the namefile addresses are zeroed, each binary payload carries its own
header and trailer:

```
+0   00                 container kind
+1   xxxx  (big endian) payload length = file size - 10
+3   xxxx  (big endian) load address
+5   ...   payload, loaded at the load address; first byte is the entry point
```

Trailer: `... FF FF 00 00 <load address>` (the address is zeroed in some
dumps). This is what gives the load address of every program:

| File | Payload | Load address | End |
|---|---|---|---|
| PULSAR.BIN | 10 990 | `$A000` | `$CAED` |
| ELIMIN.BIN | 7 466 | `$7000` | `$8D29` |
| YETI.BIN | 10 647 | `$A000` | `$C996` |
| COLI7.DCL | 10 327 | `$B7A9` | `$DFF0` |
| GLAD8.BIN | 28 160 | `$7200` | `$DFFF` |
| GLADSP7.BIN | 3 501 | `$8800` | `$955C` |

## The Loriciels original is protected

`Pulsar (1985) (Loriciels).k7` uses the `3C 5A` dialect, and its first file ends
normally but the following data uses a `0x80` leader with **no `3C` sync byte at
all**. That is the copy protection Daniel Coulom describes for Loriciels tapes.
The file is therefore not directly exploitable; the `yeti` compilation carries
the same Pulsar loader bytes (`FE 00 0F E6 6E 4C DA …`) in a clean, deprotected
form, and is what we analyse.

## MO5 cassettes are a different machine

The port only decodes the **TO7/TO7-70** memory image: the payload must start
with `86 CC` (TO7/70) or `86 8C` (TO7) and the tables are read at the TO7
addresses (`$BBEF`, `$A255`, …).  An MO5 cassette holds another program, for
another memory map and video circuit, and its blocks use a different dump
dialect (length counts the type and checksum, two's-complement checksum).

The loader recognises that dialect and says so rather than falling back
silently:

```
MO5 cassette (PULSAR loaded at $5C00): MO5 cassettes are incompatible with the
TO7/TO7-70
```

Do not treat an MO5 cassette as a source of "the same data": the extracted
890-byte file is only a loader, the rest of the tape is protected, and the
levels would in any case need a separate MO5 analysis.
