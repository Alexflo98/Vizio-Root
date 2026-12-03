#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_mute.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const unsigned int offsets[] = {0x28640,0x2864c,0x28658,0x28684,0x28688};
struct op { unsigned int write, offset, value; };
struct model {
	unsigned int reg[5], calls, writes, fail_at, fail_at2, uncertain;
	unsigned int corrupt_at, corrupt_mask, drop_at, stuck;
	unsigned int holds, prepares, arms, starts, disarms, epoch;
	struct op log[128];
	struct owner_aproc_mute_report mute;
};
static unsigned int cases;
static unsigned int slot(unsigned int offset)
{
	unsigned int i;
	for(i=0;i<5;++i) if(offsets[i]==offset) return i;
	assert(0);return 0;
}
static int failed(struct model *m)
{
	return m->calls==m->fail_at || m->calls==m->fail_at2;
}
static int read_reg(void *context,unsigned int offset,unsigned int *value)
{
	struct model *m=context;unsigned int v=m->reg[slot(offset)];
	if(offset==0x28658) {
		/* Pad behavior is modeled, not electrical evidence. */
		if((m->reg[1]&0x20) && !(m->reg[3]&0x38000)) v=(v&~0x20u)|(m->reg[0]&0x20);
		if((m->reg[1]&0x800) && !(m->reg[4]&0x1c0)) v=(v&~0x800u)|(m->reg[0]&0x800);
		v^=m->stuck;
	}
	assert(m->calls<128);m->log[m->calls++]=(struct op){0,offset,v};
	if(failed(m)) return -1;
	*value=v^(m->calls==m->corrupt_at ? m->corrupt_mask : 0);return 0;
}
static int write_reg(void *context,unsigned int offset,unsigned int value)
{
	struct model *m=context;unsigned int i=slot(offset),mask;
	assert(i!=2);assert(m->calls<128);
	m->log[m->calls++]=(struct op){1,offset,value};++m->writes;
	/* No unmute request or collateral bits, including partial-failure paths. */
	mask=i==0 || i==1 ? 0x820 : i==3 ? 0x38000 : 0x1c0;
	assert(((value^m->reg[i])&~mask)==0);
	if(i==0) assert(!(value&0x20) || (m->reg[0]&0x20));
	if(i==0) assert((value&0x800) || !(m->reg[0]&0x800));
	if(i==1) assert((value&m->reg[1])==m->reg[1]);
	if(i==3) assert(!(value&mask) && !(m->reg[0]&0x20) && (m->reg[1]&0x20));
	if(i==4) assert(!(value&mask) && (m->reg[0]&0x800) && (m->reg[1]&0x800));
	if(m->calls!=m->drop_at && (!failed(m) || m->uncertain)) m->reg[i]=value;
	return failed(m) ? -1 : 0;
}
static struct owner_aproc_register_io ops(struct model *m)
{
	struct owner_aproc_register_io io={m,read_reg,write_reg};return io;
}
static void reset(struct model *m,unsigned int pattern)
{
	unsigned int i;memset(m,0,sizeof(*m));
	for(i=0;i<5;++i) m->reg[i]=pattern;
	/* Begin with both desired states deliberately absent. */
	m->reg[0]=(pattern|0x20)&~0x800u;m->reg[1]=pattern&~0x820u;
	m->reg[3]=pattern|0x38000;m->reg[4]=pattern|0x1c0;
}
static void checked(const struct owner_aproc_mute_pin_report *r,unsigned int level)
{
	assert(r->phase==OWNER_MUTE_CHECKED && !r->drive_result);
	assert(r->valid==15 && !r->mismatched);
	assert(!r->route && r->direction==1 && r->output==level && r->input==level);
}
static int mute(void *context)
{
	struct model *m=context;struct owner_aproc_register_io io=ops(m);
	return owner_aproc_assert_mute(&io,&m->mute);
}
static int hold(void *p) { ++((struct model *)p)->holds;return 0; }
static int prepare(void *p) { ++((struct model *)p)->prepares;return 0; }
static int arm(void *p,unsigned int e) { struct model *m=p;++m->arms;m->epoch=e;return 0; }
static int start(void *p,unsigned int e) { struct model *m=p;++m->starts;assert(m->epoch==e);return 0; }
static int next(void *p,struct owner_aproc_boot_event *e)
{
	struct model *m=p;*e=(struct owner_aproc_boot_event){m->epoch,0x108,1,1};return 1;
}
static int wait_once(void *p) { (void)p;assert(0);return -1; }
static int disarm(void *p) { ++((struct model *)p)->disarms;return 0; }
int main(void)
{
	struct model m;struct owner_aproc_register_io io,bad;
	struct owner_aproc_mute_report r,saved;
	struct owner_aproc_boot_report br;
	struct owner_aproc_boot_ops boot={&m,mute,hold,prepare,arm,start,next,wait_once,disarm};
	unsigned int bit,pattern,at,uncertain,local,which,i;
	const unsigned int checks[]={3,6,9,10,11,12,13,16,19,22,23,24,25,26};
	const unsigned int masks[]={0x20,0x20,0x8000,0x8000,0x20,0x20,0x20,0x800,0x800,0x40,0x40,0x800,0x800,0x800};
	const unsigned int drops[]={2,5,8,15,18,21};
	for(bit=0;bit<32;++bit) for(pattern=0;pattern<2;++pattern) {
		reset(&m,pattern ? ~(1u<<bit) : 1u<<bit);io=ops(&m);
		assert(!owner_aproc_assert_mute(&io,&r));checked(&r.amplifier,0);checked(&r.codec,1);
		assert(m.calls==26 && m.writes==6);
		for(i=0;i<26;++i) assert(m.log[i].write==(i==1 || i==4 || i==7 || i==14 || i==17 || i==20));
		/* A second request must still drive both pins and perform every check. */
		assert(!owner_aproc_assert_mute(&io,&r) && m.calls==52 && m.writes==12);
		++cases;
	}
	/* Every callback can fail before or after affecting the hardware model. */
	for(at=1;at<=26;++at) for(uncertain=0;uncertain<2;++uncertain) {
		struct owner_aproc_mute_pin_report *fault;
		reset(&m,0xa5a5a5a5);m.fail_at=at;m.uncertain=uncertain;io=ops(&m);
		assert(owner_aproc_assert_mute(&io,&r)==OWNER_MUTE_IO);
		which=at>13;local=which ? at-13 : at;fault=which ? &r.codec : &r.amplifier;
		checked(which ? &r.amplifier : &r.codec,which ? 0 : 1);
		if(local<=9) {
			assert(fault->drive_result==OWNER_MUTE_IO && fault->valid==15);
			assert((unsigned int)fault->phase==(local-1)/3);
		} else {
			assert(!fault->drive_result && fault->valid==(15u&~(1u<<(local-10))));
		}
		assert(m.calls==(local<=9 ? 17+local : 26));++cases;
	}
	/* Valid-but-wrong readbacks cannot be accepted as successful mute. */
	for(i=0;i<sizeof(checks)/sizeof(checks[0]);++i) {
		reset(&m,0x5a5a5a5a);io=ops(&m);m.corrupt_at=checks[i];m.corrupt_mask=masks[i];
		assert(owner_aproc_assert_mute(&io,&r)==OWNER_MUTE_MISMATCH);
		checked(checks[i]>13 ? &r.amplifier : &r.codec,checks[i]>13 ? 0 : 1);++cases;
	}
	for(i=0;i<sizeof(drops)/sizeof(drops[0]);++i) {
		reset(&m,0xffffffff);io=ops(&m);m.drop_at=drops[i];
		assert(owner_aproc_assert_mute(&io,&r)==OWNER_MUTE_MISMATCH);++cases;
	}
	for(bit=0;bit<3;++bit) {
		reset(&m,0);io=ops(&m);m.stuck=bit==0 ? 0x20 : bit==1 ? 0x800 : 0x820;
		assert(owner_aproc_assert_mute(&io,&r)==OWNER_MUTE_MISMATCH);
		assert(r.amplifier.mismatched==((m.stuck&0x20) ? 8u : 0u));
		assert(r.codec.mismatched==((m.stuck&0x800) ? 8u : 0u));++cases;
	}
	/* Both independent drives fail; final observations never erase IO errors. */
	reset(&m,0);io=ops(&m);m.fail_at=2;m.fail_at2=8;m.uncertain=1;
	assert(owner_aproc_assert_mute(&io,&r)==OWNER_MUTE_IO);
	assert(r.amplifier.drive_result==OWNER_MUTE_IO && r.codec.drive_result==OWNER_MUTE_IO);
	assert(m.calls==12 && m.writes==2);++cases;
	reset(&m,0);io=ops(&m);memset(&r,0x5a,sizeof(r));saved=r;
	assert(owner_aproc_assert_mute(NULL,&r)==OWNER_MUTE_INVALID);
	assert(owner_aproc_assert_mute(&io,NULL)==OWNER_MUTE_INVALID);
	bad=io;bad.read=NULL;assert(owner_aproc_assert_mute(&bad,&r)==OWNER_MUTE_INVALID);
	bad=io;bad.write=NULL;assert(owner_aproc_assert_mute(&bad,&r)==OWNER_MUTE_INVALID);
	assert(!m.calls && !memcmp(&r,&saved,sizeof(r)));++cases;
	/* Real mute helper inside the boot controller: failed mute blocks prepare/start. */
	for(at=0;at<=26;++at) {
		reset(&m,0);m.fail_at=at;m.uncertain=1;
		assert(owner_aproc_boot_run(&boot,7,1,&br)==(at ? OWNER_BOOT_IO_ERROR : OWNER_BOOT_OK));
		assert(m.holds==1 && m.starts==!at && m.prepares==!at && m.arms==!at && m.disarms==!!at);
		assert(br.phase==(at ? OWNER_BOOT_MUTE : OWNER_BOOT_NOTIFIED) && !br.cleanup_failed);
		assert(!owner_aproc_boot_stop(&boot,&br));checked(&m.mute.amplifier,0);checked(&m.mute.codec,1);++cases;
	}
	reset(&m,0);m.stuck=0x820;
	assert(owner_aproc_boot_run(&boot,7,1,&br)==OWNER_BOOT_CLEANUP_FAILED);
	assert(br.phase==OWNER_BOOT_MUTE && br.cause==OWNER_BOOT_IO_ERROR && br.cleanup_failed==OWNER_BOOT_MUTE_FAILED);
	assert(!m.starts && !m.prepares && !m.arms && m.holds==1 && m.disarms==1);++cases;
	printf("PASS: %u mute scenarios; preserved bits, both pins, all IO faults, readback mismatches and boot gating\n",cases);
	return 0;
}
