# ASD Archive Format

This document describes the archive format read and written by ASD 0.2.x
(`asd.exe` and `unasd.exe`). It is intended to be sufficient to implement a
compatible decoder or encoder.

There are two archive versions in the sources:

- **0.2.x** — the current format, written by `asd.exe` (`ASD02\x1a`).
- **0.1.x** — a legacy format, still readable by the decoder (`ASD01\x1a`).

## 1. Overall Layout

An archive is a prefix of file metadata followed by one solid compressed data
stream containing all files concatenated in metadata order.

```
Archive  := Magic
            FileCount
            FileEntry * FileCount
            [Version-specific data / entropy header]
            CompressedStream

Magic    := "ASD0" VersionByte 0x1A
            VersionByte is ASCII '1' or '2'
```

An archive may be preceded by an executable SFX stub; see section 8.

All byte-oriented integer fields in the header are stored little-endian
(low-order byte first). Each header byte is written as 8 bits MSB-first, so
the byte order on disk is simply the order of the 8-bit fields.

The file table is byte aligned. In 0.2 archives the 37-bit entropy header and
compressed stream begin immediately after the file table, so the compressed
stream is not necessarily aligned to a byte boundary.

The entire collection of file contents is treated as one continuous byte
stream. File boundaries are defined only by the per-file `FileSize` values.
A match in one file may copy bytes from earlier files in the same archive.

## 2. File Table

```
FileCount   := UInt24 in 0.2 archives
               UInt16 in 0.1 archives
```

`FileCount` is the number of `FileEntry` records that follow.

Each `FileEntry` is:

```
UInt8   NameLength
UInt8   Name[NameLength]     (no NUL terminator)
UInt32  FileSize
UInt32  FileCRC
UInt32  FileTime
UInt16  FileAttributes
```

- `NameLength` is the number of filename bytes that follow (0–255).
  On Windows the encoder strips a leading `X:` drive prefix if present.
  Path separators are stored as `\`; the Unix decoder translates `\` to `/`.
- `FileSize` is the uncompressed size in bytes.
- `FileCRC` is the standard reflected CRC-32 (polynomial `0xEDB88320`,
  initial value `0xFFFFFFFF`, final XOR `0xFFFFFFFF`) of the file content.
  An empty file has CRC `0`.
- `FileTime` is a DOS packed date/time value:
  - bits 0–4: seconds / 2 (0–29)
  - bits 5–10: minutes (0–59)
  - bits 11–15: hours (0–23)
  - bits 16–20: day (1–31)
  - bits 21–24: month (1–12)
  - bits 25–31: year − 1980 (0–127)
- `FileAttributes` contains the host file attributes (DOS attribute bits on
  Windows; Unix mode bits when created on Unix). It may be zero when the `-a`
  switch is used.

After the file table, a 0.1 archive has one extra byte:

```
UInt8 AsdExtra       (0.1 only)
```

For 0.2 archives there is no such byte; the entropy header described below
starts immediately.

## 3. Bitstream Conventions

All entropy-coded data is written MSB-first:

- The first bit of an `OutputBits(value, count)` call is bit
  `count - 1` of `value`, and the last is bit 0.
- A byte's bit 7 is emitted before bit 6, and so on.
- Multi-byte header values are formed by successive 8-bit reads/writes in
  low-to-high byte order.
- If the final compressed token does not end on a byte boundary, the final
  byte is padded with zero bits in the low positions. These padding bits do
  not form additional tokens.

Bitwise helper: `ReadBits(n)` returns the next `n` bits as an unsigned
integer, with the first bit read becoming the most significant bit.

## 4. 0.2.x Entropy Header

Immediately after the file table, a 0.2 archive contains 37 bits:

```
4 bits   WindowBits
5 bits   BufferBits
7 bits   OffsetHuffRescaleFactor
7 bits   OffsetHuffRehuffFactor
7 bits   LiteralHuffRescaleFactor
7 bits   LiteralHuffRehuffFactor
```

Derived values:

```
WindowSize       = 1 << WindowBits
BufferSize       = 1 << BufferBits
MinHit           = 2
MaxMatchLength   = WindowSize + MinHit          (WindowSize + 2)

LiteralNumCodes  = 256 + (WindowBits - 1) * 4
OffsetNumCodes   = BufferBits * 2

