#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_events.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned int cases;
static struct owner_aproc_boot_event message(unsigned int epoch,unsigned int n)
{
	struct owner_aproc_boot_event e={epoch,n,n^0x5a5a5a5au,~n};return e;
}
static void live(struct owner_aproc_events *q,unsigned int epoch)
{
	assert(!owner_aproc_events_init(q));assert(!owner_aproc_events_arm(q,epoch));
	assert(!owner_aproc_events_begin(q,epoch));assert(!owner_aproc_events_finish(q,epoch,0));
}
static void no_event(struct owner_aproc_events *q,int expected)
{
	struct owner_aproc_boot_event e={11,22,33,44},saved=e;
	assert(owner_aproc_events_next(q,&e)==expected && !memcmp(&e,&saved,sizeof(e)));
}
struct model {
	struct owner_aproc_events q;
	struct owner_aproc_register_io io;
	unsigned int header,arg1,arg2,run,capture_calls,acks,fail_capture;
	unsigned int release_calls,fail_release,immediate,capture_fault_after_good,overflow;
	unsigned int muted,held,prepared,armed,started,closed,arm_failure,stale_captures;
};
static int read_reg(void *context,unsigned int offset,unsigned int *value)
{
	struct model *m=context;
	if(offset==0x8908) {
		++m->release_calls;*value=m->run;
		return m->release_calls==m->fail_release ? -1 : 0;
	}
	++m->capture_calls;
	assert(offset==0x8800 || offset==0x8804 || offset==0x8808);
	if(m->capture_calls==m->fail_capture) return -1;
	*value=offset==0x8800 ? m->header : offset==0x8804 ? m->arg1 : m->arg2;
	return 0;
}
static int write_reg(void *context,unsigned int offset,unsigned int value)
{
	struct model *m=context;unsigned int i;
	if(offset==0x8908) {
		++m->release_calls;m->run=value;
		/* Model an immediate completion AFTER the release write, before its
		 * readback/return. It must remain provisional until finish commits. */
		if(m->immediate) {
			assert(!owner_aproc_events_capture_irq0(&m->q,m->q.epoch,&m->io));
			no_event(&m->q,OWNER_EVENTS_STATE);
		}
		if(m->capture_fault_after_good) {
			m->fail_capture=m->capture_calls+m->capture_fault_after_good;
			assert(owner_aproc_events_capture_irq0(&m->q,m->q.epoch,&m->io)==OWNER_EVENTS_FAULT);
		}
		if(m->overflow) for(i=0;i<OWNER_EVENTS_CAPACITY;++i) {
			struct owner_aproc_boot_event e=message(m->q.epoch,i);
			assert(owner_aproc_events_push(&m->q,&e)==(i+1==OWNER_EVENTS_CAPACITY ? OWNER_EVENTS_FAULT : 0));
		}
		return m->release_calls==m->fail_release ? -1 : 0;
	}
	assert(offset==0x81b8 && value==0x80);++m->capture_calls;++m->acks;
	return m->capture_calls==m->fail_capture ? -1 : 0;
}
static void reset(struct model *m)
{
	memset(m,0,sizeof(*m));m->io=(struct owner_aproc_register_io){m,read_reg,write_reg};
	m->header=0x108;m->arg1=m->arg2=1;m->run=2;
	assert(!owner_aproc_events_init(&m->q));
}
static int mute(void *p) { ++((struct model *)p)->muted;return 0; }
static int hold(void *p) { struct model *m=p;++m->held;m->run=2;return 0; }
static int prepare(void *p) { ++((struct model *)p)->prepared;return 0; }
static int arm(void *p,unsigned int epoch)
{
	struct model *m=p;unsigned int i;++m->armed;
	assert(!owner_aproc_events_arm(&m->q,epoch));
	for(i=0;i<m->stale_captures;++i)
		assert(owner_aproc_events_capture_irq0(&m->q,epoch,&m->io)==OWNER_EVENTS_IGNORED);
	return m->arm_failure ? -1 : 0;
}
static int start(void *p,unsigned int epoch)
{
	struct model *m=p;int rc;++m->started;
	if(owner_aproc_events_begin(&m->q,epoch)) return -1;
	rc=owner_aproc_register_release(&m->io);
	return owner_aproc_events_finish(&m->q,epoch,rc);
}
static int next(void *p,struct owner_aproc_boot_event *event)
{
	return owner_aproc_events_next(&((struct model *)p)->q,event);
}
static int wait_once(void *p) { (void)p;return 0; }
static int disarm(void *p) { struct model *m=p;++m->closed;return owner_aproc_events_close(&m->q); }
int main(void)
{
	struct owner_aproc_events q,saved;
	struct owner_aproc_boot_event e,out,reference[8];
	struct owner_aproc_boot_report report;
	struct model m;
	struct owner_aproc_boot_ops boot={&m,mute,hold,prepare,arm,start,next,wait_once,disarm};
	unsigned int i,j,at,phase,epoch,seed=0x174ba701u,length=0,sequence=0;
	/* Ring wrap and FIFO order compared with an independent shifted list. */
	live(&q,7);
	for(i=0;i<100000;++i) {
		seed=1664525u*seed+1013904223u;
		if(!length || (length<8 && seed&0x40000000)) {
			e=message(7,++sequence);reference[length++]=e;
			assert(!owner_aproc_events_push(&q,&e));
		} else {
			assert(owner_aproc_events_next(&q,&out)==1 && !memcmp(&out,&reference[0],sizeof(out)));
			--length;memmove(reference,reference+1,length*sizeof(out));
		}
		assert(q.count==length);++cases;
	}
	while(length) {
		assert(owner_aproc_events_next(&q,&out)==1 && !memcmp(&out,&reference[0],sizeof(out)));
		--length;memmove(reference,reference+1,length*sizeof(out));
	}
	no_event(&q,0);
	/* Overflow faults all queued events in STARTING and LIVE alike. */
	for(phase=0;phase<2;++phase) for(j=0;j<8;++j) {
		live(&q,7);
		for(i=0;i<j;++i) {e=message(7,i);assert(!owner_aproc_events_push(&q,&e));assert(owner_aproc_events_next(&q,&out)==1);}
		if(!phase) {assert(!owner_aproc_events_close(&q));assert(!owner_aproc_events_arm(&q,8));assert(!owner_aproc_events_begin(&q,8));}
		for(i=0;i<8;++i) {e=message(q.epoch,i);assert(!owner_aproc_events_push(&q,&e));}
		assert(owner_aproc_events_push(&q,&e)==OWNER_EVENTS_FAULT && q.faults==OWNER_EVENTS_OVERFLOW && !q.count);
		no_event(&q,OWNER_EVENTS_FAULT);
		assert(owner_aproc_events_finish(&q,q.epoch,0)==OWNER_EVENTS_FAULT);
		assert(!owner_aproc_events_close(&q) && q.faults==OWNER_EVENTS_OVERFLOW);
		assert(!owner_aproc_events_arm(&q,q.epoch+1) && !q.faults);++cases;
	}
	for(epoch=1;epoch<=16;++epoch) {
		assert(!owner_aproc_events_init(&q));assert(!owner_aproc_events_arm(&q,epoch));
		e=message(epoch,1);
		for(i=0;i<5;++i) assert(owner_aproc_events_push(&q,&e)==OWNER_EVENTS_IGNORED && !q.count);
		assert(q.discarded_before_start==5);
		assert(!owner_aproc_events_begin(&q,epoch));assert(!owner_aproc_events_push(&q,&e));
		no_event(&q,OWNER_EVENTS_STATE);saved=q;
		out=message(epoch+1,2);assert(owner_aproc_events_push(&q,&out)==OWNER_EVENTS_IGNORED && !memcmp(&q,&saved,sizeof(q)));
		assert(owner_aproc_events_finish(&q,epoch+1,0)==OWNER_EVENTS_EPOCH && !memcmp(&q,&saved,sizeof(q)));
		assert(!owner_aproc_events_finish(&q,epoch,0));assert(owner_aproc_events_next(&q,&out)==1 && !memcmp(&out,&e,sizeof(e)));
		assert(!owner_aproc_events_close(&q));saved=q;
		for(i=1;i<=epoch;++i) assert(owner_aproc_events_arm(&q,i)==OWNER_EVENTS_EPOCH && !memcmp(&q,&saved,sizeof(q)));
		assert(!owner_aproc_events_arm(&q,epoch+1));++cases;
	}
	/* Every nonempty combination remains latched, including release failure
	 * after a capture fault. Older epochs cannot poison a newer attempt. */
	for(i=1;i<16;++i) {
		live(&q,7);e=message(7,1);assert(!owner_aproc_events_push(&q,&e));
		assert(owner_aproc_events_fail(&q,7,i)==OWNER_EVENTS_FAULT && q.faults==i && !q.count);
		assert(owner_aproc_events_finish(&q,7,-1)==OWNER_EVENTS_FAULT && q.faults==(i|4));
		saved=q;assert(owner_aproc_events_fail(&q,6,1)==OWNER_EVENTS_EPOCH && !memcmp(&q,&saved,sizeof(q)));
		no_event(&q,OWNER_EVENTS_FAULT);++cases;
	}
	live(&q,~0u);assert(!owner_aproc_events_close(&q));saved=q;
	assert(owner_aproc_events_arm(&q,0)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_arm(&q,1)==OWNER_EVENTS_EPOCH && !memcmp(&q,&saved,sizeof(q)));++cases;
	/* Exact capture helper IO faults: read errors still attempt the ack; a
	 * failed ack never publishes a seemingly good completion. */
	for(phase=0;phase<3;++phase) for(at=0;at<=4;++at) {
		reset(&m);assert(!owner_aproc_events_arm(&m.q,7));
		if(phase) assert(!owner_aproc_events_begin(&m.q,7));
		if(phase==2) assert(!owner_aproc_events_finish(&m.q,7,0));
		m.fail_capture=at;
		assert(owner_aproc_events_capture_irq0(&m.q,7,&m.io)==(at ? OWNER_EVENTS_FAULT : phase ? 0 : OWNER_EVENTS_IGNORED));
		assert(m.acks==1 && m.capture_calls==(at && at<4 ? at+1 : 4));
		assert(m.q.count==(!at && phase ? 1u : 0u));
		if(at) {assert(m.q.faults==OWNER_EVENTS_CAPTURE_FAILED);no_event(&m.q,OWNER_EVENTS_FAULT);}
		++cases;
	}
	reset(&m);assert(!owner_aproc_events_arm(&m.q,8));saved=m.q;
	assert(owner_aproc_events_capture_irq0(&m.q,7,&m.io)==OWNER_EVENTS_IGNORED && !m.capture_calls && !memcmp(&m.q,&saved,sizeof(saved)));
	assert(!owner_aproc_events_close(&m.q));
	assert(owner_aproc_events_capture_irq0(&m.q,8,&m.io)==OWNER_EVENTS_STATE && !m.capture_calls);++cases;
	/* Real capture + register-release + queue + boot controller integration. */
	for(at=0;at<=3;++at) {
		reset(&m);m.immediate=1;m.fail_release=at;m.stale_captures=3;
		assert(owner_aproc_boot_run(&boot,9,2,&report)==(at ? OWNER_BOOT_IO_ERROR : OWNER_BOOT_OK));
		assert(report.phase==(at ? OWNER_BOOT_START : OWNER_BOOT_NOTIFIED));
		assert(m.q.discarded_before_start==3 && m.started==1);
		if(at) {assert(m.q.faults==OWNER_EVENTS_RELEASE_FAILED && m.closed==1 && m.muted==2 && m.held==2);}
		else {assert(!m.q.faults && !owner_aproc_boot_stop(&boot,&report));}
		++cases;
	}
	for(at=1;at<=4;++at) {
		reset(&m);m.immediate=1;m.capture_fault_after_good=at;
		assert(owner_aproc_boot_run(&boot,9,2,&report)==OWNER_BOOT_IO_ERROR);
		assert(report.phase==OWNER_BOOT_START && m.q.faults==OWNER_EVENTS_CAPTURE_FAILED && !m.q.count && m.closed==1);++cases;
	}
	reset(&m);m.immediate=m.overflow=1;
	assert(owner_aproc_boot_run(&boot,9,2,&report)==OWNER_BOOT_IO_ERROR && m.q.faults==OWNER_EVENTS_OVERFLOW);++cases;
	reset(&m);m.arm_failure=1;
	assert(owner_aproc_boot_run(&boot,9,2,&report)==OWNER_BOOT_IO_ERROR && report.phase==OWNER_BOOT_ARM && !m.started && m.closed==1 && m.q.state==OWNER_EVENTS_CLOSED);++cases;
	reset(&m);m.stale_captures=4;
	assert(owner_aproc_boot_run(&boot,9,2,&report)==OWNER_BOOT_TIMEOUT && report.polls==2 && !m.q.count && m.closed==1);++cases;
	/* Invalid/state-misordered operations do not change queues or outputs. */
	live(&q,7);saved=q;e=message(7,0);
	assert(owner_aproc_events_arm(&q,8)==OWNER_EVENTS_STATE);
	assert(owner_aproc_events_begin(&q,7)==OWNER_EVENTS_STATE);
	assert(owner_aproc_events_finish(&q,7,0)==OWNER_EVENTS_STATE);
	assert(owner_aproc_events_push(&q,NULL)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_next(&q,NULL)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_fail(&q,7,16)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_fail(&q,7,0)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_capture_irq0(&q,7,NULL)==OWNER_EVENTS_INVALID);
	e.epoch=0;assert(owner_aproc_events_push(&q,&e)==OWNER_EVENTS_INVALID);
	assert(!memcmp(&q,&saved,sizeof(q)));
	assert(owner_aproc_events_init(NULL)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_arm(NULL,1)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_begin(NULL,1)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_finish(NULL,1,0)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_push(NULL,&e)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_next(NULL,&e)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_fail(NULL,1,1)==OWNER_EVENTS_INVALID);
	assert(owner_aproc_events_close(NULL)==OWNER_EVENTS_INVALID);++cases;
	printf("PASS: %u event checks; FIFO/wrap, release transaction, stale epochs, capture faults, overflow and boot integration\n",cases);
	return 0;
}
