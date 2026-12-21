#include "asd.h"

/* to be placed in main file */
//#define minhit      2

unsigned int buffer_bits,window_bits;
//unsigned long buffer_size;
int offset_huff_rescale_factor;
int offset_huff_rehuff_factor;
int literal_huff_rescale_factor;
int literal_huff_rehuff_factor;
unsigned long ct_code;
char *buffer;
unsigned int bpos;

int LITERAL_NUM_CODES;
unsigned long *literal_count;
int *literal_high_tree,*literal_low_tree;
int *literal_from_tree;
short *literal_counted_tree;
unsigned int literal_scale_counter=0;
unsigned int literal_huff_counter=0;
unsigned int literal_rehuff;
unsigned int literal_rescale;
int OFFSET_NUM_CODES;
unsigned long *offset_count;
int *offset_high_tree,*offset_low_tree;
int *offset_from_tree;
short *offset_counted_tree;
unsigned int offset_scale_counter=0;
unsigned int offset_huff_counter=0;
unsigned int offset_rehuff;
unsigned int offset_rescale;

/* Fast decoding lookup tables.  Each entry is (value << 8) | length.
 * length == 0 means value is an internal tree node reached after
 * LITERAL_LUT_BITS / OFFSET_LUT_BITS bits (a code longer than the table). */
#define LITERAL_LUT_BITS 11
#define OFFSET_LUT_BITS 8
#define LITERAL_LUT_SIZE (1 << LITERAL_LUT_BITS)
#define OFFSET_LUT_SIZE (1 << OFFSET_LUT_BITS)
static int literal_lut[LITERAL_LUT_SIZE];
static int offset_lut[OFFSET_LUT_SIZE];

/*          ...     */




int literal_get_lowerst(void);
void literal_build_tree(void);
void literal_rescale_counts(void);
int literal_get_literal(BITFILE *);
int offset_get_lowerst(void);
void offset_build_tree(void);
void offset_rescale_counts(void);
int offset_get_offset(BITFILE*);
int literal_get_literal(BITFILE *);
int offset_get_offset(BITFILE *);


/* Huffman tree builder using a sorted leaf queue and the implicitly sorted
 * parent node queue.  Produces the exact same tree as the original scan,
 * including its lowest-index tie breaking, in O(N log N). */
#define DECODE_HUFF_HEAP_MAX 1024

