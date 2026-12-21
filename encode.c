#include "asd.h"




#define window_size 	16
//more than minhit to be encoded = 3 at least
#define minhit 	2
#define buffer_size	4096

#define hash_size       4096

//w_total to make code smaller ;)
#define max_w_total (window_size+minhit+256)
#define w_total  (window_size+minhit+asd_extra)
int left_in_window;
static unsigned int wpos,bpos;

int match_length,match_position;
int i,j,k,l,m,c;
//FILE *infile,*outfile;

static unsigned char asd_extra;

//I'll do this static since it only uses small memmories with a 4k buffer..
struct
{
  unsigned int next;
  unsigned int prev;
} hash_item[buffer_size];


//gives values from 0-4095
#define HASH(char1,char2,char3) ((((char1)*251+(char2))*251+(char3)) & 0xFFF)

//mirrored copies make circular reads contiguous
static unsigned char window[2*max_w_total];
static unsigned char buffer[2*buffer_size];

//sort above hashes here (points to first hash_item)
unsigned int hash_table[hash_size];

#define EMPTY    0xFFFF

//hash_item[x].prev  >4095 then a hash_tree object (5000 to be safe ;) )
#define HASH_PREV_OFFSET    5000

//how deep in the hash chain we should go
unsigned int HASH_DEEP;



FILE *t1,*t2;



unsigned long count;


//functions
void hashinit(void);
static ASD_INLINE void findmatch_hash(void);
static ASD_INLINE void add_to_buffer(void);
void encode(unsigned int,unsigned char, FILE*,FILE*);







void hashinit(void)
{
  i=0;
  while (i<(2*buffer_size))
    {
      buffer[i]='0';
      i++;
    }
  i=0;
  while (i<buffer_size)
    {
      hash_item[i].next=EMPTY;
      hash_item[i].prev=EMPTY;
      i++;
    }
  i=0;
  while (i<hash_size)
    {
      hash_table[i]=EMPTY;
      i++;
    }
}


static ASD_INLINE void findmatch_hash(void)
{
  unsigned int n_hash,h_deep_count;
  unsigned int limit,cap,t,pos_i;
  unsigned int wt;
  const unsigned char *wp;
  const unsigned char *bp;
  
  wt=(unsigned int)w_total;

  //hash way  
  h_deep_count=0;

  n_hash=hash_table[HASH(window[wpos],window[wpos+1],window[wpos+2])];
  
  if (n_hash==EMPTY)  return;

  wp=&window[wpos];
  
  while (n_hash!=EMPTY)
    {
      h_deep_count++;

      /* matches of length <= minhit are never emitted, so a candidate has to
	 agree with the first three bytes to be useful */
      bp=&buffer[(n_hash+buffer_size-2u) & (buffer_size-1)];
      if ((bp[0]==wp[0]) && (bp[1]==wp[1]) && (bp[2]==wp[2]))
	{
	  /* maximum length this candidate could possibly produce */
	  limit=(buffer_size+bpos-(n_hash-1u)) & (buffer_size-1);
	  cap=limit+1;
	  if (cap>wt) cap=wt;

	  /* a candidate can only improve the match if it is longer than the best */
	  if ((cap>2) && (cap>(unsigned int)match_length))
	    {
	      /* first three bytes are already known to match */
	      t=3;
	      while ((t<=(unsigned int)match_length) && (wp[t]==bp[t]))
		t++;

	      if (t>(unsigned int)match_length)
		{
		  pos_i=t;
		  while ((pos_i<cap) && (wp[pos_i]==bp[pos_i]))
		    pos_i++;
		  match_length=(int)pos_i;
		  match_position=(int)((buffer_size+bpos-(n_hash-1u)) & (buffer_size-1));

		  //if max match hit found return
		  if (match_length>=(int)wt) return;
		}
	    }
	}

      //next
      n_hash=hash_item[n_hash].next;
      if (h_deep_count==HASH_DEEP) break;
    }
}




