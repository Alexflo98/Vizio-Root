#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "aproc_drain_linux.h"
#include "aproc_irq_linux.h"
#include "tests/drain_platform.h"

__thread unsigned int owner_test_spin_depth, owner_test_control_depth;
spinlock_t mt53xx_bim_lock;
static struct owner_aproc_drain_linux state;
static struct irq_data data;
static unsigned int irq_identity;
static unsigned int cases, io_calls, guards, gic_calls, core_calls, software_pending;
static unsigned int fail_io, fail_guard, after_gic_pending, lose_hold, lost_clear;
static unsigned int control, pending, acked, cleared, bad_irq, posted_failure;
static int guard_error, gic_error, core_error;
static unsigned int trace[32], trace_count;
static void note(unsigned int op) { assert(trace_count<32);trace[trace_count++]=op; }
static int read_io(void *context,unsigned int offset,unsigned int *out)
{
	assert(context==&data);++io_calls;note(offset);
	if(offset==0x8080){assert(owner_test_spin_depth==2);*out=pending;}
	else {assert(offset==0x8908 && owner_test_spin_depth==1);*out=control;}
	return io_calls==fail_io?-EIO:0;
}
static int write_io(void *context,unsigned int offset,unsigned int value)
{
	int fail;
	assert(context==&data);++io_calls;note(offset);fail=io_calls==fail_io;
	if(offset==0x81b8){assert(owner_test_spin_depth==1 && value==0x80);if(!fail||posted_failure)++acked;}
	else {
		assert(offset==0x8088 && owner_test_spin_depth==2 && value==(1u<<26));
		if(!fail||posted_failure){++cleared;if(!lost_clear)pending&=~value;}
	}
	return fail?-EIO:0;
}
static int guard(void *context)
{
	assert(context==&data && owner_test_spin_depth==1);++guards;note(1);
	return guards==fail_guard?guard_error:0;
}
int owner_gic_drain_pending(struct irq_data *d)
{
	assert(d==&data && owner_test_spin_depth==1);assert(acked==1 && cleared==1 && !(pending&(1u<<26)));
	++gic_calls;note(2);
	if(after_gic_pending)pending|=1u<<26;
	if(lose_hold)control=(control&~3u)|(lose_hold-1);
	return gic_error;
}
int owner_irq_drain(unsigned int irq,void *dev_id,int (*drain)(struct irq_data *,void *),void *context)
{
	int rc;
	assert(irq==194 && dev_id==&irq_identity && context==&state && !owner_test_spin_depth);++core_calls;
	if(core_error)return core_error;
	data.irq=bad_irq?bad_irq:194;owner_test_spin_depth=1;
	rc=drain(&data,context);
	assert(owner_test_spin_depth==1);owner_test_spin_depth=0;
	if(!rc)software_pending=0;
	return rc;
}
static void reset(void)
{
	struct owner_aproc_register_io io={&data,read_io,write_io};
	struct owner_aproc_quiescence q={&data,guard};
	assert(!owner_test_spin_depth);
	assert(!owner_aproc_drain_linux_init(&state,&irq_identity,&io,&q));
	io_calls=guards=gic_calls=core_calls=acked=cleared=trace_count=0;
	fail_io=fail_guard=after_gic_pending=lose_hold=lost_clear=bad_irq=posted_failure=0;
	guard_error=gic_error=core_error=0;control=2;pending=~0u;software_pending=0x240;
}
static void run(int expected)
{
	assert(owner_aproc_drain_linux_run(&state)==expected);++cases;
	assert(!owner_test_spin_depth && core_calls==1 && io_calls<=6 && guards<=2 && gic_calls<=1);
	assert(software_pending==(expected?0x240u:0));
}
int main(void)
{
	unsigned int i,j;
	unsigned int pattern[]={0,~0u,0xa5a5a5a5u,0x5a5a5a5au};
	int errors[]={1,-EBUSY,-EOPNOTSUPP,-EIO};
	struct owner_aproc_register_io io={&data,read_io,write_io};
	struct owner_aproc_quiescence q={&data,guard};
	struct owner_aproc_drain_linux saved;
	spin_lock_init(&mt53xx_bim_lock);
	memset(&state,0xa5,sizeof state);saved=state;
	assert(owner_aproc_drain_linux_init(NULL,&irq_identity,&io,&q)==-EINVAL);++cases;
	assert(owner_aproc_drain_linux_init(&state,NULL,&io,&q)==-EINVAL);++cases;
	assert(owner_aproc_drain_linux_init(&state,&irq_identity,NULL,&q)==-EINVAL);++cases;
	assert(owner_aproc_drain_linux_init(&state,&irq_identity,&io,NULL)==-EINVAL);++cases;
	io.read=NULL;assert(owner_aproc_drain_linux_init(&state,&irq_identity,&io,&q)==-EINVAL);++cases;io.read=read_io;
	io.write=NULL;assert(owner_aproc_drain_linux_init(&state,&irq_identity,&io,&q)==-EINVAL);++cases;io.write=write_io;
	q.verify=NULL;assert(owner_aproc_drain_linux_init(&state,&irq_identity,&io,&q)==-EINVAL);++cases;q.verify=guard;
	assert(!memcmp(&state,&saved,sizeof state));
	assert(owner_aproc_drain_linux_run(NULL)==-EINVAL);++cases;
	for(i=0;i<4;++i){
		reset();switch(i){case 0:state.irq_dev_id=NULL;break;case 1:state.io.read=NULL;break;case 2:state.io.write=NULL;break;default:state.quiescence.verify=NULL;}
		assert(owner_aproc_drain_linux_run(&state)==-EINVAL && !core_calls && !io_calls);++cases;
	}
	for(i=0;i<4;++i)for(j=0;j<4;++j){
		unsigned int expected[]={1,0x8908,0x81b8,0x8088,0x8080,2,0x8080,1,0x8908};
		reset();control=(pattern[i]&~3u)|2;pending=pattern[j];run(0);
		assert(control==((pattern[i]&~3u)|2) && pending==(pattern[j]&~(1u<<26)));
		assert(trace_count==9 && !memcmp(trace,expected,sizeof expected));
		assert(acked==1 && cleared==1 && guards==2 && gic_calls==1);
	}
	for(i=1;i<=6;++i)for(j=0;j<2;++j){
		reset();fail_io=i;posted_failure=j;run(-EIO);assert(io_calls==i);
		assert(gic_calls==(i>=5));
	}
	for(i=1;i<=2;++i)for(j=0;j<4;++j){
		reset();fail_guard=i;guard_error=errors[j];run(errors[j]<0?errors[j]:-EBUSY);
		assert(guards==i && io_calls==(i==1?0u:5u));
	}
	for(i=0;i<4;++i)if(i!=2){reset();control=i;run(-EBUSY);assert(io_calls==1 && !acked);}
	for(i=0;i<4;++i)if(i!=2){reset();lose_hold=i+1;run(-EBUSY);assert(io_calls==6);}
	reset();lost_clear=1;run(-EAGAIN);assert(io_calls==4 && !gic_calls);
	reset();after_gic_pending=1;run(-EAGAIN);assert(io_calls==5 && guards==1);
	for(i=0;i<3;++i){reset();gic_error=errors[i+1];run(gic_error);assert(io_calls==4 && guards==1);}
	for(i=0;i<3;++i){reset();core_error=errors[i+1];run(core_error);assert(!io_calls && !guards);}
	for(i=193;i<=198;++i)if(i!=194){reset();bad_irq=i;run(-EINVAL);assert(!io_calls && !guards);}
	assert(!pthread_mutex_destroy(&mt53xx_bim_lock.native));
	printf("PASS: %u source/aggregate drain cases; all IO/guard/controller failures preserve software pending state\n",cases);
	return 0;
}
