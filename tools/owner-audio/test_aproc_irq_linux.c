#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_irq_linux.h"
#include <stdio.h>
#include <string.h>

__thread unsigned int owner_test_spin_depth,owner_test_control_depth;
struct model {
	struct owner_aproc_irq_linux adapter;
	struct irq_chip chip;
	struct irq_desc desc;
	irq_handler_t handler;void *context;
	unsigned int registered,requests,frees,disables,enables,syncs,drains;
	unsigned int absent,noauto,request_fail,early,early_ack_fail,deliver_enable;
	unsigned int capture_calls,capture_fail,release_calls,release_fail,drain_fail;
	unsigned int run,acks,header,arg1,arg2,active,waiting,allow_handler,sync_waiting;
	pthread_mutex_t gate;pthread_cond_t condition;
	int disarm_result;
};
static struct model m;
static unsigned int cases;
struct irq_desc *irq_to_desc(unsigned int irq) { assert(irq==194);return m.absent ? NULL : &m.desc; }
static int deliver(void)
{
	int rc;
	assert(m.registered && m.handler);assert(!pthread_mutex_lock(&m.gate));++m.active;
	assert(!pthread_mutex_unlock(&m.gate));rc=m.handler(194,m.context);
	assert(!pthread_mutex_lock(&m.gate));--m.active;assert(!pthread_cond_broadcast(&m.condition));
	assert(!pthread_mutex_unlock(&m.gate));return rc;
}
int request_irq(unsigned int irq,irq_handler_t handler,unsigned long flags,const char *name,void *context)
{
	assert(irq==194 && flags==IRQF_NO_THREAD && !strcmp(name,"owner-aproc-irq0"));
	assert(!owner_test_spin_depth && owner_test_control_depth==1);++m.requests;
	if(m.request_fail) return -EBUSY;
	assert(!m.registered);m.registered=1;m.handler=handler;m.context=context;
	m.desc.depth=m.noauto ? 1 : 0;m.desc.irq_data.disabled=!!m.noauto;
	if(m.early) { assert(!m.noauto);assert(deliver()==IRQ_HANDLED); }
	return 0;
}
void synchronize_irq(unsigned int irq)
{
	assert(irq==194 && !owner_test_spin_depth && owner_test_control_depth==1);
	assert(m.registered && m.desc.depth>=1);++m.syncs;
	assert(!pthread_mutex_lock(&m.gate));m.sync_waiting=1;
	assert(!pthread_cond_broadcast(&m.condition));
	while(m.active) assert(!pthread_cond_wait(&m.condition,&m.gate));
	assert(!pthread_mutex_unlock(&m.gate));
}
void free_irq(unsigned int irq,void *context)
{
	assert(irq==194 && context==m.context && !owner_test_spin_depth && owner_test_control_depth==1);
	assert(m.registered && !m.active && m.desc.depth==1);++m.frees;
	m.registered=0;m.handler=NULL;m.context=NULL;
}
void disable_irq_nosync(unsigned int irq)
{
	unsigned long flags;
	assert(irq==194 && owner_test_spin_depth==1 && m.registered);
	raw_spin_lock_irqsave(&m.desc.lock,flags);
	assert(m.desc.depth==0);++m.desc.depth;m.desc.irq_data.disabled=1;++m.disables;
	raw_spin_unlock_irqrestore(&m.desc.lock,flags);
}
void enable_irq(unsigned int irq)
{
	unsigned long flags;
	assert(irq==194 && !owner_test_spin_depth && owner_test_control_depth==1 && m.registered);
	raw_spin_lock_irqsave(&m.desc.lock,flags);
	assert(m.desc.depth==1);--m.desc.depth;m.desc.irq_data.disabled=0;++m.enables;
	raw_spin_unlock_irqrestore(&m.desc.lock,flags);
	if(m.deliver_enable) assert(deliver()==IRQ_HANDLED);
}
static int read_reg(void *context,unsigned int offset,unsigned int *value)
{
	assert(context==&m && owner_test_spin_depth==1);
	if(offset==0x8908) { ++m.release_calls;*value=m.run;return m.release_calls==m.release_fail ? -1 : 0; }
	assert(offset==0x8800 || offset==0x8804 || offset==0x8808);
	++m.capture_calls;if(m.capture_calls==m.capture_fail) return -1;
	*value=offset==0x8800 ? m.header : offset==0x8804 ? m.arg1 : m.arg2;return 0;
}
static int write_reg(void *context,unsigned int offset,unsigned int value)
{
	assert(context==&m && owner_test_spin_depth==1);
	if(offset==0x8908) { ++m.release_calls;m.run=value;return m.release_calls==m.release_fail ? -1 : 0; }
	assert(offset==0x81b8 && value==0x80);++m.acks;++m.capture_calls;
	return m.early_ack_fail || m.capture_calls==m.capture_fail ? -1 : 0;
}
static int drain(void *context)
{
	assert(context==&m && !owner_test_spin_depth && owner_test_control_depth==1);
	assert(m.registered && m.desc.depth==1 && !m.active);++m.drains;
	return m.drains==m.drain_fail || m.run!=2 ? -1 : 0;
}
static void setup(void)
{
	struct owner_aproc_register_io io={&m,read_reg,write_reg};
	struct owner_aproc_irq_board board={&m,drain};
	memset(&m,0,sizeof(m));spin_lock_init(&m.desc.lock);
	assert(!pthread_mutex_init(&m.gate,NULL));assert(!pthread_cond_init(&m.condition,NULL));
	m.desc.irq_data.chip=&m.chip;m.run=2;m.header=0x108;m.arg1=m.arg2=1;
	assert(!owner_aproc_irq_init(&m.adapter,&io,&board));
}
static void teardown(void)
{
	m.run=2;m.drain_fail=0;
	assert(!owner_aproc_irq_detach(&m.adapter) && !m.registered && !m.active);
	assert(!pthread_mutex_destroy(&m.adapter.control.native));assert(!pthread_mutex_destroy(&m.adapter.lock.native));
	assert(!pthread_mutex_destroy(&m.desc.lock.native));assert(!pthread_mutex_destroy(&m.gate));
	assert(!pthread_cond_destroy(&m.condition));
}
static struct owner_aproc_irq_status status(void)
{
	struct owner_aproc_irq_status s;assert(!owner_aproc_irq_status(&m.adapter,&s));return s;
}
static void boot(unsigned int epoch)
{
	assert(!owner_aproc_irq_attach(&m.adapter));assert(!owner_aproc_irq_arm(&m.adapter,epoch));
	assert(!owner_aproc_irq_start(&m.adapter,epoch));
}
static void untouched_next(int rc)
{
	struct owner_aproc_boot_event e={1,2,3,4},saved=e;
	assert(owner_aproc_irq_next(&m.adapter,&e)==rc && !memcmp(&e,&saved,sizeof(e)));
}
static void bus_lock(struct irq_data *d) { (void)d;assert(0); }
static void *pending_handler(void *unused)
{
	(void)unused;assert(!pthread_mutex_lock(&m.gate));++m.active;m.waiting=1;
	assert(!pthread_cond_broadcast(&m.condition));
	while(!m.allow_handler) assert(!pthread_cond_wait(&m.condition,&m.gate));
	assert(!pthread_mutex_unlock(&m.gate));assert(m.handler(194,m.context)==IRQ_HANDLED);
	assert(!pthread_mutex_lock(&m.gate));--m.active;assert(!pthread_cond_broadcast(&m.condition));
	assert(!pthread_mutex_unlock(&m.gate));return NULL;
}
static void *stop_thread(void *unused)
{
	(void)unused;m.disarm_result=owner_aproc_irq_disarm(&m.adapter);return NULL;
}
int main(void)
{
	unsigned int noauto,early,i,at,n;struct owner_aproc_irq_status s;
	struct owner_aproc_boot_event e;pthread_t handler_thread,control_thread;
	for(noauto=0;noauto<2;++noauto) for(early=0;early<2;++early) {
		if(noauto && early) continue;
		setup();m.noauto=noauto;m.early=early;m.deliver_enable=1;boot(7);s=status();
		assert(s.registered && !s.mask_held && s.delivery_open && s.queued==1 && !s.faults);
		assert(s.early_irqs==early && m.disables==!noauto && m.enables==1 && m.desc.depth==0);
		assert(owner_aproc_irq_next(&m.adapter,&e)==1 && e.epoch==7 && e.header==0x108 && e.argument2==1);
		untouched_next(0);m.run=2;assert(!owner_aproc_irq_disarm(&m.adapter));
		n=m.disables;assert(!owner_aproc_irq_disarm(&m.adapter) && m.disables==n);
		assert(!owner_aproc_irq_detach(&m.adapter) && m.frees==1);
		assert(!owner_aproc_irq_detach(&m.adapter) && m.frees==1);teardown();++cases;
	}
	setup();m.request_fail=1;
	assert(owner_aproc_irq_attach(&m.adapter)==-EBUSY && m.requests==1 && !m.disables && !m.frees);
	s=status();assert(!s.registered && s.faults==OWNER_IRQ_REQUEST_FAILED && s.last_error==-EBUSY);
	teardown();++cases;
	setup();m.early=m.early_ack_fail=1;
	assert(owner_aproc_irq_attach(&m.adapter)==-EIO && m.frees==1 && m.disables==1 && !m.registered);
	assert(status().faults==OWNER_IRQ_EARLY_ACK_FAILED);teardown();++cases;
	for(i=0;i<4;++i) {
		setup();if(i==0)m.absent=1;else if(i==1)m.desc.irq_data.chip=NULL;
		else if(i==2)m.chip.irq_bus_lock=bus_lock;else m.chip.irq_bus_sync_unlock=bus_lock;
		assert(owner_aproc_irq_attach(&m.adapter)==(i<2 ? -ENODEV : -EOPNOTSUPP));
		assert(!m.requests && !m.disables && !m.frees);teardown();++cases;
	}
	for(at=1;at<=4;++at) {
		setup();m.deliver_enable=1;m.capture_fail=at;
		assert(!owner_aproc_irq_attach(&m.adapter));assert(!owner_aproc_irq_arm(&m.adapter,7));
		assert(owner_aproc_irq_start(&m.adapter,7)==-EIO);s=status();
		assert(s.mask_held && !s.delivery_open && s.faults==OWNER_EVENTS_CAPTURE_FAILED && !s.queued);
		assert(m.disables==2 && m.enables==1 && m.desc.depth==1 && m.acks==1);
		untouched_next(-EIO);m.run=2;n=m.disables;
		assert(!owner_aproc_irq_disarm(&m.adapter) && m.disables==n);teardown();++cases;
	}
	for(at=1;at<=3;++at) {
		setup();m.release_fail=at;
		assert(!owner_aproc_irq_attach(&m.adapter));assert(!owner_aproc_irq_arm(&m.adapter,7));
		assert(owner_aproc_irq_start(&m.adapter,7)==-EIO && !m.enables && m.desc.depth==1);
		assert(status().faults==OWNER_EVENTS_RELEASE_FAILED);teardown();++cases;
	}
	for(at=1;at<=4;++at) {
		setup();m.drain_fail=at;assert(!owner_aproc_irq_attach(&m.adapter));
		if(at==1) assert(owner_aproc_irq_arm(&m.adapter,7)==-EIO && !m.release_calls);
		else {
			assert(!owner_aproc_irq_arm(&m.adapter,7));
			if(at==2) assert(owner_aproc_irq_start(&m.adapter,7)==-EIO && !m.release_calls);
			else {
				assert(!owner_aproc_irq_start(&m.adapter,7));m.run=2;
				if(at==3) assert(owner_aproc_irq_disarm(&m.adapter)==-EIO);
				else {assert(!owner_aproc_irq_disarm(&m.adapter));assert(owner_aproc_irq_detach(&m.adapter)==-EIO && !m.registered && m.frees==1);}
			}
		}
		assert(status().faults&OWNER_IRQ_DRAIN_FAILED);teardown();++cases;
	}
	setup();boot(7);
	for(i=0;i<9;++i) assert(deliver()==IRQ_HANDLED);
	s=status();assert(s.faults==OWNER_EVENTS_OVERFLOW && !s.queued && s.mask_held && m.disables==2);
	untouched_next(-EIO);n=m.disables;assert(deliver()==IRQ_HANDLED && m.disables==n);
	m.run=2;assert(!owner_aproc_irq_disarm(&m.adapter));
	assert(!owner_aproc_irq_arm(&m.adapter,8) && !status().faults);assert(!owner_aproc_irq_start(&m.adapter,8));
	assert(deliver()==IRQ_HANDLED && owner_aproc_irq_next(&m.adapter,&e)==1 && e.epoch==8);teardown();++cases;
	/* An already-dispatched old handler waits while disarm closes delivery.
	 * synchronize must wait for it with no queue lock held, then drain runs. */
	for(i=0;i<32;++i) {
		setup();boot(7);m.run=2;m.sync_waiting=0;
		assert(!pthread_create(&handler_thread,NULL,pending_handler,NULL));
		assert(!pthread_mutex_lock(&m.gate));while(!m.waiting) assert(!pthread_cond_wait(&m.condition,&m.gate));
		assert(!pthread_mutex_unlock(&m.gate));
		assert(!pthread_create(&control_thread,NULL,stop_thread,NULL));
		assert(!pthread_mutex_lock(&m.gate));while(!m.sync_waiting) assert(!pthread_cond_wait(&m.condition,&m.gate));
		m.allow_handler=1;assert(!pthread_cond_broadcast(&m.condition));assert(!pthread_mutex_unlock(&m.gate));
		assert(!pthread_join(handler_thread,NULL));assert(!pthread_join(control_thread,NULL));
		assert(!m.disarm_result && !status().queued && !status().delivery_open && m.disables==2 && m.acks==1);
		assert(status().early_irqs==1);teardown();++cases;
	}
	/* Repeated lifecycle preserves epochs and never accumulates disable depth. */
	setup();assert(!owner_aproc_irq_attach(&m.adapter));
	for(i=1;i<=128;++i) {
		m.run=2;assert(!owner_aproc_irq_arm(&m.adapter,i));assert(!owner_aproc_irq_start(&m.adapter,i));
		assert(deliver()==IRQ_HANDLED && owner_aproc_irq_next(&m.adapter,&e)==1 && e.epoch==i);
		m.run=2;assert(!owner_aproc_irq_disarm(&m.adapter));
		assert(owner_aproc_irq_arm(&m.adapter,i)==-EINVAL && m.desc.depth==1);++cases;
	}
	assert(m.disables==m.enables+1);teardown();
	setup();untouched_next(-ENODEV);
	assert(owner_aproc_irq_arm(&m.adapter,1)==-ENODEV && owner_aproc_irq_start(&m.adapter,1)==-ENODEV);
	assert(!owner_aproc_irq_attach(&m.adapter));assert(owner_aproc_irq_attach(&m.adapter)==-EBUSY && m.requests==1);
	assert(owner_aproc_irq_start(&m.adapter,1)==-EINVAL);untouched_next(-EAGAIN);
	assert(!owner_aproc_irq_arm(&m.adapter,1));n=m.drains;
	assert(owner_aproc_irq_arm(&m.adapter,2)==-EINVAL && owner_aproc_irq_start(&m.adapter,2)==-EINVAL && m.drains==n);
	assert(owner_aproc_irq_arm(&m.adapter,0)==-EINVAL && owner_aproc_irq_start(&m.adapter,0)==-EINVAL);
	assert(owner_aproc_irq_init(NULL,NULL,NULL)==-EINVAL && owner_aproc_irq_attach(NULL)==-EINVAL);
	assert(owner_aproc_irq_next(&m.adapter,NULL)==-EINVAL && owner_aproc_irq_status(&m.adapter,NULL)==-EINVAL);
	assert(owner_aproc_irq_detach(NULL)==-EINVAL && owner_aproc_irq_disarm(NULL)==-EINVAL);
	teardown();++cases;
	printf("PASS: %u Linux IRQ adapter cases; request/early delivery, depth balance, capture/release/drain faults, synchronized concurrent teardown\n",cases);
	return 0;
}
