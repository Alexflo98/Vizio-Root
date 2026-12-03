/* SPDX-License-Identifier: MIT
 * Actual compound IO implementation with explicit host kernel-service models.
 * Synthetic success substitutes the trusted digests only after comparing every
 * copied byte with independent fixtures. Optional file mode uses real SHA256.
 * No TV, ARM execution, DMA/stop, cache-visibility or launch proof is claimed.
 */
#include "aproc_io_linux.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define BASE_BYTES 578048u
#define EXT_BYTES 131072u
#define EXT_OFFSET 0x1841000u
#define SHARED (OWNER_APROC_WORK_OFFSET + OWNER_APROC_REGMAP_OFFSET)
#define CHUNKS 524u

static const char base_pin[] = "d1e95ed00fef67a265a5ffda8b5b29b32695c5c369501dcd86d0adde6ecf69de";
static const char extension_pin[] = "7d6a730b0bb7af41255a51e1892dd89fcc9cf09b5b2d928b11a7b97031be5e9d";

/* Independent, test-local SHA256 implementation; not production hash code.
 * Both standard empty/abc vectors are checked before optional real-file use. */
static unsigned int rotate(unsigned int x, unsigned int n)
{ return (x >> n) | (x << (32u - n)); }
static void sha_block(unsigned int h[8], const unsigned char block[64])
{
	static const unsigned int k[64] = {
		0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
		0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
		0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
		0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
		0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
		0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
		0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
		0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
	unsigned int w[64], a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],v=h[7];
	unsigned int i,s0,s1,t1,t2;
	for(i=0;i<16;++i) w[i]=(unsigned int)block[4*i]<<24 | (unsigned int)block[4*i+1]<<16 |
		(unsigned int)block[4*i+2]<<8 | block[4*i+3];
	for(i=16;i<64;++i) {
		s0=rotate(w[i-15],7)^rotate(w[i-15],18)^(w[i-15]>>3);
		s1=rotate(w[i-2],17)^rotate(w[i-2],19)^(w[i-2]>>10);
		w[i]=w[i-16]+s0+w[i-7]+s1;
	}
	for(i=0;i<64;++i) {
		s1=rotate(e,6)^rotate(e,11)^rotate(e,25);
		t1=v+s1+((e&f)^(~e&g))+k[i]+w[i];
		s0=rotate(a,2)^rotate(a,13)^rotate(a,22);
		t2=s0+((a&b)^(a&c)^(b&c));
		v=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
	}
	h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=v;
}
static void real_sha256(const void *data,size_t bytes,unsigned char digest[32])
{
	unsigned int h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
		0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
	const unsigned char *p=data;
	unsigned char tail[128]={0};
	size_t offset=0,left,extent;
	uint64_t bits=(uint64_t)bytes*8;
	unsigned int i;
	while(bytes-offset>=64) {sha_block(h,p+offset);offset+=64;}
	left=bytes-offset;memcpy(tail,p+offset,left);tail[left]=0x80;
	extent=left<56?64:128;
	for(i=0;i<8;++i)tail[extent-1-i]=(unsigned char)(bits>>(8*i));
	sha_block(h,tail);if(extent==128)sha_block(h,tail+64);
	for(i=0;i<32;++i)digest[i]=(unsigned char)(h[i/4]>>(24-8*(i%4)));
}
static void unhex(const char *hex,unsigned char digest[32])
{
	unsigned int i,byte;
	for(i=0;i<32;++i) {assert(sscanf(hex+2*i,"%2x",&byte)==1);digest[i]=(unsigned char)byte;}
}
static void check_hash(const void *data,size_t bytes,const char *expected)
{
	unsigned char actual[32],wanted[32];real_sha256(data,bytes,actual);unhex(expected,wanted);
	assert(!memcmp(actual,wanted,32));
}