static ASD_INLINE void add_to_buffer(void)
{
  int hash_value;
  unsigned int prev;
  unsigned int head;
 
  //add char in window to buffer (wpos has last value)
  {
    unsigned char ch;
    ch=window[wpos];
    buffer[bpos]=ch;
    buffer[bpos+buffer_size]=ch;
  }
    
  //first we give it a hash value
  hash_value=HASH(buffer[(bpos+buffer_size-2) & (buffer_size-1)],
		  buffer[(bpos+buffer_size-1) & (buffer_size-1)],
		  buffer[bpos]);
  
  //first remove old hash_item[bpos]
  prev=hash_item[bpos].prev;
  if ((prev>=HASH_PREV_OFFSET) && (prev!=EMPTY))
    {
      unsigned int nxt;
      nxt=hash_item[bpos].next;
      hash_table[(prev-HASH_PREV_OFFSET)]=nxt;
      if (nxt!=EMPTY) hash_item[nxt].prev=prev;
    }
  else
    {
      if (prev!=EMPTY)
	{
	  unsigned int nxt;
	  nxt=hash_item[bpos].next;
	  hash_item[prev].next=nxt;
	  if (nxt!=EMPTY) hash_item[nxt].prev=prev;
	}
    }
  
  //now insert hash in table
  head=hash_table[hash_value];
  if (head!=EMPTY)
    {
      hash_item[head].prev=bpos;
      hash_item[bpos].next=head;
    }
  else
    {
      hash_item[bpos].next=EMPTY;
    }
  
  hash_table[hash_value]=bpos;
  hash_item[bpos].prev=HASH_PREV_OFFSET+hash_value;
  
  //and last increase buffer value
  bpos=(bpos+1)&(buffer_size-1);
}