LiteralRescale   = LiteralNumCodes * LiteralHuffRescaleFactor
LiteralRehuff    = LiteralNumCodes * LiteralHuffRehuffFactor
OffsetRescale    = OffsetNumCodes  * OffsetHuffRescaleFactor
OffsetRehuff     = OffsetNumCodes  * OffsetHuffRehuffFactor
```

Current encoder defaults are `WindowBits = 15` (32 KiB maximum match length)
and `BufferBits = 20` (1 MiB ring buffer/dictionary); the `-mdA`…`-mdH`
switches select `BufferBits` 16–23. Maximum valid `WindowBits` is 15 because
it is a 4-bit field.

## 5. 0.2.x Symbols and Bit Layout

The stream is an LZ77-style sequence of tokens. Each token is either a
literal byte or a (length, offset) match.

### 5.1 Literal alphabet and match lengths

The literal Huffman alphabet contains `LiteralNumCodes` symbols:

- `0..255`: literal output byte.
- `256..LiteralNumCodes-1`: match length code.

Let `L` be a match length. The encoder emits `MinHit = 2` minimum history
bytes conceptually; valid encoded match lengths start at `L = 3`.
Define:

```
o = L - 3
```

Encoding of `o`:

- If `o < 8`:
  - symbol = `256 + o`
  - extra bit count = `0`
- Otherwise:
  - `j = floor(log2(o)) - 2` (so `j >= 1` and `o >> j` is in `4..7`)
  - symbol = `260 + 4*j + ((o >> j) & 3)`
  - extra bit count = `j`
  - extra value = `o & ((1 << j) - 1)`, written as `j` bits.

Decoding a match-length symbol `d`:

```
if d <= 263:
    o = d - 256
    extra_bits = 0
else:
    k      = d - 264
    j      = (k >> 2) + 1
    q      = k & 3
    extra_bits = j
    val    = ReadBits(j)
    o      = (1 << (j + 2)) + (q << j) + val

L = o + 3
```

The maximum representable length is `2^WindowBits + 2`.

### 5.2 Offset alphabet and match offsets

The offset Huffman alphabet contains `OffsetNumCodes = 2 * BufferBits`
symbols, indexed from `0`.

A match stores `pos`, where the copy distance back from the current output
position is `pos + 3`:

```
distance = pos + 3
```

Offset symbol encoding:

- If `0 <= pos <= 3`:
  - offset symbol = `pos`
  - extra bit count = `2`
  - extra value = `pos`, written as 2 bits.
- Otherwise (`pos >= 4`):
  - The offset symbol `s` and extra bits are determined as follows.
    Find the unique `m >= 2` such that `2^m <= pos < 2^(m+1)`.
    There are two symbols for each `m`:

    ```
    even symbol: 2*m
        base      = 2^m
        extra_bits = m - 1
        extra_value = pos - base

    odd symbol:  2*m + 1
        base      = 2^m + 2^(m-1)
        extra_bits = m - 1
        extra_value = pos - base
    ```

Decoding an offset symbol `c`:

```
if c < 4:
    pos = ReadBits(2)
else:
    extra_bits = (c - 2) / 2
    extra_val  = ReadBits(extra_bits)
    pos = (1 << (c / 2))
        + ((c % 2) * (1 << ((c - 2) / 2)))
        + extra_val
```

The offset symbols cover `pos` values from `0` through
`2^BufferBits - 1`.

### 5.3 Token emission order

For each token in the stream:

**Literal token**

```
LiteralCode(byte value 0..255)    (adaptive literal Huffman)
```

**Match token**

```
LiteralCode(match-length symbol)  (adaptive literal Huffman)
[length extra bits, if any]
OffsetCode(offset symbol)         (adaptive offset Huffman)
[offset extra bits, if any]
```

The adaptive state updates happen after the corresponding symbol is
encoded/decoded and after its Huffman code has been read/written, but before
the following token's Huffman code. Extra bits are raw bits and do not update
either Huffman model.

## 6. Adaptive Huffman Coding

Both the literal and offset alphabets use the same deterministic adaptive
Huffman variant. A decoder must build the exact same trees as the encoder.

### 6.1 Initial state

For each alphabet of `N` symbols:

- Leaf counts `count[0..N-1]` are initialized to `1`.
- Internal node counts start at `0`.
- Counters `huffCounter` and `scaleCounter` start at `0`.
- An initial tree is built from the all-ones leaf counts.

### 6.2 Tree representation

A tree has `N` leaves at indices `0..N-1` and `N-1` internal nodes at indices
`N .. 2N-2`. The root is index `2N-2`.

For each internal node at index `p`:

```
low[p - N]  = first child selected
high[p - N] = second child selected
```

Each child also records its parent:

```
from[child] = p
```

The root's parent is not used; in this implementation it remains less than `N`.

### 6.3 Deterministic tree construction

While more than one node remains unselected:

1. Select the unselected node with the smallest key `(count[node], node)`.
   That is, smaller count wins; ties are broken by the smaller node index.
   This first node is `first`.
2. Select the next smallest unselected node `second` using the same key.
   (The just-created parent node is not available until the next merge.)
3. Create a new internal node at the current `rootNode` index, starting at
   `N` and incrementing after each merge:
   - `count[rootNode] = count[first] + count[second]`
   - `from[first] = rootNode`
   - `from[second] = rootNode`
   - `low[rootNode - N] = first`
   - `high[rootNode - N] = second`
4. Mark both children selected; continue until one node remains (the root).

Note that `low` is the first (smaller-key) child and `high` is the second
child. A bit value of `0` selects `low[i]`; a bit value of `1` selects
`high[i]`.

Huffman code bits are written/read from root to leaf:

```
encoder: for a leaf, follow from[] upward, recording whether the child was
         high (1) or low (0). The first direction from the root is the most
         significant code bit.
