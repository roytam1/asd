//#include <time.h>
#include "asd.h"


#ifdef __MAIN__
#include <time.h>
#endif

unsigned int e_minhit;
unsigned int window_size;
unsigned long hash_size;
unsigned long bmask;
unsigned long e_buffer_size;
unsigned char *e_buffer;
unsigned int mask1,mask2;
long left_in_window;
unsigned long e_bpos;
unsigned long match_length;
unsigned long match_position;
unsigned long i,j,k,l,c;

struct my_hash_item
{
  unsigned long next;
  unsigned long prev;
};
struct my_hash_item *hash_item;

/* for code table */
unsigned long cw_bits,cp_bits;
unsigned long cw_value,cp_value;
unsigned long cw_code,cp_code;

unsigned long w_total;
unsigned long *hash_table;
unsigned long EMPTY;
unsigned long HASH_PREV_OFFSET;

unsigned long HASH_DEEP;

/* buffered input for the encoder */
static unsigned char enc_iobuf[65536];
static unsigned int enc_ipos=0;
static unsigned int enc_ilen=0;
static FILE *enc_ifile=NULL;
static int enc_ieof=0;

static ASD_INLINE int enc_getc(void)
{
  if (enc_ipos>=enc_ilen)
    {
      if (enc_ieof) return EOF;
      enc_ilen=(unsigned int)fread(enc_iobuf,1,sizeof(enc_iobuf),enc_ifile);
      enc_ipos=0;
      if (enc_ilen==0)
        {
          enc_ieof=1;
          return EOF;
        }
    }
  return (int)enc_iobuf[enc_ipos++];
}



/* adaptive huffman variables */
int E_LITERAL_NUM_CODES;
unsigned long *e_literal_count;
int *e_literal_high_tree;
int *e_literal_low_tree;
short *e_literal_counted_tree;
int *e_literal_from_tree;
unsigned long *e_literal_code_value;
int *e_literal_code_bits;
int e_literal_huff_counter=0;
unsigned long e_literal_scale_counter=0;
int e_literal_rehuff;
unsigned int e_literal_rescale;
int E_OFFSET_NUM_CODES;
unsigned long *e_offset_count;
int *e_offset_high_tree;
int *e_offset_low_tree;
short *e_offset_counted_tree;
int *e_offset_from_tree;
unsigned long *e_offset_code_value;
int *e_offset_code_bits;
int e_offset_huff_counter=0;
unsigned long e_offset_scale_counter=0;
int e_offset_rehuff;
unsigned int e_offset_rescale;






/* functions */
void hashinit(void);
void findmatch_hash(int);
void add_to_buffer(void);
void encode(unsigned long, unsigned int, unsigned int, unsigned int,unsigned int, unsigned int, unsigned int, FILE*, BITFILE*);
void calc_pos(unsigned long);
void calc_win(unsigned long);
unsigned long HASH(unsigned char,unsigned char,unsigned char);
int e_literal_get_lowerst(void);
int e_literal_huff_code(BITFILE*,int);
void e_literal_build_tree(void);
void e_literal_prepare_codes(void);
void e_literal_rescale_counts(void);
int e_offset_get_lowerst(void);
int e_offset_huff_code(BITFILE*,int);
void e_offset_build_tree(void);
void e_offset_prepare_codes(void);
void e_offset_rescale_counts(void);



unsigned long HASH(unsigned char char1,unsigned char char2,unsigned char char3)
{
  return (((char1 ^ (char2<<mask1)) ^ (char3<<mask2)) & (e_buffer_size-1));
}



void e_literal_rescale_counts()
{
  int i;
  for (i=0; i<E_LITERAL_NUM_CODES; i++)
    {
      e_literal_count[i]=e_literal_count[i]/2;
      if (e_literal_count[i]==0)
	{
	  e_literal_count[i]=1;
	}
    }
}

void e_offset_rescale_counts()
{
  int i;
  for (i=0; i<E_OFFSET_NUM_CODES; i++)
    {
      e_offset_count[i]=e_offset_count[i]/2;
      if (e_offset_count[i]==0)
	{
	  e_offset_count[i]=1;
	}
    }
}