static void d_build_tree_generic(int n, unsigned long *count,
                                 short *counted, int *low, int *high,
                                 int *from)
{
  int order[DECODE_HUFF_HEAP_MAX];
  int tmpbuf[DECODE_HUFF_HEAP_MAX];
  int bin[256];
  int *src,*dst;
  int i,pass,passes,shift,sum,b,idx,nbins;
  int li,pi,root_node;
  int leaf_idx;
  unsigned long leaf_cnt;
  unsigned long k;
  unsigned long pc;
  unsigned long maxc,m;

  (void)counted;

  maxc=0;
  for (i=0; i<n; i++)
    {
      order[i]=i;
      if (count[i]>maxc) maxc=count[i];
    }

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


void literal_rescale_counts()
{
  int i;
  for (i=0; i<LITERAL_NUM_CODES; i++)
    {
      literal_count[i]=literal_count[i]/2;
      if (literal_count[i]==0)
	{
	  literal_count[i]=1;
	}
    }
}

void offset_rescale_counts()
{
  int i;
  for (i=0; i<OFFSET_NUM_CODES; i++)
    {
      offset_count[i]=offset_count[i]/2;
      if (offset_count[i]==0)
	{
	  offset_count[i]=1;
	}
    }
}

int literal_get_lowerst()
{
  int i,lowerst;
  unsigned long lowerst_val=0xFFFFFFFF;
  for (i=0; i<(LITERAL_NUM_CODES*2); i++)
    {
      if (literal_counted_tree[i]==0)
	if ((literal_count[i]!=0) && (literal_count[i]<lowerst_val))
	  {
	    lowerst_val=literal_count[i];
	    lowerst=i;
	  }
    }
  return(lowerst);
}

int offset_get_lowerst()
{
  int i,lowerst;
  unsigned long lowerst_val=0xFFFFFFFF;
  for (i=0; i<(OFFSET_NUM_CODES*2); i++)
    {
      if (offset_counted_tree[i]==0)
	if ((offset_count[i]!=0) && (offset_count[i]<lowerst_val))
	  {
	    lowerst_val=offset_count[i];
	    lowerst=i;
	  }
    }
  return(lowerst);
}

static void d_build_lut_generic(int n, int *low, int *high, int *lut,
                                int lut_bits)
{
  int node_stack[64];
  int depth_stack[64];
  int prefix_stack[64];
  int sp=0;

  node_stack[sp]=(n*2)-2;
  depth_stack[sp]=0;
  prefix_stack[sp]=0;
  sp++;
  while (sp>0)
    {
      int node,depth,prefix;
      sp--;
      node=node_stack[sp];
      depth=depth_stack[sp];
      prefix=prefix_stack[sp];
      if (node<n)
        {
          int entry=(node<<8)|depth;
          int bits=lut_bits-depth;
          int base=prefix<<bits;
          int count=1<<bits;
          int i;
          for (i=0; i<count; i++)
            lut[base+i]=entry;
        }
      else if (depth==lut_bits)
        {
          lut[prefix]=node<<8;
        }
      else
        {
          int m=node-n;
          node_stack[sp]=low[m];
          depth_stack[sp]=depth+1;
          prefix_stack[sp]=prefix<<1;
          sp++;
          node_stack[sp]=high[m];
          depth_stack[sp]=depth+1;
          prefix_stack[sp]=(prefix<<1)|1;
          sp++;
        }
    }
}

void literal_build_tree()
{
  d_build_tree_generic(LITERAL_NUM_CODES,literal_count,
                       literal_counted_tree,literal_low_tree,
                       literal_high_tree,literal_from_tree);
  d_build_lut_generic(LITERAL_NUM_CODES,literal_low_tree,literal_high_tree,
                      literal_lut,LITERAL_LUT_BITS);
}

void offset_build_tree()
{
  d_build_tree_generic(OFFSET_NUM_CODES,offset_count,
                       offset_counted_tree,offset_low_tree,
                       offset_high_tree,offset_from_tree);
  d_build_lut_generic(OFFSET_NUM_CODES,offset_low_tree,offset_high_tree,
                      offset_lut,OFFSET_LUT_BITS);
}

int literal_get_literal(BITFILE *infile)
{
  int avail;
  unsigned long bits;
  int entry;
  int len;
  int current_node;

  bits = asd_peek_bits(infile,LITERAL_LUT_BITS,&avail);
  entry = literal_lut[(int)bits];
  len = entry & 0xFF;

  if (len != 0)
    {
      if (len > avail)
        {
          return(B_EOF);
        }
      asd_consume_bits(infile,len);
      current_node = entry >> 8;
      literal_count[current_node]++;
      literal_huff_counter++;
      literal_scale_counter++;
      if (literal_huff_counter>literal_rehuff)
	{
	  literal_build_tree();
	  literal_huff_counter=0;
	}
      if (literal_scale_counter>literal_rescale)
	{
	  literal_scale_counter=0;
	  literal_rescale_counts();
	}
      return(current_node);
    }

  current_node = entry >> 8;
  if (avail < LITERAL_LUT_BITS)
    {
      return(B_EOF);
    }
  asd_consume_bits(infile,LITERAL_LUT_BITS);

  do
    {
      int c=InputBit(infile);
      if (c < 0)
	{
	  return(B_EOF);
	}
      if (c==1) 
	{
	  current_node=literal_high_tree[current_node-LITERAL_NUM_CODES];
	}
      else
	{
	  current_node=literal_low_tree[current_node-LITERAL_NUM_CODES];
	}
      if (current_node<LITERAL_NUM_CODES)
	{
	  literal_count[current_node]++;
	  literal_huff_counter++;
	  literal_scale_counter++;
	  if (literal_huff_counter>literal_rehuff)
	    {
	      literal_build_tree();
	      literal_huff_counter=0;
	    }
	  if (literal_scale_counter>literal_rescale)
	    {
	      literal_scale_counter=0;
	      literal_rescale_counts();
	    }
	  return(current_node);
	}
    }
  while (1);
}

int offset_get_offset(BITFILE *infile)
{
  int avail;
  unsigned long bits;
  int entry;
  int len;
  int current_node;

  bits = asd_peek_bits(infile,OFFSET_LUT_BITS,&avail);
  entry = offset_lut[(int)bits];
  len = entry & 0xFF;

  if (len != 0)
    {
      if (len > avail)
        {
          return(B_EOF);
        }
      asd_consume_bits(infile,len);
      current_node = entry >> 8;
      offset_count[current_node]++;
      offset_huff_counter++;
      offset_scale_counter++;
      if (offset_huff_counter>offset_rehuff)
	{
	  offset_build_tree();
	  offset_huff_counter=0;
	}
      if (offset_scale_counter>offset_rescale)
	{
	  offset_scale_counter=0;
	  offset_rescale_counts();
	}
      return(current_node);
    }

  current_node = entry >> 8;
  if (avail < OFFSET_LUT_BITS)
    {
      return(B_EOF);
    }
  asd_consume_bits(infile,OFFSET_LUT_BITS);

  do
    {
      int c=InputBit(infile);
      if (c < 0)
	{
	  return(B_EOF);
	}
      if (c==1) 
	{
	  current_node=offset_high_tree[current_node-OFFSET_NUM_CODES];
	}
      else
	{
	  current_node=offset_low_tree[current_node-OFFSET_NUM_CODES];
	}
      if (current_node<OFFSET_NUM_CODES)
	{
	  offset_count[current_node]++;
	  offset_huff_counter++;
	  offset_scale_counter++;
	  if (offset_huff_counter>offset_rehuff)
	    {
	      offset_build_tree();
	      offset_huff_counter=0;
	    }
	  if (offset_scale_counter>offset_rescale)
	    {
	      offset_scale_counter=0;
	      offset_rescale_counts();
	    }
	  return(current_node);
	}
    }
  while (1);
}