decoder: start at node 2N-2; for each bit, choose low[node - N] for 0 or
         high[node - N] for 1 until node < N.
```

### 6.4 Count updates, rebuilds, and rescaling

Literal tree updates happen once per decoded/encoded literal symbol (including
match-length symbols). Offset tree updates happen once per decoded/encoded
offset symbol.

For the literal model:

```
count[symbol]++
huffCounter++
scaleCounter++

if huffCounter > LiteralRehuff:
    rebuild literal tree from current leaf counts
    huffCounter = 0

if scaleCounter > LiteralRescale:
    scaleCounter = 0
    for each leaf i:
        count[i] = count[i] / 2
        if count[i] == 0:
            count[i] = 1
```

The comparisons are strict `>`. Rebuild is checked before rescale when both
conditions hold in the same update.

The offset model uses the same rules with:

- `count` = offset leaf counts
- `huffCounter` / `OffsetRehuff`
- `scaleCounter` / `OffsetRescale`

A rebuild changes only the tree structure/derived codes; the leaf counts are
not cleared. Rescaling changes leaf counts and takes effect for the next tree
rebuild (the current tree remains in use until a rebuild is triggered).

## 7. Ring Buffer, Output, and File Boundaries

The decoder maintains a ring buffer of `BufferSize = 1 << BufferBits` bytes,
initialized to the byte `'0'` (`0x30`), with write position `bpos = 0`.

For each output byte:

```
if literal:
    byte = literal_value
else:
    source = (bpos + BufferSize - pos - 3) & (BufferSize - 1)
    byte   = ring[source]

ring[bpos] = byte
bpos       = (bpos + 1) & (BufferSize - 1)
write byte to current output file (unless test mode)
update current file's CRC
currentFileBytes++
```

For a match, this is repeated `L` times. Because `ring[bpos]` is written
immediately, overlapping matches are naturally supported. The source index
uses the current `bpos` and ring position; if `pos + 3` exceeds the ring
size, the mask implements modulo `BufferSize`.

The concatenated stream is split according to the file table:

- Starting with the first file, bytes are attributed to the current file until
  `currentFileBytes == currentFile.FileSize`.
- The current file is then verified against its stored CRC and closed, and the
  next file is opened. This check happens per output byte, including inside a
  match copy, so a match may span a file boundary.
- After the last file, no more output is produced. The decoder may consume
  padding bits / hit end-of-file while probing for the next literal symbol;
  the stream ends once all declared file sizes have been produced.

## 8. SFX Archives

An SFX file is:

```
SFXStub (platform-specific executable stub)
Archive (starting with "ASD0...")
```

The stub length is the platform-specific `sfx_data_size` value defined by
`sfx_windows.h` or `sfx_linux.h` (the stub is generated by `sfx` conversion).
The decoder detects SFX files by checking for the magic at offset
`sfx_data_size` if the file does not begin with `ASD`.

## 9. Legacy 0.1.x Format

Version 0.1 archives are read-only in this codebase. They use:

```
Magic      = "ASD01\x1a"
FileCount  = UInt16
FileEntry* (same file entry layout as section 2)
AsdExtra   = UInt8
```

The compressed stream is byte-aligned and uses a fixed 4096-byte ring buffer
initialized to `'0'` (`0x30`), `bpos = 0`, and `minhit = 3`.

Each control byte `d` supplies up to 8 token flags, tested from bit 7 to bit 0
(implemented by testing `k = 128, 64, 32, 16, 8, 4, 2, 1`; if `d >= k`,
subtract `k` and decode a match, otherwise decode a literal):

- **Literal flag clear**: read one byte and output it.
- **Match flag set**: read two bytes `i` and `j`:
  - `hit = (i >> 4) + 3`
  - if `hit == 18` (i.e. `15 + minhit`), `hit += AsdExtra`
  - `pos = ((i & 0x0F) << 8) | j`
  - copy `hit` bytes from `ring[(bpos + 4096 - pos - 1) & 4095]`,
    updating the ring, CRC, and file counters per byte.

The 0.1 stream ends by file-boundary/EOF detection in the same way as 0.2.

## 10. Decoder Algorithm Summary (0.2)

1. Read magic and version; skip SFX stub if present.
2. Read `FileCount` and file table.
3. Read the 37-bit entropy header and derive all parameters.
4. Initialize ring buffer with `'0'`, counts to 1, and build both trees.
5. Repeatedly:
   - decode a literal symbol from the literal tree;
   - if it is `0..255`, emit it as a literal byte;
   - if it is `>=256`, decode length, decode offset symbol from the offset
     tree, decode offset extra bits, then copy the match;
   - apply the adaptive counter/rebuild/rescale rules after each symbol;
   - distribute output bytes across files according to `FileSize`, checking
     CRC at each boundary.
6. Verify all files and finish when all declared bytes have been produced.