int e_literal_get_lowerst()
{
  int i,lowerst;
  unsigned long lowerst_val=0xFFFFFFFF;
  for (i=0; i<(E_LITERAL_NUM_CODES*2); i++)
    {
      if ((e_literal_counted_tree[i]==0) &&  (e_literal_count[i]!=0) && (e_literal_count[i]<lowerst_val))
	{
	  lowerst_val=e_literal_count[i];
	  lowerst=i;
	}
    }
  return(lowerst);
}

int e_offset_get_lowerst()
{
  int i,lowerst;
  unsigned long lowerst_val=0xFFFFFFFF;
  for (i=0; i<(E_OFFSET_NUM_CODES*2); i++)
    {
      if ((e_offset_counted_tree[i]==0) &&  (e_offset_count[i]!=0) && (e_offset_count[i]<lowerst_val))
	{
	  lowerst_val=e_offset_count[i];
	  lowerst=i;
	}
    }
  return(lowerst);
}

/* Huffman tree builder using a sorted leaf queue and the implicitly sorted
 * queue of newly created parent nodes.  This is O(N log N) and produces the
 * exact same tree as the original O(N^2) scan, including lowest-index tie
 * breaking. */
#define HUFF_HEAP_MAX 1024

static void e_build_tree_generic(int n, unsigned long *count,
                                 short *counted, int *low, int *high,
                                 int *from)
{
  int order[HUFF_HEAP_MAX];
  int tmpbuf[HUFF_HEAP_MAX];
  int bin[256];
  int *src,*dst;
  int i,pass,passes,shift,sum,b,idx,nbins;
  int li,pi,root_node;
  int leaf_idx;
  unsigned long leaf_cnt;
  unsigned long k;
  unsigned long pc;
  unsigned long maxc,m;

  /* Not needed by the queue-based builder, but keep the caller's
   * compatibility array zeroed. */
  (void)counted;

  maxc=0;
  for (i=0; i<n; i++)
    {
      order[i]=i;
      if (count[i]>maxc) maxc=count[i];
    }

  /* Stable LSD radix sort of leaves by count.  Stability keeps equal
   * counts ordered by their original index, matching the original scan's
   * tie breaking. */
  passes=1;
  m=maxc>>8;
  while (m!=0 && passes<4)
    {
      passes++;
      m>>=8;
    }
  src=order;
  dst=tmpbuf;
  for (pass=0; pass<passes; pass++)
    {
      shift=pass*8;
      nbins=(passes==1) ? (int)maxc+1 : 256;
      for (i=0; i<nbins; i++) bin[i]=0;
      for (i=0; i<n; i++) bin[(count[src[i]]>>shift)&0xFF]++;
      sum=0;
      for (i=0; i<nbins; i++)
        {
          b=bin[i];
          bin[i]=sum;
          sum+=b;
        }
      for (i=0; i<n; i++)
        {
          idx=src[i];
          dst[bin[(count[idx]>>shift)&0xFF]++]=idx;
        }
      if (dst==order) { src=order; dst=tmpbuf; }
      else { src=tmpbuf; dst=order; }
    }

  li=0;
  pi=n;
  root_node=n;
  leaf_idx=src[0];
  leaf_cnt=count[leaf_idx];
  while (root_node < (n*2-1))
    {
      int si,sj;

      pc=(pi<root_node) ? count[pi] : 0;
      if ((leaf_idx>=0) && ((pi>=root_node) ||
                            (leaf_cnt<pc) ||
                            ((leaf_cnt==pc) && (leaf_idx<pi))))
        {
          si=leaf_idx;
          li++;
          if (li<n) { leaf_idx=src[li]; leaf_cnt=count[leaf_idx]; }
          else leaf_idx=-1;
        }
      else
        si=pi++;

      k=count[si];

      pc=(pi<root_node) ? count[pi] : 0;
      if ((leaf_idx>=0) && ((pi>=root_node) ||
                            (leaf_cnt<pc) ||
                            ((leaf_cnt==pc) && (leaf_idx<pi))))
        {
          sj=leaf_idx;
          li++;
          if (li<n) { leaf_idx=src[li]; leaf_cnt=count[leaf_idx]; }
          else leaf_idx=-1;
        }
      else
        sj=pi++;

      count[root_node]=count[sj]+k;
      from[si]=root_node;
      from[sj]=root_node;
      low[root_node-n]=si;
      high[root_node-n]=sj;
      root_node++;
    }
}

