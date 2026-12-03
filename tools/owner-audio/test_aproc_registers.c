#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_registers.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const unsigned int offsets[]={0x8908,0x8904,0x5080,0x6000,0x5250,0x8800,0x8804,0x8808,0x81b8};
struct operation {unsigned int write, offset, value;};
struct model {
	unsigned int value[9], calls, writes, fail_at, corrupt_at, corrupt_mask;
	unsigned int fail_before_effect;
	int fail_rc;
	struct operation log[32];
};
static unsigned int cases;
static unsigned int slot(unsigned int offset)
{
	unsigned int i;
	for(i=0;i<9;++i) if(offsets[i]==offset) return i;
	assert(0);return 0;
}
static int read_reg(void *p,unsigned int offset,unsigned int *value)
{
	struct model *m=p;unsigned int v=m->value[slot(offset)];
	assert(m->calls<32);
	m->log[m->calls++]=(struct operation){0,offset,v};
	if(m->calls==m->fail_at) return m->fail_rc ? m->fail_rc : -1;
	*value=v^(m->calls==m->corrupt_at ? m->corrupt_mask : 0);
	return 0;
}
static int write_reg(void *p,unsigned int offset,unsigned int value)
{
	struct model *m=p;
	assert(m->calls<32);
	m->log[m->calls++]=(struct operation){1,offset,value};++m->writes;
	if(m->calls==m->fail_at && m->fail_before_effect)
		return m->fail_rc ? m->fail_rc : -1;
	m->value[slot(offset)]=value; /* A failed write can still have happened. */
	return m->calls==m->fail_at ? (m->fail_rc ? m->fail_rc : -1) : 0;
}
static struct owner_aproc_register_io ops(struct model *m)
{
	struct owner_aproc_register_io io={m,read_reg,write_reg};return io;
}
static void reset(struct model *m)
{
	memset(m,0,sizeof(*m));m->value[0]=0xa5a50002;m->value[1]=0x123453aa;
	m->value[2]=0xdeadbeef;m->value[3]=0x87654321;m->value[4]=~0u;
	m->value[5]=0x108;m->value[6]=1;m->value[7]=0x12345678;
}
static int invoke(struct owner_aproc_register_io *io,unsigned int which,
	struct owner_aproc_boot_event *event)
{
	switch(which) {
	case 0:return owner_aproc_register_hold(io);
	case 1:return owner_aproc_register_agent(io);
	case 2:return owner_aproc_register_bind(io,0x65041000,0x65);
	case 3:return owner_aproc_register_release(io);
	default:return owner_aproc_capture_irq0(io,7,event);
	}
}