enum phase { IDLE, WRITING, READING, READ_DONE };
struct allocation { void *pointer; size_t bytes; };
static struct allocation allocation[8];
static struct device device={1};
static int identity,irq_off,interrupt_flag,locked,claim_owned=1;
static unsigned int allocs,frees,fail_alloc,accesses,hashes,fail_hash,bad_hash;
static unsigned int guards,fail_guard,writes,reads,barriers,yields,cancel_yield;
static unsigned int corrupt_chunk,corrupt_word,nchunks,chunk_base,chunk_words,chunk_reads,last_write;
static unsigned int snapshot_fault,real_hash_mode,cases;
static int access_error;
static enum phase phase;
static unsigned char *storage,*arena,*base,*extension,*base_reference,*extension_reference;
static struct {unsigned int offset,bytes;} chunks[600];
static struct owner_aproc_ram_view live={(void *)0xd8000000u,0x6e000000u,OWNER_APROC_RAM_BYTES,1};
static struct owner_aproc_terminal_prepared result,before;

int in_interrupt(void) {return interrupt_flag;}
int irqs_disabled(void) {return irq_off;}
void *vmalloc(size_t bytes)
{
	void *p;
	assert(!locked && !irq_off && !interrupt_flag && allocs<8);
	++allocs;if(allocs==fail_alloc)return NULL;
	p=malloc(bytes);assert(p);memset(p,0xa5,bytes);
	allocation[allocs-1]=(struct allocation){p,bytes};return p;
}
void vfree(void *pointer)
{
	unsigned int i;
	assert(!locked);
	if(!pointer)return;
	for(i=0;i<allocs;++i)if(allocation[i].pointer==pointer) {
		free(pointer);allocation[i].pointer=NULL;++frees;return;
	}
	assert(0);
}
static int private_copy(const void *data,size_t bytes)
{
	unsigned int i;uintptr_t p=(uintptr_t)data;
	for(i=0;i<allocs;++i) {
		uintptr_t start=(uintptr_t)allocation[i].pointer;
		if(start && p>=start && p-start<=allocation[i].bytes &&
		   bytes<=allocation[i].bytes-(p-start))return 1;
	}
	return 0;
}
int owner_test_io_sha256(const void *data,size_t bytes,unsigned char digest[32])
{
	const unsigned char *reference;
	const char *pin;
	assert(!locked && !accesses && !writes && !irq_off && !interrupt_flag);
	assert(private_copy(data,bytes) && data!=base && data!=extension);
	++hashes;assert(hashes<=2);
	assert(bytes==(hashes==1?BASE_BYTES:EXT_BYTES));
	if(hashes==fail_hash)return -EIO;
	reference=hashes==1?base_reference:extension_reference;
	pin=hashes==1?base_pin:extension_pin;
	/* Explicit synthetic trust substitution. Unexpected bytes receive their
	 * actual digest and therefore cannot silently pass the fixed production pin. */
	if(!real_hash_mode && !memcmp(data,reference,bytes))unhex(pin,digest);
	else real_sha256(data,bytes,digest);
	if(hashes==bad_hash)digest[0]^=1;
	/* Outside the immutable-input contract: demonstrate that both originals
	 * are already detached snapshots, not that concurrent callers are allowed. */
	if(snapshot_fault && hashes==1) {base[0]^=0xff;extension[0]^=0xff;}
	return 0;
}
int owner_aproc_ram_access(struct device *dev,const void *owner,
	const struct owner_aproc_ram_view *view,
	int (*access)(const struct owner_aproc_ram_view *,void *),void *context)
{
	int rc;
	assert(dev==&device && owner==&identity && !locked && claim_owned);
	assert(hashes==2 && !writes);++accesses;
	if(access_error)return access_error;
	if(view->cpu!=live.cpu || view->physical!=live.physical || view->bytes!=live.bytes ||
	   view->generation!=live.generation)return -ESTALE;
	locked=1;rc=access(&live,context);
	/* Success must already be published while this modeled claim is locked. */
	if(!rc)assert(result.base.payload.bytes==BASE_BYTES && result.extension.bytes==EXT_BYTES);
	else assert(!memcmp(&result,&before,sizeof(result)));
	locked=0;return rc;
}
static unsigned int offset(const void *p)
{
	uintptr_t address=(uintptr_t)p,start=(uintptr_t)live.cpu;
	assert(locked && claim_owned && address>=start && address-start<=live.bytes-4 && !(address&3));
	return (unsigned int)(address-start);
}
static void put(unsigned char *p,unsigned int value)
{unsigned int i;for(i=0;i<4;++i)p[i]=(unsigned char)(value>>(8*i));}
static unsigned int word(const unsigned char *p)
{return (unsigned int)p[0]|(unsigned int)p[1]<<8|(unsigned int)p[2]<<16|(unsigned int)p[3]<<24;}
void owner_test_io_write(unsigned int value,void *address)
{
	unsigned int at=offset(address);
	assert(phase==WRITING && chunk_words<0x10000u/4);
	if(!chunk_words)chunk_base=at;else assert(at==last_write+4);
	last_write=at;put(arena+at,value);++writes;++chunk_words;
}
void owner_test_io_wmb(void)
{
	assert(locked && phase==WRITING && chunk_words && nchunks<600);
	chunks[nchunks].offset=chunk_base;chunks[nchunks].bytes=chunk_words*4;++nchunks;
	phase=READING;chunk_reads=0;++barriers;
}
unsigned int owner_test_io_read(const void *address)
{
	unsigned int at=offset(address),value=word(arena+at);
	assert(phase==READING && chunk_reads<chunk_words && at==chunk_base+chunk_reads*4);
	if(nchunks==corrupt_chunk && chunk_reads==corrupt_word)value^=1;
	++reads;++chunk_reads;return value;
}
void owner_test_io_rmb(void)
{assert(locked && phase==READING && chunk_reads);phase=READ_DONE;++barriers;}
int owner_test_io_resched(void)
{
	assert(locked && !irq_off && phase==READ_DONE && chunk_reads==chunk_words);
	phase=IDLE;++yields;return 1;
}
static int held(void *context)
{
	assert(context==&identity && locked && claim_owned && phase==IDLE);
	assert(!memcmp(&result,&before,sizeof(result)));
	++guards;
	if(guards==fail_guard || (cancel_yield && yields>=cancel_yield))return -ECANCELED;
	phase=WRITING;chunk_words=0;return 0;
}
static struct owner_aproc_io_guard guard={&identity,held};
static void reset(void)
{
	unsigned int i;
	assert(!locked && claim_owned);
	for(i=0;i<8;++i)assert(!allocation[i].pointer);
	irq_off=interrupt_flag=access_error=0;
	allocs=frees=fail_alloc=accesses=hashes=fail_hash=bad_hash=0;
	guards=fail_guard=writes=reads=barriers=yields=cancel_yield=0;
	corrupt_chunk=corrupt_word=nchunks=chunk_base=chunk_words=chunk_reads=last_write=0;
	snapshot_fault=0;phase=IDLE;
	memset(storage,0xa5,OWNER_APROC_RAM_BYTES+128);
	memcpy(base,base_reference,BASE_BYTES);memcpy(extension,extension_reference,EXT_BYTES);
	memset(&result,0x5a,sizeof(result));before=result;
}
static int prepare(const struct owner_aproc_ram_view *view,const void *b,size_t nb,
	const void *e,size_t ne,unsigned int chip,const struct owner_aproc_io_guard *g,
	struct owner_aproc_terminal_prepared *out)
{
	return owner_aproc_prepare_terminal_io_linux(&device,&identity,view,b,nb,e,ne,chip,g,out);
}
static int run(unsigned int chip)
{return prepare(&live,base,BASE_BYTES,extension,EXT_BYTES,chip,&guard,&result);}
static void retained(void)
{
	unsigned int i;
	assert(!locked && claim_owned);
	for(i=0;i<8;++i)assert(!allocation[i].pointer);
	for(i=0;i<64;++i)assert(storage[i]==0xa5 && arena[OWNER_APROC_RAM_BYTES+i]==0xa5);
}
static void failed(void)
{retained();assert(!memcmp(&result,&before,sizeof(result)));++cases;}
static void no_writes(void)
{
	unsigned int i;
	assert(!writes && !reads && !guards && !accesses);
	for(i=0;i<OWNER_APROC_RAM_BYTES;++i)assert(arena[i]==0xa5);
	failed();
}
static void contents(unsigned int chip)
{
	static const unsigned int ids[8]={1,0x113,0x114,0x115,0x116,0x117,0x11e,0x8c};
	unsigned int values[8]={0x6e041000,0xaf4ea0,0xc43fc0,0x10000,0xe6dc00,0xefdc00,0xf45c00,1};
	unsigned char *expected=calloc(1,OWNER_APROC_RAM_BYTES);
	unsigned int i,index=0,remaining;
	assert(expected);if(chip==0x58900001u)values[7]=0;
	memcpy(expected+0x41000,base_reference,BASE_BYTES);
	memcpy(expected+EXT_OFFSET,extension_reference,EXT_BYTES);
	for(i=0;i<8;++i)put(expected+SHARED+ids[i]*4,values[i]);
	assert(!memcmp(arena,expected,OWNER_APROC_RAM_BYTES));free(expected);
	assert(result.base.payload.offset==0 && result.base.payload.bytes==BASE_BYTES);
	assert(result.base.boot.memory.image.physical==0x6e041000 && result.base.boot.dram_bank==0x6e);
	assert(result.extension.physical==0x6f841000 && result.extension.virtual_base==0xd9841000);
	assert(result.extension.bytes==EXT_BYTES);
	assert(writes==reads && writes*4==OWNER_APROC_RAM_BYTES+BASE_BYTES+EXT_BYTES+OWNER_APROC_SHARED_WORDS*4);
	assert(nchunks==CHUNKS && guards==CHUNKS+1 && yields==CHUNKS && barriers==CHUNKS*2);
	for(i=0;i<512;++i,++index)assert(chunks[index].offset==i*65536 && chunks[index].bytes==65536);
	remaining=BASE_BYTES;
	for(i=0;remaining;i+=65536,++index) {
		unsigned int n=remaining>65536?65536:remaining;
		assert(chunks[index].offset==0x41000+i && chunks[index].bytes==n);remaining-=n;
	}
	for(i=0;i<2;++i,++index)assert(chunks[index].offset==EXT_OFFSET+i*65536 && chunks[index].bytes==65536);
	assert(index==CHUNKS-1 && chunks[index].offset==SHARED && chunks[index].bytes==OWNER_APROC_SHARED_WORDS*4);
	retained();++cases;
}
static void load_exact(const char *path,unsigned char *out,size_t bytes,const char *pin)
{
	FILE *stream=fopen(path,"rb");assert(stream);
	assert(fread(out,1,bytes,stream)==bytes && fgetc(stream)==EOF && !ferror(stream));
	assert(!fclose(stream));check_hash(out,bytes,pin);
}
int main(int argc,char **argv)
{
	unsigned int i,successful_allocs;
	struct owner_aproc_ram_view v;
	struct owner_aproc_io_guard bad_guard;
	static const unsigned int guard_faults[]={1,513,522,524,525};
	static const unsigned int read_faults[]={1,521,523,524};
	assert(argc==1 || argc==3);
	assert(sizeof(unsigned int)==4 && OWNER_APROC_TERMINAL_BASE_BYTES==BASE_BYTES &&
		OWNER_APROC_TERMINAL_EXTENSION_BYTES==EXT_BYTES && OWNER_APROC_TERMINAL_EXTENSION_OFFSET==EXT_OFFSET);
	check_hash("",0,"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	check_hash("abc",3,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	check_hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",56,
		"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
	storage=malloc(OWNER_APROC_RAM_BYTES+128);base=malloc(BASE_BYTES);extension=malloc(EXT_BYTES);
	base_reference=malloc(BASE_BYTES);extension_reference=calloc(1,EXT_BYTES);
	assert(storage && base && extension && base_reference && extension_reference);arena=storage+64;
	for(i=0;i<BASE_BYTES;++i)base_reference[i]=(unsigned char)(0x37u+i*17u+(i>>8));
	for(i=0;i<65536;++i)extension_reference[i]=(unsigned char)(0xc9u+i*29u+(i>>9));
	for(i=0;i<2;++i) {reset();assert(!run(i?0x58900001u:0));contents(i?0x58900001u:0);}
	successful_allocs=allocs;
	reset();snapshot_fault=1;assert(!run(0));contents(0);
	assert(base[0]!=base_reference[0] && extension[0]!=extension_reference[0]);
	for(i=0;i<4;++i) {
		reset();
		assert(prepare(&live,base,BASE_BYTES+(i==0?1:0)-(i==1?1:0),
			extension,EXT_BYTES+(i==2?1:0)-(i==3?1:0),0,&guard,&result)==-EINVAL);
		assert(!allocs && !hashes);no_writes();
	}
	for(i=0;i<2;++i) {
		reset();if(i)extension[EXT_BYTES-1]^=1;else base[BASE_BYTES-1]^=1;
		assert(run(0)==-EBADMSG);assert(hashes==i+1);no_writes();
		reset();bad_hash=i+1;assert(run(0)==-EBADMSG);assert(hashes==i+1);no_writes();
		reset();fail_hash=i+1;assert(run(0)==-EIO);assert(hashes==i+1);no_writes();
	}
	for(i=1;i<=successful_allocs;++i) {
		reset();fail_alloc=i;assert(run(0)==-ENOMEM);assert(allocs==i && frees==i-1);no_writes();
	}
	reset();irq_off=1;assert(run(0)==-EWOULDBLOCK);assert(!allocs);no_writes();
	reset();interrupt_flag=1;assert(run(0)==-EWOULDBLOCK);assert(!allocs);no_writes();
	for(i=0;i<7;++i) {
		reset();v=live;
		if(i==0)v.generation=0;
		if(i==1)v.bytes=OWNER_APROC_PRIMARY_RESERVATION_BYTES;
		if(i==2)v.cpu=(void *)0xff000000u;
		if(i==3)v.physical+=1;
		if(i==4)v.cpu=(void *)((uintptr_t)v.cpu+1);
		if(i==5)v.physical=0x80000000;
		if(i==6)v.generation++;
		assert(prepare(&v,base,BASE_BYTES,extension,EXT_BYTES,0,&guard,&result)==
			(i<3?-EINVAL:i==6?-ESTALE:-ERANGE));
		if(i==6) {assert(accesses==1 && !writes && !guards);failed();}
		else no_writes();
	}
	for(i=0;i<5;++i) {
		const void *b,*e;struct owner_aproc_terminal_prepared *out;
		reset();b=base;e=extension;out=&result;bad_guard=guard;
		if(i==0)e=base+64;
		if(i==1)out=(void *)(base+16);
		if(i==2)b=(void *)((uintptr_t)live.cpu+4096);
		if(i==3)e=(void *)((uintptr_t)live.cpu+EXT_OFFSET);
		if(i==4)bad_guard.verify=NULL;
		assert(prepare(&live,b,BASE_BYTES,e,EXT_BYTES,0,&bad_guard,out)==-EINVAL);
		assert(!allocs && !hashes);no_writes();
	}
	reset();access_error=-ENOENT;assert(run(0)==-ENOENT);
	assert(accesses==1 && !writes && !guards);failed();
	for(i=0;i<sizeof(guard_faults)/sizeof(guard_faults[0]);++i) {
		reset();fail_guard=guard_faults[i];assert(run(0)==-ECANCELED);
		assert(guards==fail_guard && nchunks==guards-1 && yields==nchunks);failed();
	}
	for(i=0;i<sizeof(read_faults)/sizeof(read_faults[0]);++i) {
		reset();corrupt_chunk=read_faults[i];
		corrupt_word=i==1?(BASE_BYTES%65536)/4-1:i==2?65536/4-1:i==3?OWNER_APROC_SHARED_WORDS-1:0;
		assert(run(0)==-EIO);assert(nchunks==corrupt_chunk && yields==nchunks-1);failed();
	}
	reset();cancel_yield=523;assert(run(0)==-ECANCELED);
	assert(guards==524 && nchunks==523 && chunks[522].offset==EXT_OFFSET+65536);failed();
	printf("PASS: %u compound IO cases; synthetic trusted hashes, actual transfer/order/readback and retained claim\n",cases);
	if(argc==3) {
		load_exact(argv[1],base_reference,BASE_BYTES,base_pin);
		load_exact(argv[2],extension_reference,EXT_BYTES,extension_pin);
		real_hash_mode=1;reset();assert(!run(0));contents(0);
		for(i=0;i<2;++i) {
			reset();if(i)extension[EXT_BYTES-1]^=1;else base[0xd760]^=1;
			assert(run(0)==-EBADMSG && hashes==i+1);no_writes();
		}
		puts("PASS: 3 exact-artifact cases; independent SHA256, complete arena equality, changed base/extension refusal; host IO model only");
	}
	free(storage);free(base);free(extension);free(base_reference);free(extension_reference);
	return 0;
}