void e_literal_build_tree()
{
  e_build_tree_generic(E_LITERAL_NUM_CODES,e_literal_count,
                       e_literal_counted_tree,e_literal_low_tree,
                       e_literal_high_tree,e_literal_from_tree);
  e_literal_prepare_codes();
}

void e_offset_build_tree()
{
  e_build_tree_generic(E_OFFSET_NUM_CODES,e_offset_count,
                       e_offset_counted_tree,e_offset_low_tree,
                       e_offset_high_tree,e_offset_from_tree);
  e_offset_prepare_codes();
}

void e_literal_prepare_codes()
{
  int node_stack[HUFF_HEAP_MAX];
  unsigned long code_stack[HUFF_HEAP_MAX];
  int len_stack[HUFF_HEAP_MAX];
  int sp=0;

  node_stack[sp]=(E_LITERAL_NUM_CODES*2)-2;
  code_stack[sp]=0;
  len_stack[sp]=0;
  sp++;
  while (sp>0)
    {
      int node;
      unsigned long code;
      int len;
      sp--;
      node=node_stack[sp];
      code=code_stack[sp];
      len=len_stack[sp];
      if (node<E_LITERAL_NUM_CODES)
        {
          e_literal_code_value[node]=code;
          e_literal_code_bits[node]=len;
        }
      else
        {
          int n=node-E_LITERAL_NUM_CODES;
          node_stack[sp]=e_literal_low_tree[n];
          code_stack[sp]=code<<1;
          len_stack[sp]=len+1;
          sp++;
          node_stack[sp]=e_literal_high_tree[n];
          code_stack[sp]=(code<<1)|1;
          len_stack[sp]=len+1;
          sp++;
        }
    }
}

void e_offset_prepare_codes()
{
  int node_stack[HUFF_HEAP_MAX];
  unsigned long code_stack[HUFF_HEAP_MAX];
  int len_stack[HUFF_HEAP_MAX];
  int sp=0;

  node_stack[sp]=(E_OFFSET_NUM_CODES*2)-2;
  code_stack[sp]=0;
  len_stack[sp]=0;
  sp++;
  while (sp>0)
    {
      int node;
      unsigned long code;
      int len;
      sp--;
      node=node_stack[sp];
      code=code_stack[sp];
      len=len_stack[sp];
      if (node<E_OFFSET_NUM_CODES)
        {
          e_offset_code_value[node]=code;
          e_offset_code_bits[node]=len;
        }
      else
        {
          int n=node-E_OFFSET_NUM_CODES;
          node_stack[sp]=e_offset_low_tree[n];
          code_stack[sp]=code<<1;
          len_stack[sp]=len+1;
          sp++;
          node_stack[sp]=e_offset_high_tree[n];
          code_stack[sp]=(code<<1)|1;
          len_stack[sp]=len+1;
          sp++;
        }
    }
}

int e_literal_huff_code(BITFILE *outfile,int val)
{
  asd_put_bits(outfile,e_literal_code_value[val],e_literal_code_bits[val]);
  return((int)e_literal_code_value[val]);
}

int e_offset_huff_code(BITFILE *outfile,int val)
{
  asd_put_bits(outfile,e_offset_code_value[val],e_offset_code_bits[val]);
  return((int)e_offset_code_value[val]);
}




void calc_win(unsigned long offset)
{
  unsigned long cw_i,cw_j;

  if (offset<8)
    {
      cw_bits=0;
      cw_value=offset;
      cw_code=offset+256;
    }
  else
    {
      cw_i=offset;
      cw_j=-2;
      while (cw_i>1)
	{
	  cw_i=cw_i >> 1;
	  cw_j++;
	}
     cw_bits=cw_j;
     cw_value=offset & ((1<<cw_j)-1);
     cw_code=(cw_j*4)+((offset>>cw_j)&3)+4+256;
    }

}


