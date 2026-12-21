#include "asd.h"

static void bitfile_flush_output(BITFILE *bitfile)
{
  if ( bitfile->buf_pos > 0 )
    {
      fwrite( bitfile->iobuf, 1, bitfile->buf_pos, bitfile->file );
      bitfile->buf_pos = 0;
    }
}



void FseekInputBitFile(BITFILE *bitfile, long position)
{
  fseek( bitfile->file, position, SEEK_SET );
  bitfile->buf_pos = 0;
  bitfile->buf_len = 0;
  bitfile->bit_buf = 0;
  bitfile->bit_count = 0;
  bitfile->eof_flag = 0;
  bitfile->rack = 0;
  bitfile->mask = 0x80;
}

void FseekOutPutBitFile(BITFILE *bitfile, long position)
{
  bitfile_flush_output( bitfile );
  fseek( bitfile->file, position, SEEK_SET );
  bitfile->bit_buf = 0;
  bitfile->bit_count = 0;
  bitfile->rack = 0;
  bitfile->mask = 0x80;
}

unsigned long GetInputBitFilePos( BITFILE *bitfile)
{
  fflush(bitfile->file);
  return (filelength(fileno(bitfile->file)));
}

unsigned long GetOutputBitFilePos( BITFILE *bitfile)
{
  bitfile_flush_output( bitfile );
  fflush(bitfile->file);
  return (filelength(fileno(bitfile->file)));
}

BITFILE *OpenOutputBitFile(char *name)
{
  BITFILE *bitfile;

  bitfile = (BITFILE *) calloc( 1, sizeof( BITFILE ) );
  if ( bitfile == NULL )
    {
      return( bitfile );
    }
  bitfile->iobuf = (unsigned char *) malloc( BITFILE_BUFSIZE );
  if ( bitfile->iobuf == NULL )
    {
      free( bitfile );
      return( NULL );
    }
  bitfile->file = fopen( name, "wb" );
  if ( bitfile->file == NULL )
    {
      free( bitfile->iobuf );
      free( bitfile );
      return( NULL );
    }
  bitfile->rack = 0;
  bitfile->mask = 0x80;
  return( bitfile );
}

BITFILE *OpenInputBitFile(char *name)
{
  BITFILE *bitfile;
  
  bitfile = (BITFILE *) calloc( 1, sizeof( BITFILE ) );
  if ( bitfile == NULL )
    {
      return( bitfile );
    }
  bitfile->iobuf = (unsigned char *) malloc( BITFILE_BUFSIZE );
  if ( bitfile->iobuf == NULL )
    {
      free( bitfile );
      return( NULL );
    }
  bitfile->file = fopen( name, "rb" );
  if ( bitfile->file == NULL )
    {
      free( bitfile->iobuf );
      free( bitfile );
      return( NULL );
    }
  bitfile->rack = 0;
  bitfile->mask = 0x80;
  return( bitfile );
}

void CloseOutputBitFile(BITFILE *bitfile)
{
  if ( bitfile->bit_count > 0 )
    {
      int byte = (int)((bitfile->bit_buf << (8 - bitfile->bit_count)) & 0xFF);
      asd_bitfile_putbyte( bitfile, byte );
    }
  bitfile_flush_output( bitfile );
  fclose( bitfile->file );
  free( bitfile->iobuf );
  free( bitfile );
}

void CloseInputBitFile(BITFILE *bitfile)
{
  fclose( bitfile->file );
  free( bitfile->iobuf );
  free( bitfile );
}

void OutputBit(BITFILE *bitfile,int bit)
{
  asd_put_bits( bitfile, bit ? 1UL : 0UL, 1 );
}

void OutputBits(BITFILE *bitfile,unsigned long code,int count)
{
  asd_put_bits( bitfile, code, count );
}

int InputBit(BITFILE *bitfile)
{
  if ( bitfile->bit_count == 0 )
    {
      int c = asd_bitfile_getbyte( bitfile );
      if ( c < 0 )
        {
          return( (int)B_EOF );
        }
      bitfile->bit_buf = (unsigned long)(unsigned char)c;
      bitfile->bit_count = 8;
    }
  bitfile->bit_count--;
  return( (int)((bitfile->bit_buf >> bitfile->bit_count) & 1UL) );
}

unsigned long InputBits(BITFILE *bitfile,int bit_count)
{
  return( asd_get_bits( bitfile, bit_count ) );
}

void FilePrintBinary(FILE *file,unsigned int code,int bits)
{
  unsigned int mask;
    
  mask = 1 << ( bits - 1 );
  while ( mask != 0 ) 
    {
      if ( code & mask )
	{
	  fputc( '1', file );
	}
      else
	{
	  fputc( '0', file );
	}
      mask >>= 1;
    }
}
