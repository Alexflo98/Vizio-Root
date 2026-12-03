#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "aproc_controls.h"

struct event { unsigned int write, word, value; };
struct fixture {
	unsigned int words[0x700], calls, fail_call, mismatch_call, change_call;
	struct event events[16];
};
static struct fixture f;
static unsigned int cases;
static int read_word(void *context, unsigned int word, unsigned int *value)
{
	struct fixture *p=context;
	assert(word<0x700 && p->calls<16);
	p->events[p->calls].write=0;p->events[p->calls].word=word;
	if(++p->calls==p->fail_call)return -1;
	*value=p->words[word];
	if(p->calls==p->mismatch_call || p->calls==p->change_call)*value^=1;
	p->events[p->calls-1].value=*value;
	return 0;
}
static int write_word(void *context, unsigned int word, unsigned int value)
{
	struct fixture *p=context;
	assert(word<0x700 && p->calls<16);
	p->events[p->calls].write=1;p->events[p->calls].word=word;
	p->events[p->calls].value=value;
	if(++p->calls==p->fail_call)return -1;
	p->words[word]=value;
	return 0;
}
static struct owner_aproc_controls io={&f,read_word,write_word};
static void reset(void) { memset(&f,0,sizeof(f)); }
static void layout_fixture(unsigned int mixer)
{
	unsigned int words[]={0x140,0x148,0x6a0}, w=words[mixer];
	reset();f.words[w]=0x1000;f.words[w+1]=3;f.words[w+2]=3072;f.words[w+3]=2;
}
int main(void)
{
	unsigned int mixer,i,j,word,words[]={0x140,0x148,0x6a0};
	unsigned int gains[]={0,1,2,0x100,0x4000,0x8000,0x1fffff,0x1000000,0x1ffffff,0x2000000};
	struct owner_aproc_layout out,saved;
	for(i=0;i<sizeof(gains)/sizeof(gains[0]);++i) {
		unsigned int encoded=gains[i] ? gains[i]*64-1 : 0;
		reset();assert(owner_aproc_set_main_gain(&io,gains[i])==0);
		assert(f.calls==4 && f.words[0x211]==encoded && f.words[0x214]==encoded);
		for(j=0;j<4;++j) {
			assert(f.events[j].write==(j%2==0));
			assert(f.events[j].word==(j<2 ? 0x211u : 0x214u));
			assert(f.events[j].value==encoded);
		}
		++cases;
	}
	for(i=1;i<=4;++i) {
		reset();f.fail_call=i;
		assert(owner_aproc_set_main_gain(&io,0)==OWNER_CONTROL_IO_ERROR && f.calls==i);++cases;
	}
	for(i=2;i<=4;i+=2) {
		reset();f.mismatch_call=i;
		assert(owner_aproc_set_main_gain(&io,0)==OWNER_CONTROL_MISMATCH && f.calls==i);++cases;
	}
	for(mixer=0;mixer<3;++mixer) {
		word=words[mixer];reset();f.words[word+4]=1;
		assert(owner_aproc_disable_mixer(&io,mixer)==0 && f.calls==2 && !f.words[word+4]);++cases;
		for(i=1;i<=2;++i) {
			reset();f.fail_call=i;
			assert(owner_aproc_disable_mixer(&io,mixer)==OWNER_CONTROL_IO_ERROR && f.calls==i);++cases;
		}
		reset();f.mismatch_call=2;
		assert(owner_aproc_disable_mixer(&io,mixer)==OWNER_CONTROL_MISMATCH);++cases;
		for(i=0;i<=10;++i) {
			layout_fixture(mixer);memset(&out,0xa5,sizeof(out));saved=out;f.fail_call=i;
			if(!i) {
				assert(owner_aproc_get_layout(&io,mixer,0x65000000,0x10000,&out)==0);
				assert(out.buffer_base==0x65001000 && out.buffer_bytes==18432);
				assert(out.banks==3 && out.bank_bytes==3072 && out.channels==2 && f.calls==10);
			} else {
				assert(owner_aproc_get_layout(&io,mixer,0x65000000,0x10000,&out)==OWNER_CONTROL_IO_ERROR);
				assert(!memcmp(&out,&saved,sizeof(out)) && f.calls==i);
			}
			++cases;
		}
		for(i=6;i<=9;++i) {
			layout_fixture(mixer);memset(&out,0xa5,sizeof(out));saved=out;f.change_call=i;
			assert(owner_aproc_get_layout(&io,mixer,0x65000000,0x10000,&out)==OWNER_CONTROL_UNSTABLE);
			assert(!memcmp(&out,&saved,sizeof(out)));++cases;
		}
		for(i=0;i<2;++i) {
			layout_fixture(mixer);memset(&out,0xa5,sizeof(out));saved=out;
			if(i)f.change_call=10;else f.words[word+4]=1;
			assert(owner_aproc_get_layout(&io,mixer,0x65000000,0x10000,&out)==OWNER_CONTROL_ACTIVE);
			assert(!memcmp(&out,&saved,sizeof(out)));++cases;
		}
		for(i=0;i<7;++i) {
			layout_fixture(mixer);memset(&out,0xa5,sizeof(out));saved=out;
			if(i<4)f.words[word+i]=i==0 ? 0x1001 : 0xffffffff;
			else f.words[word]=i==4 ? 0x10000-18432+4 : i==5 ? 0x10000 : 0xfffffffcu;
			assert(owner_aproc_get_layout(&io,mixer,0x65000000,0x10000,&out)==OWNER_CONTROL_BAD_LAYOUT);
			assert(!memcmp(&out,&saved,sizeof(out)));++cases;
		}
		/* Reservation-edge inclusivity: an arena ending exactly at the end fits. */
		layout_fixture(mixer);f.words[word]=0x10000-18432;
		assert(owner_aproc_get_layout(&io,mixer,0x65000000,0x10000,&out)==0);
		assert(out.buffer_base+out.buffer_bytes==0x65010000);++cases;
	}
	reset();memset(&out,0xa5,sizeof(out));saved=out;
	assert(owner_aproc_set_main_gain(&io,0x2000001)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_set_main_gain(&io,UINT_MAX)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_set_main_gain(NULL,0)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_disable_mixer(&io,3)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_get_layout(&io,3,0x65000000,0x10000,&out)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_get_layout(&io,0,0xfffff000,0x10000,&out)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_get_layout(&io,0,0x65000001,0x10000,&out)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_get_layout(&io,0,0x65000000,18431,&out)==OWNER_CONTROL_INVALID);
	assert(owner_aproc_get_layout(&io,0,0x65000000,0x10000,NULL)==OWNER_CONTROL_INVALID);
	assert(!f.calls && !memcmp(&out,&saved,sizeof(out)));cases+=9;
	{
		unsigned int headers[]={0x108,0xab000108,0x103,0x208,0,UINT_MAX};
		unsigned int values[]={0,1,0x12345678,UINT_MAX},h,a,v;
		for(h=0;h<6;++h)for(a=0;a<3;++a)for(v=0;v<4;++v) {
			unsigned int status=0xa5a5a5a5;
			int matches=h<2 && a==1;
			assert(owner_aproc_boot_notice(headers[h],a,values[v],&status)==matches);
			assert(status==(matches ? values[v] : 0xa5a5a5a5));++cases;
		}
		assert(!owner_aproc_boot_notice(0x108,1,1,NULL));++cases;
	}
	printf("PASS: %u control cases; gain/disable readback, IO failures, stable descriptors, reservation bounds, boot notices\n",cases);
	return 0;
}