void calc_pos(unsigned long offset)
{
  unsigned long orig_offset=offset;
  
  if ((offset>=0) && (offset<=3))
    {
      cp_bits=2;
      cp_value=offset;
      cp_code=offset;
    }
  else if ((offset>=4) && (offset<=e_buffer_size))
    {
      cp_bits=1;
      while (offset>1)
	{
	  cp_code=offset;
	  offset=offset >> 1;
	  cp_bits++;
	}
      cp_bits-=2;
      cp_code-=2;
      cp_code=(cp_bits*2)+2+cp_code;

      cp_value=((1<<(cp_code/2)) + ((cp_code%2)*(1<<((cp_code-2)/2))));
      cp_value=orig_offset-cp_value;
    }
}


void hashinit(void)
{
  for (i=0; i<e_buffer_size; i++)
    {
      e_buffer[i]='0';
      hash_item[i].next=EMPTY;
      hash_item[i].prev=EMPTY;
    }
  for (i=0; i<hash_size; i++)
    hash_table[i]=EMPTY;
}



void findmatch_hash(int extra)
{
  unsigned long n_hash,h_deep_count;
  unsigned long temp_i;
  unsigned long trew;
  unsigned long zpos;
  unsigned long mp;
  unsigned long limit;
  unsigned long a,b,chunk,avail1,avail2,k,w1,w2;
  unsigned long p1base,filter_p1;

  zpos=(e_bpos+extra) & bmask;

  h_deep_count=0;
  p1base=(zpos+1) & bmask;
  trew=((e_buffer[p1base] ^
         (e_buffer[(zpos+2) & bmask] << mask1)) ^
        (e_buffer[(zpos+3) & bmask] << mask2)) & bmask;

  n_hash=hash_table[trew];
  
  if (n_hash==EMPTY)  return;

  limit=e_buffer_size-left_in_window;
  filter_p1=(p1base+match_length) & bmask;

  while (n_hash!=EMPTY)
    {
      unsigned long maxlen;
      unsigned long p1;
      unsigned long p2;

      h_deep_count++;
      temp_i=0;

      /* Equivalent to (e_buffer_size+zpos-n_hash) % e_buffer_size,
       * but e_buffer_size is a power of two. */
      mp=(zpos-n_hash) & bmask;

      if (mp >= limit)
        maxlen=0;
      else
        {
          maxlen=limit-mp;
          if (maxlen>w_total) maxlen=w_total;
        }

      /* If the candidate cannot beat the current best length there is no
       * need to compare it at all.  Checking the byte just past the current
       * best is a cheap and exact filter. */
      if ((match_length < maxlen) &&
          (e_buffer[filter_p1] ==
           e_buffer[(n_hash+match_length-2) & bmask]))
        {
          p1=p1base;
          p2=(n_hash-2) & bmask;
          a=p1;
          b=p2;
          while (temp_i < maxlen)
            {
              chunk=maxlen-temp_i;
              avail1=e_buffer_size-a;
              avail2=e_buffer_size-b;
              if (chunk>avail1) chunk=avail1;
              if (chunk>avail2) chunk=avail2;
              k=0;
              while (k+4 <= chunk)
                {
                  memcpy(&w1,e_buffer+a+k,4);
                  memcpy(&w2,e_buffer+b+k,4);
                  if (w1!=w2) break;
                  k+=4;
                }
              while ((k<chunk) && (e_buffer[a+k]==e_buffer[b+k]))
                k++;
              temp_i+=k;
              if (k<chunk) break;
              a+=chunk;
              b+=chunk;
              if (a>=e_buffer_size) a-=e_buffer_size;
              if (b>=e_buffer_size) b-=e_buffer_size;
            }

          if (temp_i>match_length)
            {
              match_length=temp_i;
              match_position=mp;
              if (match_length>=w_total) return;
              filter_p1=(p1base+match_length) & bmask;
            }
        }
      n_hash=hash_item[n_hash].next;
      if (h_deep_count==HASH_DEEP) break;
    }
}


