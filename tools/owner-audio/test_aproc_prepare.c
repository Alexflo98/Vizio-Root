#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_prepare.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define POOL OWNER_APROC_PRIMARY_RESERVATION_BYTES
#define REGIONS (OWNER_APROC_WORK_OFFSET+OWNER_APROC_REGMAP_OFFSET)
static unsigned char arena[POOL+128], archive[144];
static unsigned int cases;
static const unsigned int ids[8] = {1,0x113,0x114,0x115,0x116,0x117,0x11e,0x8c};
static const unsigned int values[8] = {0x65041000,0xaf4ea0,0xc43fc0,0x10000,0xe6dc00,0xefdc00,0xf45c00,1};
static void put(unsigned int at, unsigned int value)
{
	unsigned int i;
	for (i=0;i<4;++i) archive[at+i]=(unsigned char)(value>>(i*8));
}
static unsigned char *load(const char *path, size_t *bytes)
{
	FILE *f=fopen(path,"rb"); long length; unsigned char *p;
	assert(f && !fseek(f,0,SEEK_END)); length=ftell(f);
	assert(length>0 && length<16*1024*1024 && !fseek(f,0,SEEK_SET));
	p=malloc((size_t)length); assert(p);
	assert(fread(p,1,(size_t)length,f)==(size_t)length && !fclose(f));
	*bytes=(size_t)length; return p;
}
static void untouched(const struct owner_aproc_prepared *r, const struct owner_aproc_prepared *before)
{
	unsigned int i;
	assert(!memcmp(r,before,sizeof(*r)));
	for(i=0;i<sizeof(arena);++i) assert(arena[i]==0xa5);
	++cases;
}
static void contents(const unsigned char *image, unsigned int bytes)
{
	unsigned int i,j;
	for(i=0;i<sizeof(arena);++i) {
		unsigned char expected=0xa5;
		if(i>=64+OWNER_APROC_WORK_OFFSET && i<64+OWNER_APROC_WORK_OFFSET+bytes)
			expected=image[i-64-OWNER_APROC_WORK_OFFSET];
		if(i>=64+REGIONS && i<64+REGIONS+OWNER_APROC_SHARED_WORDS*4) {
			unsigned int relative=i-64-REGIONS;
			expected=0;
			for(j=0;j<8;++j) if(relative/4==ids[j]) expected=(unsigned char)(values[j]>>((relative%4)*8));
		}
		assert(arena[i]==expected);
	}
}
int main(int argc, char **argv)
{
	struct owner_aproc_window w={0x65000000,0xe3000000,POOL}, changed;
	struct owner_aproc_boot_plan p,before;
	struct owner_aproc_prepared r,saved;
	unsigned int bank,offset,chip,i;
	/* Every supported bank, with two pool alignments and both chip branches. */
	for(bank=0;bank<128;++bank) for(offset=0;offset<=0x1000;offset+=0x1000)
	for(chip=0;chip<2;++chip) {
		changed=w; changed.physical=(bank<<24)+offset;
		assert(!owner_aproc_plan_boot(&changed,578048,chip ? 0x58900001 : 0x58900002,&p));
		assert(p.dram_bank==bank && p.words[0].value==changed.physical+0x41000);
		assert(p.words[1].value==0xaf4ea0 && p.words[2].value==0xc43fc0);
		assert(p.words[3].value==0x10000 && p.pts.physical==changed.physical+0xc84fc0);
		assert(p.pts.bytes==0x10000 && p.shared.bytes==0xbe0*4);
		assert(p.shared_sync.bytes==0xbe0*4+64 && p.words[7].value==!chip);
		assert(p.fifo[0].bytes==0x90000 && p.fifo[1].bytes==0x48000 && p.fifo[2].bytes==0x48000);
		assert(p.pool.bytes==0x1047c00 && p.pool.physical==changed.physical);
		for(i=0;i<4;++i) {
			assert(p.software_mix[i].physical==changed.physical+0x1007c00+i*0x10000);
			assert(p.software_mix[i].bytes==0x10000);
		}
		for(i=0;i<8;++i) assert(p.words[i].word==ids[i]);
		for(i=0;i<3;++i) assert(p.words[i+4].value==values[i+4]+offset);
		++cases;
	}
	memset(&p,0x5a,sizeof(p));before=p;
	for(i=0;i<9;++i) {
		changed=w;
		switch(i) {
		case 0: changed.physical=0x80000000; break;
		case 1: changed.physical+=0x80000; break; /* FIFO crosses selected bank. */
		case 2: changed.physical+=1; break;
		case 3: changed.virtual_base=0xff000000; break;
		case 4: changed.bytes=0xf8d000; break;
		case 5: changed.bytes=0xc90000; break;
		case 6: changed.bytes=0xb42000; break;
		case 7: changed.bytes=0; break;
		case 8: changed.bytes=0x1000000; break; /* Earlier partial test window. */
		}
		assert(owner_aproc_plan_boot(&changed,578048,0,&p));
		assert(!memcmp(&p,&before,sizeof(p))); ++cases;
	}
	assert(owner_aproc_plan_boot(NULL,578048,0,&p));
	assert(owner_aproc_plan_boot(&w,0,0,&p));
	assert(owner_aproc_plan_boot(&w,63,0,&p));
	assert(owner_aproc_plan_boot(&w,578048,0,NULL));
	assert(!memcmp(&p,&before,sizeof(p))); ++cases;
	memcpy(archive,"adspbin",7);put(32,1);put(36,144);
	memcpy(archive+40,"mcd_ms12b_aarm_full.bin",sizeof("mcd_ms12b_aarm_full.bin"));
	put(72,104);put(76,64);
	for(i=80;i<144;++i) archive[i]=(unsigned char)(i%4+1);
	memset(arena,0xa5,sizeof(arena));memset(&r,0x5a,sizeof(r));saved=r;
	assert(owner_aproc_prepare(arena+64,POOL,&w,archive,143,0,&r)==OWNER_PREPARE_CONTAINER);untouched(&r,&saved);
	assert(owner_aproc_prepare(arena+64,POOL-1,&w,archive,144,0,&r)==OWNER_PREPARE_INVALID);untouched(&r,&saved);
	changed=w;changed.physical+=0x80000;
	assert(owner_aproc_prepare(arena+64,POOL,&changed,archive,144,0,&r)==OWNER_PREPARE_RANGE);untouched(&r,&saved);
	changed=w;changed.bytes=0x1000000;
	assert(owner_aproc_prepare(arena+64,POOL,&changed,archive,144,0,&r)==OWNER_PREPARE_RANGE);untouched(&r,&saved);
	assert(owner_aproc_prepare(arena+64,POOL,&w,arena+128,144,0,&r)==OWNER_PREPARE_OVERLAP);untouched(&r,&saved);
	assert(owner_aproc_prepare(arena+64,POOL,&w,archive,144,0,(void *)(arena+128))==OWNER_PREPARE_OVERLAP);untouched(&r,&saved);
	assert(owner_aproc_prepare((void *)(uintptr_t)(UINTPTR_MAX-31),POOL,&w,archive,144,0,&r)==OWNER_PREPARE_INVALID);untouched(&r,&saved);
	assert(!owner_aproc_prepare(arena+64,POOL,&w,archive,144,0,&r));
	assert(r.payload.offset==80 && r.payload.bytes==64);
	contents(archive+80,64);++cases;
	printf("PASS: %u preparation scenarios; bank selection, complete PTS/FIFO bounds, chip branches, all shared words and whole-arena guards\n",cases);
	if(argc==3) {
		size_t bytes,expected_bytes;
		unsigned char *real=load(argv[1],&bytes),*expected=load(argv[2],&expected_bytes);
		assert(expected_bytes==578048);
		memset(arena,0xa5,sizeof(arena));
		assert(!owner_aproc_prepare(arena+64,POOL,&w,real,bytes,0,&r));
		assert(r.payload.offset==0x162eb4 && r.payload.bytes==expected_bytes);
		contents(expected,(unsigned int)expected_bytes);
		puts("PASS: full archived payload and boot shared words prepared; all other arena bytes unchanged");
		free(real);free(expected);
	}
	return 0;
}