static void legacy_hold_cases(void)
{
	struct model m;
	struct owner_aproc_register_io io,bad;
	unsigned int dsp,i,pattern,initial,bit,at,effect,sign,prior[9];
	unsigned int before=cases;
	for(dsp=0;dsp<2;++dsp) {
		bit=dsp ? 0x80u : 0x10u;
		/* Every bit preserved in both polarities, including the entire bank
		 * field and the other legacy processor's control. */
		for(i=0;i<32;++i) for(pattern=0;pattern<2;++pattern) {
			reset(&m);io=ops(&m);initial=pattern ? ~(1u<<i) : 1u<<i;
			m.value[2]=initial;memcpy(prior,m.value,sizeof(prior));
			assert(owner_aproc_register_legacy_hold(&io,dsp)==OWNER_REGISTER_OK);
			assert(m.calls==3 && m.writes==1);
			assert(m.log[0].offset==0x5080 && !m.log[0].write && m.log[0].value==initial);
			assert(m.log[1].offset==0x5080 && m.log[1].write && m.log[1].value==(initial&~bit));
			assert(m.log[2].offset==0x5080 && !m.log[2].write && m.log[2].value==(initial&~bit));
			prior[2]&=~bit;assert(!memcmp(prior,m.value,sizeof(prior)));++cases;
		}
		/* All four combinations of legacy controls, with a populated bank. */
		for(i=0;i<4;++i) {
			reset(&m);io=ops(&m);initial=0xa6500301u|((i&1u)<<4)|((i&2u)<<6);
			m.value[2]=initial;
			assert(!owner_aproc_register_legacy_hold(&io,dsp));
			assert(m.value[2]==(initial&~bit) && m.calls==3 && m.writes==1);++cases;
		}
		/* Stop at every failed IO, including positive errors and a write
		 * that has already changed the register before reporting failure. */
		for(at=1;at<=3;++at) for(sign=0;sign<2;++sign)
			for(effect=0;effect<(at==2 ? 2u : 1u);++effect) {
				reset(&m);io=ops(&m);initial=m.value[2]|bit;m.value[2]=initial;
				memcpy(prior,m.value,sizeof(prior));m.fail_at=at;
				m.fail_rc=sign ? 7 : -7;m.fail_before_effect=effect;
				assert(owner_aproc_register_legacy_hold(&io,dsp)==OWNER_REGISTER_IO);
				assert(m.calls==at && m.writes==(at>1));
				if(at==3 || (at==2 && !effect)) prior[2]&=~bit;
				assert(!memcmp(prior,m.value,sizeof(prior)));++cases;
			}
		reset(&m);io=ops(&m);m.corrupt_at=3;m.corrupt_mask=bit;
		assert(owner_aproc_register_legacy_hold(&io,dsp)==OWNER_REGISTER_MISMATCH);
		assert(m.calls==3 && m.writes==1 && !(m.value[2]&bit));++cases;
		/* Unrelated fields may differ in the returned readback; this
		 * primitive checks only the selected control bit. */
		reset(&m);io=ops(&m);m.corrupt_at=3;m.corrupt_mask=0x07f00000u|(dsp ? 0x10u : 0x80u);
		assert(owner_aproc_register_legacy_hold(&io,dsp)==OWNER_REGISTER_OK);
		assert(m.calls==3 && m.writes==1);++cases;
	}
	reset(&m);io=ops(&m);memcpy(prior,m.value,sizeof(prior));
	assert(owner_aproc_register_legacy_hold(&io,2)==OWNER_REGISTER_INVALID);
	assert(owner_aproc_register_legacy_hold(&io,~0u)==OWNER_REGISTER_INVALID);
	assert(owner_aproc_register_legacy_hold(NULL,0)==OWNER_REGISTER_INVALID);
	bad=io;bad.read=NULL;assert(owner_aproc_register_legacy_hold(&bad,0)==OWNER_REGISTER_INVALID);
	bad=io;bad.write=NULL;assert(owner_aproc_register_legacy_hold(&bad,1)==OWNER_REGISTER_INVALID);
	assert(!m.calls && !m.writes && !memcmp(prior,m.value,sizeof(prior)));++cases;
	printf("PASS: %u legacy DSP hold scenarios; exact selected control, shared-bank preservation, IO faults and no release\n",cases-before);
}