void add_to_buffer(void)
{
  unsigned long hash_value;
  unsigned long prev;

  e_bpos=(e_bpos+1) & bmask;
  
  hash_value=(e_buffer[(e_bpos-2) & bmask] ^
              (e_buffer[(e_bpos-1) & bmask] << mask1) ^
              (e_buffer[e_bpos] << mask2)) & bmask;

  prev=hash_item[e_bpos].prev;
  /* first remove old hash_item[e_bpos] */
  if ((prev>=HASH_PREV_OFFSET) && (prev!=EMPTY))
    {
      hash_table[prev-HASH_PREV_OFFSET]=EMPTY;
    }
  else
    {
      if (prev!=EMPTY)
	hash_item[prev].next=EMPTY;
    }
  /* now insert hash in table */
  if (hash_table[hash_value]!=EMPTY)
    {
      hash_item[hash_table[hash_value]].prev=e_bpos;
      hash_item[e_bpos].next=hash_table[hash_value];
    }
  else
    {  
      hash_item[e_bpos].next=EMPTY;
    }
  
  hash_table[hash_value]=e_bpos;
  hash_item[e_bpos].prev=HASH_PREV_OFFSET+hash_value;
}














void encode(unsigned long hash_level_deep,
	    unsigned int e_window_bits,
	    unsigned int e_buffer_bits,
	    unsigned int e_offset_huff_rescale_factor,
	    unsigned int e_offset_huff_rehuff_factor,
	    unsigned int e_literal_huff_rescale_factor,
	    unsigned int e_literal_huff_rehuff_factor,
	    FILE *infile, 
	    BITFILE *outfile)
{
  long l1,l2;
  double d1,d2,d3;
  unsigned int extra;
  int cc;
  unsigned long t_len;
  unsigned long e_fstatus=0;
  unsigned long e_count=0;
  unsigned long e_fsize;
 
  if (hash_level_deep<1) hash_level_deep=1;

  mask1=(e_buffer_bits/2)-4;
  mask2=(e_buffer_bits-8);

  e_minhit = 2;

  e_literal_huff_counter=0;
  e_literal_scale_counter=0;
  e_offset_huff_counter=0;
  e_offset_scale_counter=0;

  window_size =(1 << e_window_bits);
  e_buffer_size = (1 << e_buffer_bits);

  E_LITERAL_NUM_CODES = (256+((e_window_bits-1)*4));
  E_OFFSET_NUM_CODES = ((e_buffer_bits*2));
  hash_size = e_buffer_size;
  bmask = e_buffer_size-1;
  w_total = window_size+e_minhit;
  EMPTY = e_buffer_size+1;
  HASH_PREV_OFFSET = hash_size;

  e_literal_rehuff =(E_LITERAL_NUM_CODES * e_literal_huff_rehuff_factor);
  e_literal_rescale= (E_LITERAL_NUM_CODES * e_literal_huff_rescale_factor);
  e_offset_rehuff= (E_OFFSET_NUM_CODES * e_offset_huff_rehuff_factor);
  e_offset_rescale= (E_OFFSET_NUM_CODES * e_offset_huff_rescale_factor);

  e_buffer = (unsigned char*) malloc (sizeof(unsigned char)*(e_buffer_size+256+window_size));
  hash_table = (unsigned long*) malloc (sizeof(unsigned long)*(e_buffer_size+1));
  hash_item = (struct my_hash_item*) malloc (sizeof(struct my_hash_item)*(e_buffer_size+1));
  e_literal_count = (unsigned long*) malloc (sizeof(unsigned long)*E_LITERAL_NUM_CODES*2);
  e_offset_count = (unsigned long*) malloc (sizeof(unsigned long)*E_OFFSET_NUM_CODES*2);
  e_literal_high_tree = (int*) malloc (sizeof(int)*E_LITERAL_NUM_CODES);
  e_literal_low_tree = (int*) malloc (sizeof(int)*E_LITERAL_NUM_CODES);
  e_offset_high_tree = (int*) malloc (sizeof(int)*E_OFFSET_NUM_CODES);
  e_offset_low_tree = (int*) malloc (sizeof(int)*E_OFFSET_NUM_CODES);
  e_offset_counted_tree = (short*) malloc (sizeof(short)*E_OFFSET_NUM_CODES*2);
  e_offset_from_tree = (int*) malloc (sizeof(int)*E_OFFSET_NUM_CODES*2);
  e_literal_counted_tree = (short*) malloc (sizeof(short)*E_LITERAL_NUM_CODES*2);
  e_literal_from_tree = (int*) malloc (sizeof(int)*E_LITERAL_NUM_CODES*2);
  e_literal_code_value = (unsigned long*) malloc (sizeof(unsigned long)*E_LITERAL_NUM_CODES);
  e_literal_code_bits = (int*) malloc (sizeof(int)*E_LITERAL_NUM_CODES);
  e_offset_code_value = (unsigned long*) malloc (sizeof(unsigned long)*E_OFFSET_NUM_CODES);
  e_offset_code_bits = (int*) malloc (sizeof(int)*E_OFFSET_NUM_CODES);
  
  e_fsize = e_fsize=filelength(fileno(infile));


  /* init ahuff */
  for (l1=0; l1<E_LITERAL_NUM_CODES; l1++)
    {
      e_literal_count[l1]=1;
      e_literal_high_tree[l1]=0;
      e_literal_low_tree[l1]=0;
    }
  for (l1=0; l1<E_OFFSET_NUM_CODES; l1++)
    {
      e_offset_count[l1]=1;
      e_offset_high_tree[l1]=0;
      e_offset_low_tree[l1]=0;
    }
  for (l1 = 0; l1 < (E_OFFSET_NUM_CODES*2); l1++)
    {
      e_offset_from_tree[l1] = 0;
    }
  for (l1 = 0; l1<(E_LITERAL_NUM_CODES*2); l1++)
    {
      e_literal_from_tree[l1]=0;
    }

  printf("\n100%% left to compress. ");


  /* write header.. */
  asd_put_bits(outfile,e_window_bits,4);
  asd_put_bits(outfile,e_buffer_bits,5);
  asd_put_bits(outfile,e_offset_huff_rescale_factor,7);
  asd_put_bits(outfile,e_offset_huff_rehuff_factor,7);
  asd_put_bits(outfile,e_literal_huff_rescale_factor,7);
  asd_put_bits(outfile,e_literal_huff_rehuff_factor,7);

  
  /*   root_node=NUM_CODES;   */

   e_literal_build_tree();
   e_offset_build_tree();


  HASH_DEEP=hash_level_deep;

  hashinit();

  e_bpos=0;
  left_in_window=0;

  enc_ipos=0;
  enc_ilen=0;
  enc_ifile=infile;
  enc_ieof=0;

  /* read chars to window */
  for (i=0; ((i<(w_total)) && ((cc=enc_getc())!=EOF));i++)
    {
      e_buffer[(++left_in_window) % (e_buffer_size)]=cc;
    }

  while (1)
    {
      match_length=0;
      match_position=0;
      
      findmatch_hash(1);
      t_len=match_length;
      
      match_length=0;
      match_position=0;
      findmatch_hash(0);
      if (t_len>match_length)
	{
	  match_length=0;
	  match_position=0;
	}



      /* we can only handle up to minhit+window_size */
      if (match_length>(e_minhit+window_size)) 
	match_length=e_minhit+window_size;

      /* l is now used when writing the code */
      l=match_length;
      if (l==w_total)   l=window_size+e_minhit;

      calc_pos(match_position);

      extra=0;

      if (cp_bits>6)
	{
	  extra++;
	}
      if (cp_bits>(6+8))
	{
	  extra++;
	}
      if (cp_bits>(6+16))
	{
	  extra++;
	}
      if (cp_bits>(6+24))
	{
	  extra++;
	}
      if (cp_bits>(6+32))
	{
	  extra++;
	}


      if (match_length>(e_minhit+extra))
	{
	  e_count=e_count+match_length;
	  calc_win(l-e_minhit-1);
	  asd_put_bits(outfile,e_literal_code_value[cw_code],e_literal_code_bits[cw_code]);
	  e_literal_count[cw_code]++;

	  e_literal_scale_counter++;
	  e_literal_huff_counter++;
	  if (e_literal_huff_counter>e_literal_rehuff)
	    {
	      e_literal_huff_counter=0;
	      e_literal_build_tree();
	    }
	  if (e_literal_scale_counter>e_literal_rescale)
	    {
	      e_literal_scale_counter=0;
	      e_literal_rescale_counts();
	    }

	  if (cw_bits>0)
	    {
	      asd_put_bits(outfile,cw_value,cw_bits); 
	    }

	  asd_put_bits(outfile,e_offset_code_value[cp_code],e_offset_code_bits[cp_code]);
	  e_offset_count[cp_code]++;

	  e_offset_scale_counter++;
	  e_offset_huff_counter++;
	  if (e_offset_huff_counter>e_offset_rehuff)
	    {
	      e_offset_huff_counter=0;
	      e_offset_build_tree();
	    }
	  if (e_offset_scale_counter>e_offset_rescale)
	    {
	      e_offset_scale_counter=0;
	      e_offset_rescale_counts();
	    }
	  asd_put_bits(outfile, cp_value, cp_bits);
	  for (i=0;i<match_length;i++)
	    {
	      add_to_buffer();
	      if ((cc=enc_getc())!=EOF)
		{
		  e_buffer[ (e_bpos+left_in_window) & (bmask)  ]=cc;
		}
	      else
		{
		  left_in_window--;
		}
	      
	      e_fstatus++;
	      if (e_fstatus>(20020))
		{
		  e_fstatus=0;
		  _gotoxy(0,_wherey());
		  if (e_fsize>100)
		    printf("%ld %% left to compress.                      ",(100-(e_count/(e_fsize/100))) );
		  else
		    printf("100 %% left to compress.                      ");
		}
	      if (left_in_window<1) break;
	    }
	}

      else
	{  
	  e_count++;
	  asd_put_bits(outfile,
	               e_literal_code_value[e_buffer[(e_bpos+1) & bmask]],
	               e_literal_code_bits[e_buffer[(e_bpos+1) & bmask]]);
	  e_literal_count[e_buffer[(e_bpos+1) & bmask]]++;
	  e_literal_huff_counter++;
	  e_literal_scale_counter++;
	  if (e_literal_huff_counter>e_literal_rehuff)
	    {
	      e_literal_huff_counter=0;
	      e_literal_build_tree();
	    }
	  if (e_literal_scale_counter>e_literal_rescale)
	    {
	      e_literal_scale_counter=0;
	      e_literal_rescale_counts();
	    }
	  add_to_buffer();
	  if ((cc=enc_getc())!=EOF)
	    { 
	      e_buffer[(e_bpos+left_in_window) & (bmask)]=cc;
	    }
	  else
	    {
	      left_in_window--;
	    }
	}
       if (left_in_window<1) break;
  }

  free_mem(e_buffer);
  free_mem(hash_table);
  free_mem(hash_item);
  free_mem(e_literal_count);
  free_mem(e_offset_count);
  free_mem(e_literal_low_tree);
  free_mem(e_literal_high_tree);
  free_mem(e_offset_low_tree);
  free_mem(e_offset_high_tree);
  free_mem(e_offset_from_tree);
  free_mem(e_literal_from_tree);
  free_mem(e_literal_counted_tree);
  free_mem(e_offset_counted_tree);
  free_mem(e_literal_code_value);
  free_mem(e_literal_code_bits);
  free_mem(e_offset_code_value);
  free_mem(e_offset_code_bits);
      
  _gotoxy(0,_wherey());
  fflush(infile);
  //fflush((FILE*)outfile);

  tc(YELLOW);printf("- ");tc(NORMAL);
  printf("infile:%ld     outfile:%ld    ",filelength(fileno(infile)),GetOutputBitFilePos(outfile)+1);

  d1=(filelength(fileno(infile)));

  /* if zero we just add 1 to solve null pointer later.. */
  if (d1<1) 
    {
      d1++;
    }
  d2=GetOutputBitFilePos(outfile)+1;
  d3=((d1-d2)/d1)*100;

  printf(" => Saved %.2f%%      ",d3);
  printf("\r\n");
}




#ifdef __MAIN__
int main(int argc, char* argv[])
{  
  FILE *infile;
  BITFILE *outfile;
  clock_t cstart, cfinish;
  double  duration;

  
  if (argc==3)
    {
      infile=fopen(argv[1],"rb");
      outfile=OpenOutputBitFile(argv[2]);
      cstart = clock();
      encode(4096,9,22,12,12,12,12,infile, outfile);
      CloseOutputBitFile(outfile);
      fclose(infile);
      cfinish = clock();
      duration = (double)(cfinish - cstart) / CLOCKS_PER_SEC;
      printf("Encode time: %2.2f seconds\n", duration );
    }
  else
    printf("encode util encode <infile> <outfile>\n");

  return(0);
}
#endif
