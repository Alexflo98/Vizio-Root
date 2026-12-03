#include "aproc_io_linux.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define SHARED (OWNER_APROC_WORK_OFFSET + OWNER_APROC_REGMAP_OFFSET)
enum phase { IDLE, WRITE, READ, READ_DONE };
static struct device device = { 1 };
static int identity, interrupt_flag, irq_off, locked, fail_alloc, access_error;
static unsigned int guards, fail_guard, writes, reads, barriers, yields, cancel_yield, corrupt_chunk, corrupt_word;
static unsigned int chunk_base, chunk_words, chunk_reads, last_write, allocs, frees, cases;
static size_t allocated_bytes;
static enum phase phase;
static unsigned char *storage, *arena, *scratch;
static unsigned char archive[144];
static struct owner_aproc_ram_view live = { (void *)0xd8000000u, 0x6e000000u, OWNER_APROC_RAM_BYTES, 1 };
static struct owner_aproc_prepared result, before;
static struct { unsigned int offset, bytes; } chunks[600];
static unsigned int nchunks;

int in_interrupt(void) { return interrupt_flag; }
int irqs_disabled(void) { return irq_off; }
/* Stock-container preparation must never enter the terminal identity path. */
int owner_test_io_sha256(const void *data,size_t bytes,unsigned char digest[32])
{ (void)data;(void)bytes;(void)digest;assert(0);return -EIO; }
void *vmalloc(size_t bytes)
{
	assert(!locked && !scratch && !irq_off && !interrupt_flag);++allocs;allocated_bytes=bytes;
	if(fail_alloc) return NULL;
	scratch=malloc(bytes);assert(scratch);memset(scratch,0xa5,bytes);return scratch;
}
void vfree(void *pointer)
{ assert(!locked && pointer==scratch && scratch);free(scratch);scratch=NULL;++frees; }
int owner_aproc_ram_access(struct device *dev,const void *owner,const struct owner_aproc_ram_view *view,
	int (*access)(const struct owner_aproc_ram_view *,void *),void *context)
{
	int rc;
	assert(dev==&device && owner==&identity && !locked && scratch);
	if(access_error) return access_error;
	if(view->cpu!=live.cpu || view->physical!=live.physical || view->bytes!=live.bytes || view->generation!=live.generation)
		return -ESTALE;
	locked=1;rc=access(&live,context);locked=0;return rc;
}
static unsigned int offset(const void *p)
{
	unsigned long a=(unsigned long)p,b=(unsigned long)live.cpu;
	assert(locked && a>=b && a-b<=live.bytes-4 && !(a&3));return (unsigned int)(a-b);
}
static unsigned int word(const unsigned char *p)
{ return (unsigned int)p[0] | (unsigned int)p[1]<<8 | (unsigned int)p[2]<<16 | (unsigned int)p[3]<<24; }
static void put(unsigned char *p,unsigned int v)
{ unsigned int j;for(j=0;j<4;++j)p[j]=(unsigned char)(v>>(8*j)); }
void owner_test_io_write(unsigned int v,void *p)
{
	unsigned int a=offset(p);assert(phase==WRITE && chunk_words<OWNER_APROC_IO_CHUNK_BYTES/4);
	if(!chunk_words)chunk_base=a;else assert(a==last_write+4);
	last_write=a;put(arena+a,v);++writes;++chunk_words;
}
void owner_test_io_wmb(void)
{
	assert(locked && phase==WRITE && chunk_words && nchunks<600);
	chunks[nchunks].offset=chunk_base;chunks[nchunks].bytes=chunk_words*4;++nchunks;
	phase=READ;chunk_reads=0;++barriers;
}
unsigned int owner_test_io_read(const void *p)
{
	unsigned int a=offset(p),v=word(arena+a);
	assert(phase==READ && chunk_reads<chunk_words && a==chunk_base+chunk_reads*4);
	if(nchunks==corrupt_chunk && chunk_reads==corrupt_word)v^=1;
	++chunk_reads;++reads;return v;
}
void owner_test_io_rmb(void)
{ assert(locked && phase==READ && chunk_reads);phase=READ_DONE;++barriers; }
int owner_test_io_resched(void)
{ assert(locked && !irq_off && phase==READ_DONE && chunk_reads==chunk_words);phase=IDLE;++yields;return 1; }
static int held(void *context)
{
	assert(context==&identity && locked && phase==IDLE);
	++guards;
	if(guards==fail_guard || (cancel_yield && yields>=cancel_yield))return -ECANCELED;
	phase=WRITE;chunk_words=0;return 0;
}
static struct owner_aproc_io_guard guard={&identity,held};
static void reset(void)
{
	assert(!scratch && !locked);
	interrupt_flag=irq_off=fail_alloc=access_error=0;
	guards=fail_guard=writes=reads=barriers=yields=cancel_yield=corrupt_chunk=corrupt_word=0;
	chunk_base=chunk_words=chunk_reads=last_write=allocs=frees=nchunks=0;phase=IDLE;
	memset(storage,0xa5,OWNER_APROC_RAM_BYTES+128);memset(&result,0x5a,sizeof(result));before=result;
}
static int prepare(const struct owner_aproc_ram_view *v,const void *blob,size_t bytes,unsigned int chip)
{ return owner_aproc_prepare_io_linux(&device,&identity,v,blob,bytes,chip,&guard,&result); }
static void unchanged(void)
{
	assert(!memcmp(&result,&before,sizeof(result)) && !scratch && !locked);
	assert(!memcmp(storage,storage+OWNER_APROC_RAM_BYTES+64,64));++cases;
}
static void contents(const unsigned char *image,unsigned int bytes,unsigned int chip)
{
	static const unsigned int ids[8]={1,0x113,0x114,0x115,0x116,0x117,0x11e,0x8c};
	unsigned int values[8]={0x6e041000,0xaf4ea0,0xc43fc0,0x10000,0xe6dc00,0xefdc00,0xf45c00,0};
	unsigned char *expected=calloc(1,OWNER_APROC_RAM_BYTES);
	unsigned int i;
	assert(expected);values[7]=chip==0x58900001u?0:1;
	memcpy(expected+OWNER_APROC_WORK_OFFSET,image,bytes);
	for(i=0;i<8;++i)put(expected+SHARED+ids[i]*4,values[i]);
	assert(!memcmp(arena,expected,OWNER_APROC_RAM_BYTES));free(expected);
	for(i=0;i<64;++i)assert(storage[i]==0xa5 && arena[OWNER_APROC_RAM_BYTES+i]==0xa5);
	assert(writes==reads && writes*4==OWNER_APROC_RAM_BYTES+bytes+OWNER_APROC_SHARED_WORDS*4);
	assert(guards==nchunks+1 && yields==nchunks && barriers==nchunks*2 && frees==1 && !scratch);
	for(i=0;i<OWNER_APROC_RAM_BYTES/OWNER_APROC_IO_CHUNK_BYTES;++i)
		assert(chunks[i].offset==i*OWNER_APROC_IO_CHUNK_BYTES && chunks[i].bytes==OWNER_APROC_IO_CHUNK_BYTES);
	assert(chunks[i].offset==OWNER_APROC_WORK_OFFSET);
	assert(chunks[nchunks-1].offset==SHARED && chunks[nchunks-1].bytes==OWNER_APROC_SHARED_WORDS*4);
	assert(result.boot.memory.map[1]==0x6e041000 && result.payload.bytes==bytes);
	++cases;
}
static unsigned char *load(const char *path,size_t *bytes)
{
	FILE *f=fopen(path,"rb");long n;unsigned char *p;
	assert(f && !fseek(f,0,SEEK_END));n=ftell(f);assert(n>0 && n<16*1024*1024 && !fseek(f,0,SEEK_SET));
	p=malloc(n);assert(p && fread(p,1,n,f)==(size_t)n && !fclose(f));*bytes=n;return p;
}
int main(int argc,char **argv)
{
	struct owner_aproc_ram_view v;unsigned int i;
	const unsigned int guard_failures[]={1,2,256,512,513,514,515};
	const unsigned int bad_chunks[]={1,256,512,513,514};
	storage=malloc(OWNER_APROC_RAM_BYTES+128);assert(storage);arena=storage+64;
	memcpy(archive,"adspbin",7);put(archive+32,1);put(archive+36,sizeof(archive));
	memcpy(archive+40,"mcd_ms12b_aarm_full.bin",sizeof("mcd_ms12b_aarm_full.bin"));put(archive+72,104);put(archive+76,64);
	for(i=80;i<144;++i)archive[i]=(unsigned char)(i%4+1);
	for(i=0;i<2;++i) {
		unsigned int chip=i?0x58900001:0;
		reset();assert(!prepare(&live,archive,sizeof(archive),chip));contents(archive+80,64,chip);
		assert(allocated_bytes==64+OWNER_APROC_SHARED_WORDS*4);
	}
	reset();assert(prepare(&live,archive,sizeof(archive)-1,0)==-EBADMSG);assert(!allocs && !writes);unchanged();
	for(i=0;i<7;++i) {
		reset();v=live;
		if(i==0)v.generation=0;
		if(i==1)v.bytes=OWNER_APROC_PRIMARY_RESERVATION_BYTES;
		if(i==2)v.cpu=(void *)0xff000000u;
		if(i==3)v.physical+=1;
		if(i==4)v.cpu=(void *)((unsigned long)v.cpu+1);
		if(i==5)v.generation++;
		if(i==6)v.physical=0x80000000;
		assert(prepare(&v,archive,sizeof(archive),0)==(i<3?-EINVAL:i==5?-ESTALE:-ERANGE));
		assert(!writes && !guards);unchanged();
	}
	reset();interrupt_flag=1;assert(prepare(&live,archive,sizeof(archive),0)==-EWOULDBLOCK);assert(!allocs);unchanged();
	reset();irq_off=1;assert(prepare(&live,archive,sizeof(archive),0)==-EWOULDBLOCK);assert(!allocs);unchanged();
	reset();fail_alloc=1;assert(prepare(&live,archive,sizeof(archive),0)==-ENOMEM);assert(allocs==1 && !frees && !writes);unchanged();
	reset();access_error=-ENOENT;assert(prepare(&live,archive,sizeof(archive),0)==-ENOENT);assert(frees==1 && !writes);unchanged();
	for(i=0;i<sizeof(guard_failures)/sizeof(guard_failures[0]);++i) {
		reset();fail_guard=guard_failures[i];assert(prepare(&live,archive,sizeof(archive),0)==-ECANCELED);
		assert(guards==fail_guard && yields==guards-1 && nchunks==yields && frees==1);unchanged();
	}
	for(i=0;i<sizeof(bad_chunks)/sizeof(bad_chunks[0]);++i) {
		reset();corrupt_chunk=bad_chunks[i];corrupt_word=i==4?OWNER_APROC_SHARED_WORDS-1:0;
		assert(prepare(&live,archive,sizeof(archive),0)==-EIO);
		assert(guards==corrupt_chunk && nchunks==corrupt_chunk && yields==corrupt_chunk-1 && frees==1);unchanged();
	}
	reset();cancel_yield=3;assert(prepare(&live,archive,sizeof(archive),0)==-ECANCELED);assert(guards==4 && nchunks==3);unchanged();
	printf("PASS: %u ordered IO preparation cases\n",cases);
	if(argc==3) {
		size_t bytes,expected_bytes;unsigned char *blob=load(argv[1],&bytes),*expected=load(argv[2],&expected_bytes);
		assert(expected_bytes==578048);reset();assert(!prepare(&live,blob,bytes,0));contents(expected,expected_bytes,0);
		assert(result.payload.offset==0x162eb4 && nchunks==522 && guards==523);
		puts("PASS: full archived image, all shared words and whole-arena initialization through ordered IO");free(blob);free(expected);
	}
	free(storage);return 0;
}
