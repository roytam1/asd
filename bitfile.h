#ifndef _BITFILE_H
#define _BITFILE_H

#include <stdio.h>

#define B_EOF 0xFFFFFFFFUL

/* Size of the byte-level I/O buffer kept in every BITFILE. */
#define BITFILE_BUFSIZE 32768

#if defined(_MSC_VER) || defined(__BORLANDC__)
#define ASD_INLINE __inline
#else
#define ASD_INLINE inline
#endif

typedef struct bitfile {
    FILE *file;
    unsigned char mask;      /* kept for backwards compatibility (unused) */
    int rack;                /* kept for backwards compatibility (unused) */
    unsigned char *iobuf;    /* byte-level I/O buffer */
    unsigned int buf_pos;    /* input: next byte to read, output: bytes used */
    unsigned int buf_len;    /* input: valid bytes in iobuf */
    unsigned long bit_buf;   /* pending bits, valid bits are in the low bit_count bits */
    int bit_count;
    int eof_flag;
} BITFILE;

/* Fast byte fetch/peek/consume helpers shared by the decoder.
 * The next bit is always the most significant of the valid bits stored in
 * bit_buf. */
static ASD_INLINE int asd_bitfile_getbyte(BITFILE *bitfile)
{
    if (bitfile->buf_pos >= bitfile->buf_len)
    {
        if (bitfile->eof_flag)
            return -1;
        bitfile->buf_len = (unsigned int)fread(bitfile->iobuf, 1,
                                               BITFILE_BUFSIZE,
                                               bitfile->file);
        bitfile->buf_pos = 0;
        if (bitfile->buf_len == 0)
        {
            bitfile->eof_flag = 1;
            return -1;
        }
    }
    return (int)bitfile->iobuf[bitfile->buf_pos++];
}

/* Return the next count bits without consuming them.  If the input ends
 * before count bits are available, the missing low bits are zero padded and
 * *avail receives the number of bits that were actually available. */
static ASD_INLINE unsigned long asd_peek_bits(BITFILE *bitfile, int count,
                                              int *avail)
{
    int n;
    unsigned long mask;

    while (bitfile->bit_count < count)
    {
        int c = asd_bitfile_getbyte(bitfile);
        if (c < 0)
            break;
        bitfile->bit_buf = (bitfile->bit_buf << 8) | (unsigned long)(unsigned char)c;
        bitfile->bit_count += 8;
    }

    n = bitfile->bit_count;
    if (avail)
        *avail = (n < count) ? n : count;

    mask = (1UL << count) - 1UL;
    if (n >= count)
        return (bitfile->bit_buf >> (n - count)) & mask;
    return (bitfile->bit_buf << (count - n)) & mask;
}

static ASD_INLINE void asd_consume_bits(BITFILE *bitfile, int count)
{
    bitfile->bit_count -= count;
}

static ASD_INLINE unsigned long asd_get_bits(BITFILE *bitfile, int count)
{
    int avail;
    unsigned long value;

    if (count <= 0)
        return 0;
    if (count <= 24)
    {
        value = asd_peek_bits(bitfile, count, &avail);
        if (avail < count)
            return B_EOF;
        asd_consume_bits(bitfile, count);
        return value;
    }
    {
        unsigned long high = asd_get_bits(bitfile, count - 24);
        unsigned long low;
        if (high == B_EOF)
            return B_EOF;
        low = asd_get_bits(bitfile, 24);
        if (low == B_EOF)
            return B_EOF;
        return (high << 24) | low;
    }
}

static ASD_INLINE void asd_bitfile_putbyte(BITFILE *bitfile, int byte)
{
    if (bitfile->buf_pos >= BITFILE_BUFSIZE)
    {
        fwrite(bitfile->iobuf, 1, bitfile->buf_pos, bitfile->file);
        bitfile->buf_pos = 0;
    }
    bitfile->iobuf[bitfile->buf_pos++] = (unsigned char)byte;
}

static ASD_INLINE void asd_put_bits_small(BITFILE *bitfile,
                                          unsigned long code, int count)
{
    unsigned long mask = (1UL << count) - 1UL;
    bitfile->bit_buf = (bitfile->bit_buf << count) | (code & mask);
    bitfile->bit_count += count;
    while (bitfile->bit_count >= 8)
    {
        bitfile->bit_count -= 8;
        asd_bitfile_putbyte(bitfile,
                            (int)((bitfile->bit_buf >> bitfile->bit_count) & 0xFF));
    }
}

static ASD_INLINE void asd_put_bits(BITFILE *bitfile, unsigned long code,
                                    int count)
{
    if (count <= 0)
        return;
    if (count <= 16)
    {
        asd_put_bits_small(bitfile, code, count);
    }
    else
    {
        int high_count = count - 16;
        unsigned long high_mask = (1UL << high_count) - 1UL;
        asd_put_bits_small(bitfile, (code >> 16) & high_mask, high_count);
        asd_put_bits_small(bitfile, code & 0xFFFFUL, 16);
    }
}

unsigned long GetInputBitFilePos( BITFILE *bitfile);
unsigned long GetOutputBitFilePos( BITFILE *bitfile);
void          FseekInputBitFile(BITFILE *bitfile,long position);
void          FseekOutPutBitFile(BITFILE *bitfile,long position);
BITFILE       *OpenInputBitFile( char *name );
BITFILE       *OpenOutputBitFile( char *name );
void          OutputBit( BITFILE *bitfile, int bit );
void          OutputBits( BITFILE *bitfile, unsigned long code, int count );
int           InputBit( BITFILE *bitfile );
unsigned long InputBits( BITFILE *bitfile, int bit_count );
void          CloseInputBitFile( BITFILE *bitfile );
void          CloseOutputBitFile( BITFILE *bitfile );
void          FilePrintBinary( FILE *file, unsigned int code, int bits );

#endif