int main(void)
{
	struct model m;struct owner_aproc_register_io io,bad;
	struct owner_aproc_boot_event event,saved;
	unsigned int i,bank,which,at,pattern,original;
	const unsigned int counts[]={5,5,10,3,4};
	/* Preserve every unrelated control bit, then test both clear/set patterns. */
	for(i=0;i<32;++i) for(pattern=0;pattern<2;++pattern) {
		reset(&m);io=ops(&m);original=pattern ? ~(1u<<i) : 1u<<i;m.value[0]=original;
		assert(!owner_aproc_register_hold(&io));
		assert(m.value[0]==((original|2u)&~1u) && m.calls==5 && m.writes==2);
		assert(m.log[1].value==(original|2u) && m.log[3].value==((original|2u)&~1u));
		assert(!owner_aproc_register_release(&io));
		assert(m.value[0]==(original|3u) && m.calls==8 && m.writes==3);++cases;
	}
	for(bank=0;bank<128;++bank) for(pattern=0;pattern<3;++pattern) {
		reset(&m);io=ops(&m);original=pattern==0 ? 0 : pattern==1 ? ~0u : 0xa5a5a5a5;
		m.value[1]=m.value[2]=original;
		assert(!owner_aproc_register_bind(&io,(bank<<24)+0x41000,bank));
		assert(m.calls==10 && m.writes==3);
		assert(m.value[2]==((original&~0x07f00000u)|(bank<<20)));
		assert(m.value[1]==((bank<<24)+0x41000 | ((original|1u)&0x3ffu)));
		assert(m.value[0]==0xa5a50002);++cases;
	}
	reset(&m);io=ops(&m);assert(!owner_aproc_register_agent(&io));
	assert(m.value[3]==(0x87654321u|0x20000000u) && !m.value[4]);
	assert(m.calls==5 && m.writes==2);++cases;
	for(which=1;which<4;++which) for(i=0;i<4;++i) if(i!=2) {
		reset(&m);io=ops(&m);m.value[0]=(m.value[0]&~3u)|i;
		assert(invoke(&io,which,&event)==OWNER_REGISTER_STATE);
		assert(m.calls==1 && !m.writes);++cases;
	}
	for(which=0;which<5;++which) for(at=1;at<=counts[which];++at) {
		reset(&m);io=ops(&m);m.fail_at=at;memset(&event,0x5a,sizeof(event));saved=event;
		assert(invoke(&io,which,&event)==OWNER_REGISTER_IO);
		assert(!memcmp(&event,&saved,sizeof(event)));
		if(which==4) {
			assert(m.calls==(at<4 ? at+1 : 4));
			assert(m.log[m.calls-1].write && m.log[m.calls-1].offset==0x81b8 && m.log[m.calls-1].value==0x80);
		} else assert(m.calls==at);
		++cases;
	}
	/* Deliberately inconsistent readback must fail before any later stage. */
	for(which=0;which<4;++which) {
		reset(&m);io=ops(&m);
		m.corrupt_at=which==0 ? 3 : which==1 ? 4 : which==2 ? 4 : 3;
		m.corrupt_mask=which==0 ? 2 : which==1 ? 0x20000000u : which==2 ? 0x100000u : 1;
		assert(invoke(&io,which,&event)==OWNER_REGISTER_MISMATCH);
		assert(m.calls==m.corrupt_at);++cases;
	}
	reset(&m);io=ops(&m);m.corrupt_at=5;m.corrupt_mask=1;
	assert(owner_aproc_register_hold(&io)==OWNER_REGISTER_MISMATCH);++cases;
	reset(&m);io=ops(&m);m.corrupt_at=10;m.corrupt_mask=0x400;
	assert(owner_aproc_register_bind(&io,0x65041000,0x65)==OWNER_REGISTER_MISMATCH);++cases;
	/* Capture unrelated/zero/full-width messages too; decoding is separate. */
	for(i=0;i<4;++i) {
		reset(&m);io=ops(&m);m.value[5]=i ? ~0u : 0x108;
		m.value[6]=i;m.value[7]=i ? ~0u : 0;
		assert(!owner_aproc_capture_irq0(&io,~0u,&event));
		assert(event.epoch==~0u && event.header==m.value[5] && event.argument1==i && event.argument2==m.value[7]);
		assert(m.calls==4 && m.writes==1 && m.value[8]==0x80);++cases;
	}
	reset(&m);io=ops(&m);memset(&event,0x5a,sizeof(event));saved=event;
	assert(owner_aproc_register_bind(&io,0x65041001,0x65)==OWNER_REGISTER_INVALID);
	assert(owner_aproc_register_bind(&io,0x65041000,0x64)==OWNER_REGISTER_INVALID);
	assert(owner_aproc_register_bind(&io,0x80041000,0x80)==OWNER_REGISTER_INVALID);
	assert(owner_aproc_capture_irq0(&io,0,&event)==OWNER_REGISTER_INVALID);
	assert(owner_aproc_capture_irq0(&io,7,NULL)==OWNER_REGISTER_INVALID);
	for(which=0;which<5;++which) {
		assert(invoke(NULL,which,&event)==OWNER_REGISTER_INVALID);
		bad=io;bad.read=NULL;assert(invoke(&bad,which,&event)==OWNER_REGISTER_INVALID);
		bad=io;bad.write=NULL;assert(invoke(&bad,which,&event)==OWNER_REGISTER_INVALID);
	}
	assert(!m.calls && !memcmp(&event,&saved,sizeof(event)));++cases;
	printf("PASS: %u original register scenarios; preserved bits, all supported banks, every IO failure, readback faults and IRQ acknowledgement\n",cases);
	legacy_hold_cases();
	printf("PASS: %u total register scenarios\n",cases);
	return 0;
}
