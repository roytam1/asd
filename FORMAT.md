# ASD Archive Format (ASD 0.1.x)

This document describes the on-disk format produced and consumed by ASD 0.1.x
(`asd.exe`, `unasd.exe`). All multi-byte integers are unsigned and stored in
little-endian byte order. There is no alignment or padding between fields.

The archive consists of a fixed header, a file-entry table, a one-byte
compression parameter, and a single solid LZ-style compressed data stream.

## 1. Overall layout

```text
+--------------------------------------+
| Magic "ASD01\x1A"              6 bytes |
+--------------------------------------+
| File count                    2 bytes |
+--------------------------------------+
| File entry 0                         |
| File entry 1                         |
| ...                                  |
| File entry (file_count - 1)          |
+--------------------------------------+
| asd_extra                     1 byte  |
+--------------------------------------+
| Compressed data stream        variable|
+--------------------------------------+
```

SFX files contain a platform-specific executable stub followed by an unmodified
archive of this exact layout. The archive begins at the stub size; the magic
bytes appear at that offset rather than at offset 0.

## 2. Header

| Field | Size | Value |
|---|---:|---|
| Magic | 6 bytes | `41 53 44 30 31 1A` (`"ASD01"` followed by byte `0x1A`) |
| File count | 2 bytes | Number of file entries, little-endian |

A file count of zero is rejected by existing decoders as an empty/corrupt
archive. The format field itself is 16-bit, so it can represent 0..65535
entries.

## 3. File entries

Each file entry has the following layout:

| Field | Size | Description |
|---|---:|---|
| Filename length | 1 byte | Number of bytes in the stored filename, 0..255 |
| Filename | variable | Exactly `filename_length` bytes; no NUL terminator is stored |
| File size | 4 bytes | Uncompressed size, little-endian |
| CRC-32 | 4 bytes | Standard IEEE CRC-32 of the file data, little-endian |
| Timestamp | 4 bytes | Packed DOS date/time, little-endian |
| Attributes | 2 bytes | Platform-specific attribute bits, little-endian |

### Filename

The filename is stored as raw bytes with an explicit one-byte length. It is not
NUL-terminated in the archive. Decoders append a NUL terminator when loading it
into memory. No directory tree entries are defined; the bytes are treated as a
file name.

### CRC-32

The checksum is the standard reflected CRC-32 (polynomial `0xEDB88320`),
initialized with `0xFFFFFFFF` and finalized with XOR `0xFFFFFFFF`, i.e. the
common CRC-32/ISO-HDLC value. The value stored in the archive is the finalized
value.

An empty file has CRC `0x00000000`.

### Timestamp

The 32-bit timestamp contains a 16-bit DOS time in the low half and a 16-bit
DOS date in the high half:

| Bits | Meaning |
|---:|---|
| 0..4 | Seconds divided by 2 (0..29) |
| 5..10 | Minutes (0..59) |
| 11..15 | Hours (0..23) |
| 16..20 | Day of month (1..31) |
| 21..24 | Month (1..12) |
| 25..31 | Year minus 1980 (0..127) |

### Attributes

The 16-bit attribute field is platform-specific:

- On DOS/Windows, the low bits use DOS file attribute flags:
  `0x01` read-only, `0x02` hidden, `0x04` system, `0x08` volume label,
  `0x10` directory, `0x20` archive.
- On Unix builds, the value stores the low 16 bits of the POSIX `st_mode`
  value (permission bits and file type bits that fit in 16 bits).

When the archive was created with the "disable attributes" switch (`-a`), the
field is written as zero.

## 4. Compression parameters

After the last file entry there is one byte:

```text
asd_extra: unsigned 8-bit value (0..255)
```

`asd_extra` extends the encoding of the longest match length. The current ASD
0.1.5 encoder defaults to `14`, but decoders must use whatever value is stored
in the archive. Older archives may contain other values (for example `20`).

## 5. Compressed data stream

All file contents are compressed as one continuous solid stream. File
boundaries are not marked in the stream; the decoder uses the per-file sizes
from the header to split the decoded output back into files. Matching history
continues across file boundaries.

The stream contains no explicit end marker. The total number of decoded bytes is
the sum of all file `file_size` fields. Decoders should stop once that many bytes
have been produced and ignore any trailing bits/bytes. Zero-length files are
handled by advancing to the next file before emitting the next byte.

### 5.1 History buffer

The decoder maintains a 4096-byte circular history buffer (`buffer_size =
4096`). Before decoding starts, all 4096 bytes are initialized to ASCII `'0'`
(`0x30`), matching the encoder's initialization. Let `bpos` be the current write
position in the buffer, initially 0.

Every decoded output byte (literal or match byte) is written to
`buffer[bpos]`, then `bpos` is advanced modulo 4096.

### 5.2 Token groups and control byte

Tokens are grouped in groups of up to 8. Each group starts with one control byte.
The bits of the control byte are processed from most significant bit (bit 7) to
least significant bit (bit 0):

- Bit value `0`: the next token is a **literal**.
- Bit value `1`: the next token is a **match** (two bytes follow).

Bits remaining in the final control byte after all output bytes have been
produced are unused/padding.

### 5.3 Literal token

A literal token consists of one raw byte:

```text
byte: decoded_data_byte
```

The byte is appended to the output and written into the history buffer at
`bpos`.

### 5.4 Match token

A match token consists of two bytes:

```text
byte 0: LLLL OOOO
        high nibble L = length code (0..15)
        low nibble  O = high 4 bits of the 12-bit position
byte 1: PPPP PPPP
        low 8 bits of the 12-bit position
```

The 12-bit position field is:

```text
pos = ((byte0 & 0x0F) << 8) | byte1        // 0..4095
```

The match length is determined by the high nibble `L`:

- `L < 15`: `length = L + 3` (range 3..17).
- `L == 15`: `length = 18 + asd_extra`.

For each byte of the match, the decoder copies one byte from the history buffer:

```text
src = (bpos - pos - 1) mod 4096
      = (bpos + 4096 - pos - 1) & 0x0FFF
c = buffer[src]
emit c
buffer[bpos] = c
bpos = (bpos + 1) mod 4096
```

Because the buffer is updated byte by byte, matches may overlap the current
output position (self-referencing matches). The effective backward distance is
`pos + 1`, so `pos = 0` copies the immediately preceding byte and `pos = 4095`
references a distance of 4096 bytes.

## 6. Example token layout

A control byte `0x81` (`1000 0001` binary) starts a group with:

1. Bit 7 = 1: match token, two bytes follow.
2. Bit 6 = 0: literal token, one byte follows.
3. Remaining bits (bits 5..0) are zero and would describe six more tokens if
   more output is required.

## 7. Compatibility notes

- Header fields and file entries are fixed-width and endian-defined; no
  platform struct layout is stored directly.
- The compressed stream uses only literal and match tokens described above; the
  hash table, hash chain depth, `asd_extra` tuning, and lazy-match decisions are
  encoder-only details and do not affect decoder compatibility.
- Existing decoders compare the stored per-file CRC-32 against the CRC computed
  from the emitted file bytes and report an error on mismatch.
