/* Execute the production genirq/GIC additions with a strict service model. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define OWNER_DRAIN_TEST 1
#define CONFIG_HARDIRQS_SW_RESEND 1
#define EXPORT_SYMBOL_GPL(x)
#define __iomem
#define MAX_GIC_NR 1
#define IRQ_BITMAP_BITS 1024
#define IRQF_SHARED 0x80u
#define IRQF_NO_THREAD 0x10000u
#define IRQS_PENDING 0x200u
#define IRQS_REPLAY 0x40u
#define GIC_DIST_ENABLE_SET 0x100u
#define GIC_DIST_PENDING_SET 0x200u
#define GIC_DIST_PENDING_CLEAR 0x280u
#define GIC_DIST_ACTIVE_SET 0x300u
typedef uint32_t u32;
typedef pthread_mutex_t raw_spinlock_t;
struct irq_data;
struct irq_chip {
	void (*irq_mask)(struct irq_data *);
	void (*irq_bus_lock)(struct irq_data *);
	void (*irq_bus_sync_unlock)(struct irq_data *);
};
struct irq_data {
	unsigned int hwirq, disabled, masked, progress, affinity, wake, percpu;
	void *chip_data, *domain;
	struct irq_chip *chip;
};
struct irqaction { void *dev_id, *next, *thread, *thread_fn;unsigned int flags; };
struct irq_desc {
	struct irq_data irq_data;
	struct irqaction *action;
	void (*handle_irq)(unsigned int, struct irq_desc *);
	unsigned int depth, istate, nested, threads_active;
	raw_spinlock_t lock;
};
struct gic_chip_data { void *domain;unsigned int gic_irqs;unsigned char *base; };
static struct gic_chip_data gic_data[MAX_GIC_NR];
static raw_spinlock_t irq_controller_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t resend_tasklet = PTHREAD_MUTEX_INITIALIZER;
static struct irq_desc desc;
static struct irqaction action;
static struct irq_chip chip;
static unsigned char mmio[4096];
static unsigned int nr_irqs = 1024, irqs_resend[32];
static __thread unsigned int irq_off, lock_depth;
static unsigned int irq_context, absent, callbacks, masks, reads, writes, cases;
static unsigned int repend, activate, reenable, mask_lost;
static int callback_error;
static void *identity = &action;
static void handle_level_irq(unsigned int n, struct irq_desc *d) { (void)n;(void)d; }
static int in_interrupt(void) { return irq_context != 0; }
static int irqs_disabled(void) { return irq_off != 0; }
static struct irq_desc *irq_to_desc(unsigned int irq) { assert(irq==194);return absent?NULL:&desc; }
#define irqd_irq_disabled(d) ((d)->disabled)
#define irqd_irq_masked(d) ((d)->masked)
#define irqd_irq_inprogress(d) ((d)->progress)
#define irqd_is_setaffinity_pending(d) ((d)->affinity)
#define irqd_is_wakeup_armed(d) ((d)->wake)
#define irqd_is_per_cpu(d) ((d)->percpu)
#define irq_settings_is_nested_thread(d) ((d)->nested)
#define atomic_read(p) (*(p))
#define irq_data_get_irq_chip_data(d) ((d)->chip_data)
#define gic_data_dist_base(g) ((g)->base)
#define gic_irq(d) ((d)->hwirq)
static int tasklet_trylock(pthread_mutex_t *m)
{
	int rc;assert(irq_off && lock_depth==1);
	rc=pthread_mutex_trylock(m);assert(rc==0 || rc==EBUSY);return !rc;
}
static void tasklet_unlock(pthread_mutex_t *m) { assert(irq_off && lock_depth==1);assert(!pthread_mutex_unlock(m)); }
static void lock(raw_spinlock_t *m, unsigned long *flags)
{
	*flags=irq_off;irq_off=1;assert(!pthread_mutex_lock(m));++lock_depth;
}
static void unlock(raw_spinlock_t *m, unsigned long flags)
{
	assert(irq_off && lock_depth);--lock_depth;assert(!pthread_mutex_unlock(m));irq_off=(unsigned int)flags;
}
#define raw_spin_lock_irqsave(m,f) lock(m,&(f))
#define raw_spin_unlock_irqrestore(m,f) unlock(m,f)
static void clear_bit(unsigned int bit,unsigned int *map) { map[bit/32]&=~(1u<<(bit%32)); }
static u32 peek(unsigned int offset) { u32 v;memcpy(&v,mmio+offset,4);return v; }
static void poke(unsigned int offset,u32 v) { memcpy(mmio+offset,&v,4); }
static u32 readl(void *at)
{
	uintptr_t off=(unsigned char *)at-mmio;
	assert(irq_off && lock_depth==2 && off<sizeof mmio && !(off&3));++reads;
	return peek((unsigned int)off);
}
static void writel(u32 v,void *at)
{
	unsigned int off=(unsigned int)((unsigned char *)at-mmio), word=(desc.irq_data.hwirq/32)*4;
	assert(irq_off && lock_depth==2 && off==GIC_DIST_PENDING_CLEAR+word);
	assert(v==(1u<<(desc.irq_data.hwirq%32)));++writes;
	poke(GIC_DIST_PENDING_SET+word,(peek(GIC_DIST_PENDING_SET+word)&~v)|(repend?v:0));
	if(activate)poke(GIC_DIST_ACTIVE_SET+word,peek(GIC_DIST_ACTIVE_SET+word)|v);
	if(reenable)poke(GIC_DIST_ENABLE_SET+word,peek(GIC_DIST_ENABLE_SET+word)|v);
}
static void chip_mask(struct irq_data *d)
{
	unsigned int word=(d->hwirq/32)*4;assert(irq_off && lock_depth==1);++masks;
	if(!mask_lost && d->hwirq<1024)poke(GIC_DIST_ENABLE_SET+word,peek(GIC_DIST_ENABLE_SET+word)&~(1u<<(d->hwirq%32)));
}
static void mask_irq(struct irq_desc *d) { d->irq_data.chip->irq_mask(&d->irq_data);d->irq_data.masked=1; }
#include "kernel/resend_owner.inc"
#include "kernel/gic_owner.inc"
static int drain(struct irq_data *d,void *context)
{
	assert(context==identity && d==&desc.irq_data && irq_off && lock_depth==1);
	++callbacks;
	return callback_error?callback_error:owner_gic_drain_pending(d);
}
static void reset(void)
{
	assert(!irq_off && !lock_depth);
	memset(&desc.irq_data,0,sizeof desc.irq_data);memset(&action,0,sizeof action);
	memset(mmio,0,sizeof mmio);memset(irqs_resend,0,sizeof irqs_resend);
	desc.irq_data.hwirq=194;desc.irq_data.disabled=1;desc.irq_data.chip=&chip;
	desc.irq_data.domain=gic_data[0].domain=&gic_data;
	desc.irq_data.chip_data=&gic_data[0];gic_data[0].gic_irqs=1020;gic_data[0].base=mmio;
	chip.irq_mask=chip_mask;chip.irq_bus_lock=chip.irq_bus_sync_unlock=NULL;
	desc.action=&action;action.dev_id=identity;action.flags=IRQF_NO_THREAD;
	desc.handle_irq=handle_level_irq;desc.depth=1;desc.nested=desc.threads_active=0;
	desc.istate=IRQS_PENDING|IRQS_REPLAY;irqs_resend[194/32]=~0u;
	irq_context=absent=callbacks=masks=reads=writes=repend=activate=reenable=mask_lost=0;
	callback_error=0;
}
static int run(void) { ++cases;return owner_irq_drain(194,identity,drain,identity); }
static void rejected(int expected)
{
	unsigned int old=desc.istate;
	assert(run()==expected);assert(desc.istate==old && irqs_resend[194/32]==~0u);
	assert(!callbacks && !masks && !reads && !writes && !lock_depth && !irq_off);
}
static pthread_mutex_t stage_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t stage_cv=PTHREAD_COND_INITIALIZER;
static unsigned int stage;
static void *replay_worker(void *arg)
{
	(void)arg;assert(!pthread_mutex_lock(&resend_tasklet));
	assert(!pthread_mutex_lock(&stage_lock));stage=1;assert(!pthread_cond_broadcast(&stage_cv));
	while(stage!=2)assert(!pthread_cond_wait(&stage_cv,&stage_lock));
	assert(!pthread_mutex_unlock(&stage_lock));
	assert(!pthread_mutex_unlock(&resend_tasklet));return NULL;
}
int main(void)
{
	unsigned int i,hw,pattern;pthread_t thread;
	assert(!pthread_mutex_init(&desc.lock,NULL));
	reset();assert(owner_irq_drain(194,NULL,drain,identity)==-EINVAL);++cases;
	assert(owner_irq_drain(194,identity,NULL,identity)==-EINVAL);++cases;
	assert(owner_irq_drain(1024,identity,drain,identity)==-EINVAL);++cases;
	reset();irq_context=1;rejected(-EINVAL);
	reset();irq_off=1;assert(run()==-EINVAL);irq_off=0;
	reset();absent=1;rejected(-ENODEV);
	reset();desc.action=NULL;rejected(-EINVAL);
	reset();action.dev_id=&chip;rejected(-EINVAL);
	reset();action.next=&chip;rejected(-EINVAL);
	reset();action.thread=&chip;rejected(-EINVAL);
	reset();action.thread_fn=&chip;rejected(-EINVAL);
	reset();action.flags|=IRQF_SHARED;rejected(-EINVAL);
	reset();action.flags=0;rejected(-EINVAL);
	reset();desc.handle_irq=NULL;rejected(-EINVAL);
	reset();desc.irq_data.percpu=1;rejected(-EINVAL);
	reset();desc.nested=1;rejected(-EINVAL);
	reset();desc.irq_data.chip=NULL;rejected(-EINVAL);
	reset();chip.irq_mask=NULL;rejected(-EINVAL);
	reset();chip.irq_bus_lock=chip_mask;rejected(-EINVAL);
	reset();chip.irq_bus_sync_unlock=chip_mask;rejected(-EINVAL);
	for(i=0;i<3;++i)if(i!=1){reset();desc.depth=i;rejected(-EBUSY);}
	reset();desc.irq_data.disabled=0;rejected(-EBUSY);
	reset();desc.irq_data.progress=1;rejected(-EBUSY);
	reset();desc.irq_data.affinity=1;rejected(-EBUSY);
	reset();desc.irq_data.wake=1;rejected(-EBUSY);
	reset();desc.threads_active=1;rejected(-EBUSY);
	for(i=0;i<32;++i)if(!((1u<<i)&(IRQS_PENDING|IRQS_REPLAY))){reset();desc.istate|=1u<<i;rejected(-EBUSY);}
	reset();callback_error=-EIO;assert(run()==-EIO && masks==1 && callbacks==1 && !reads && !writes);
	assert(desc.istate==(IRQS_PENDING|IRQS_REPLAY) && irqs_resend[194/32]==~0u);
	for(hw=32;hw<1020;++hw)for(pattern=0;pattern<4;++pattern){
		u32 values[]={0,0xffffffffu,0xa5a5a5a5u,0x5a5a5a5au},v=values[pattern],bit=1u<<(hw%32),word=hw/32*4;
		reset();desc.irq_data.hwirq=hw;poke(GIC_DIST_ENABLE_SET+word,v|bit);poke(GIC_DIST_PENDING_SET+word,v|bit);
		poke(GIC_DIST_ACTIVE_SET+word,v&~bit);
		assert(!run() && masks==1 && writes==1 && reads==5 && callbacks==1);
		assert(desc.depth==1 && desc.irq_data.masked && desc.irq_data.disabled && !desc.istate);
		assert(irqs_resend[194/32]==(~0u&~(1u<<(194%32))));
		assert(peek(GIC_DIST_ENABLE_SET+word)==(v&~bit));
		assert(peek(GIC_DIST_PENDING_SET+word)==(v&~bit));
		assert(peek(GIC_DIST_ACTIVE_SET+word)==(v&~bit));
	}
	for(i=0;i<11;++i){
		int expected=-ENODEV;reset();
		switch(i){
		case 0:desc.irq_data.chip_data=(void *)(uintptr_t)1;break;
		case 1:desc.irq_data.domain=NULL;break;
		case 2:gic_data[0].domain=NULL;break;
		case 3:gic_data[0].base=NULL;break;
		case 4:desc.irq_data.hwirq=31;expected=-EINVAL;break;
		case 5:desc.irq_data.hwirq=1020;expected=-EINVAL;break;
		case 6:gic_data[0].gic_irqs=194;expected=-EINVAL;break;
		case 7:poke(GIC_DIST_ACTIVE_SET+24,4);expected=-EBUSY;break;
		case 8:repend=1;expected=-EAGAIN;break;
		case 9:activate=1;expected=-EAGAIN;break;
		case 10:reenable=1;expected=-EAGAIN;break;
		}
		assert(run()==expected && desc.istate==(IRQS_PENDING|IRQS_REPLAY) && irqs_resend[194/32]==~0u);
		assert(writes==(i>=8));
	}
	reset();mask_lost=1;poke(GIC_DIST_ENABLE_SET+24,4);assert(run()==-EBUSY && !writes);
	reset();assert(owner_gic_drain_pending(NULL)==-EINVAL);++cases;
	assert(owner_gic_drain_pending(&desc.irq_data)==-EINVAL);++cases;
	for(i=0;i<128;++i){
		reset();stage=0;assert(!pthread_create(&thread,NULL,replay_worker,NULL));
		assert(!pthread_mutex_lock(&stage_lock));
		while(stage!=1)assert(!pthread_cond_wait(&stage_cv,&stage_lock));
		assert(!pthread_mutex_unlock(&stage_lock));
		rejected(-EBUSY);
		assert(!pthread_mutex_lock(&stage_lock));stage=2;assert(!pthread_cond_broadcast(&stage_cv));
		assert(!pthread_mutex_unlock(&stage_lock));assert(!pthread_join(thread,NULL));
		assert(!run() && !desc.istate);
	}
	assert(!lock_depth && !irq_off);assert(!pthread_mutex_destroy(&desc.lock));
	printf("PASS: %u IRQ drain cases, including 128 concurrent replay exclusions\n",cases);
	return 0;
}