void encode(unsigned int hash_level_deep, unsigned char asd_extra_value, FILE *infile, FILE *outfile)
{
  unsigned char code[17]; //holds chars to be written to file
  unsigned long code_count;
  unsigned char mask;
  unsigned long fsize,fstatus;
  double d1,d2,d3;
  AsdReader reader;
  AsdWriter writer;
  unsigned int wtotal;
  int have_pending,pending_len,pending_pos,is_pending;
  int cur_len,cur_pos,next_len,next_pos;
  unsigned char lit;
 
  //set HASH_DEEP
  HASH_DEEP=hash_level_deep;

  //init hash_table
  hashinit();

  //filesize
  fsize=filelength(fileno(infile));

  fstatus=0;
  printf("\n100%% left to compress.  ");
  count=0;
  asd_extra=asd_extra_value;
  wtotal=(unsigned int)w_total;

  asd_reader_init(&reader,infile);
  asd_writer_init(&writer,outfile);

  //save asd_extra byte
  asd_writer_putc(&writer,asd_extra);
 
  wpos=0;
  bpos=0;
  left_in_window=0;

  //read chars to window
  for (i=0; ((i<(int)wtotal) && ((c=asd_reader_getc(&reader))!=EOF));i++)
    {
      window[left_in_window]=c;
      window[left_in_window+wtotal]=c;
      left_in_window++;
    }

  code[0]=0;
  code_count=1;
  mask=128;
  have_pending=0;

#define CONSUME_BYTE() \
  do { \
    add_to_buffer(); \
    if ((c=asd_reader_getc(&reader))!=EOF) \
      { \
	window[wpos]=c;window[wpos+wtotal]=c;wpos++; \
	if (wpos>=wtotal) wpos-=wtotal; \
      } \
    else \
      { \
	wpos++; \
	if (wpos>=wtotal) wpos-=wtotal; \
	left_in_window--; \
      } \
  } while (0)

#define EMIT_MATCH(mlen,mpos) \
  do { \
    l=(mlen); \
    if (l==(int)wtotal) l=window_size+minhit; \
    code[0]=code[0]+mask; \
    code[code_count++] = (unsigned char) (((l-minhit-1)*16)+(((mpos)&0x0F00)>>8)); \
    code[code_count++] = (unsigned char) ((mpos) & 0x00ff); \
  } while (0)

  //loop until we break ;)
  while (1)
    {
      if (have_pending)
	{
	  match_length=pending_len;
	  match_position=pending_pos;
	  have_pending=0;
	  is_pending=1;
	}
      else
	{
	  match_length=0;
	  match_position=0;
	  //findmatch_raw();
	  findmatch_hash();
	  is_pending=0;
	}

      //if (match_length>16) match_length=16;
      if ((match_length<(int)wtotal) && (match_length>(window_size+minhit)))
	match_length=17;
      if (match_length==18) match_length=17;

      if (match_length>minhit)
	{
	  cur_len=match_length;
	  cur_pos=match_position;

	  if ((!is_pending) && (cur_len<(int)wtotal) && (left_in_window>1))
	    {
	      lit=(unsigned char)window[wpos];
	      CONSUME_BYTE();

	      if (left_in_window>=1)
		{
		  match_length=0;
		  match_position=0;
		  findmatch_hash();
		  if ((match_length<(int)wtotal) && (match_length>(window_size+minhit)))
		    match_length=17;
		  if (match_length==18) match_length=17;
		  next_len=match_length;
		  next_pos=match_position;
		}
	      else
		{
		  next_len=0;
		  next_pos=0;
		}

	      if (next_len>cur_len)
		{
		  //emit literal, keep the better match for the next round
		  count++;
		  code[code_count++]=lit;
		  pending_len=next_len;
		  pending_pos=next_pos;
		  have_pending=1;
		}
	      else
		{
		  //take the current match, first byte was already consumed
		  count=count+cur_len;
		  EMIT_MATCH(cur_len,cur_pos);
		  for (i=1;i<cur_len;i++) CONSUME_BYTE();
		}
	    }
	  else
	    {
	      count=count+cur_len;
	      EMIT_MATCH(cur_len,cur_pos);
	      for (i=0;i<cur_len;i++) CONSUME_BYTE();
	    }
	}
      else
	{
	  count++;

	  //no hit
	  code[code_count++]=window[wpos];

	  //add the last char in window to buffer then read new char to window
	  CONSUME_BYTE();
	}
      mask=mask>>1;

      if (mask==0)
	{
	  for (i = 0; i < (int)code_count; i++)
	    asd_writer_putc(&writer,code[i]);
	  code[0]=0; code_count = 1; mask = 128;
	}

      fstatus++;
      //print status 
      if (fstatus>(20020))
	{
	  fstatus=0;
	  _gotoxy(0,_wherey());
	  if (fsize>100)
	    printf("%ld %% left to compress.     ",(100-(count/(fsize/100))) );
	  else
	    printf("100 %% left to compress.     ");
	}
      if (left_in_window<1) break;
    }

#undef CONSUME_BYTE
#undef EMIT_MATCH

  //send last stuff in code[]
  if (code_count > 1) 
    {
      for (i = 0; i < (int)code_count; i++) asd_writer_putc(&writer,code[i]);
    }
  asd_writer_flush(&writer);
  _gotoxy(0,_wherey());
  fflush(infile);
  fflush(outfile);

  tc(YELLOW);printf("- ");tc(NORMAL);
  printf("infile:%ld     outfile:%ld    ",filelength(fileno(infile)),filelength(fileno(outfile)));

  d1=(double) (filelength(fileno(infile)));
  d2=(double) (filelength(fileno(outfile)));
  d1=d1/10;d2=d2/10;

  if ((d1/100)!=0)
    d3=(d1-d2) / (d1/100);
  else
    d3=0;

  printf(" => Saved %.2f%%      ",d3);
  printf("\r\n");
}
