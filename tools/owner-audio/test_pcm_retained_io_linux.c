/* Real backend with synthetic retained-access/IO services; no hardware claim. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define OWNER_PCM_RETAINED_IO_TEST 1
#include "pcm_retained_io_linux.h"
#include "pcm_retained_io_linux.c"

#define RAW OWNER_APROC_RETAINED_RAM_MIN_BYTES
#define COVER ((RAW+4095u)&~4095u)
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
static union { unsigned long align; unsigned char bytes[COVER+128]; } pool;
static unsigned char expected[COVER+128];
static union { unsigned long align; unsigned char bytes[OWNER_PCM_BUFFER_BYTES+8]; } scratch;
static unsigned char scratch_before[sizeof(scratch.bytes)];
static struct device dev={1},other_dev={2};
static int owner,other_owner;
static struct owner_pcm_retained_io_binding binding;
static struct owner_aproc_retained_ram_view claimed;
static pthread_mutex_t claim_mutex=PTHREAD_MUTEX_INITIALIZER;
static unsigned int lock_depth,atomic_context,irq_off,access_calls,guards,writes,reads;
static unsigned int live_change,callback_context,drop_write,corrupt_read,fail_guard;
static unsigned int offset_expected,physical_expected,mixer_expected;
static unsigned int trace_count,cases;
static int access_error,guard_error;
static char trace[1540];

static void record(char c)
{
	assert(lock_depth==1 && trace_count<COUNT(trace));trace[trace_count++]=c;
}
int in_interrupt(void) { return (int)atomic_context; }
int irqs_disabled(void) { return (int)irq_off; }

/* Models only the real access API's context, immutable-view and mutex lifetime.
 * It does NOT execute DT/memblock/resource/WC-map/generation allocation code. */
int owner_aproc_retained_ram_access(struct device *device,const void *identity,
	const struct owner_aproc_retained_ram_view *view,
	int (*callback)(const struct owner_aproc_retained_ram_view *,void *),void *ctx)
{
	struct owner_aproc_retained_ram_view live;
	int rc;
	++access_calls;
	assert(!lock_depth && !atomic_context && !irq_off);
	assert(!pthread_mutex_lock(&claim_mutex));lock_depth=1;
	if(access_error)rc=access_error;
	else if(device!=&dev || identity!=&owner || view->cpu!=claimed.cpu ||
		view->physical!=claimed.physical || view->bytes!=claimed.bytes ||
		view->generation!=claimed.generation)rc=-ESTALE;
	else {
		live=claimed;
		/* Deliberate defensive-boundary injections, not normal access behavior. */
		if(live_change==1)live.cpu=(unsigned char *)live.cpu+4;
		if(live_change==2)live.physical+=4;
		if(live_change==3)live.bytes-=4;
		if(live_change==4)++live.generation;
		if(callback_context==1)atomic_context=1;
		if(callback_context==2)irq_off=1;
		rc=callback(live_change==5 ? NULL : &live,ctx);
		atomic_context=irq_off=0;
	}
	lock_depth=0;assert(!pthread_mutex_unlock(&claim_mutex));
	return rc;
}
static int verify(void *ctx,unsigned int mixer,unsigned int bank,unsigned int plane,
	unsigned int physical,unsigned int bytes)
{
	assert(ctx==&owner && mixer==mixer_expected);
	assert(bank==(offset_expected%OWNER_PCM_PLANE_BYTES)/OWNER_PCM_BANK_BYTES);
	assert(plane==offset_expected/OWNER_PCM_PLANE_BYTES && bytes==3072);
	assert(physical==physical_expected && !atomic_context && !irq_off);
	assert(pthread_mutex_trylock(&claim_mutex)==EBUSY);
	record('G');++guards;
	return guards==fail_guard ? guard_error : 0;
}
static unsigned int le32(const unsigned char *p)
{
	return (unsigned int)p[0]|(unsigned int)p[1]<<8|
		(unsigned int)p[2]<<16|(unsigned int)p[3]<<24;
}
void owner_test_pcm_write(unsigned int value,void *address)
{
	unsigned char *p=address;
	unsigned int at=physical_expected-claimed.physical+writes*4;
	assert(guards==1 && !reads && p==(unsigned char *)claimed.cpu+at);
	assert(value==le32((const unsigned char *)binding.scratch+offset_expected+writes*4));
	record('W');++writes;
	if(writes!=drop_write) {p[0]=(unsigned char)value;p[1]=(unsigned char)(value>>8);
		p[2]=(unsigned char)(value>>16);p[3]=(unsigned char)(value>>24);}
}
unsigned int owner_test_pcm_read(const void *address)
{
	const unsigned char *p=address;
	unsigned int at=physical_expected-claimed.physical+reads*4,v;
	assert(guards==1 && writes==768 && p==(const unsigned char *)claimed.cpu+at);
	assert(trace[769]=='B');record('R');++reads;v=le32(p);
	return reads==corrupt_read ? v^0x100u : v;
}
void owner_test_pcm_wmb(void)
{
	assert(writes==768 && !reads && guards==1);record('B');
}
void owner_test_pcm_rmb(void)
{
	assert(writes==768 && reads==768 && guards==1);record('A');
}
static void setup(unsigned int mixer,unsigned int offset,unsigned int unaligned)
{
	unsigned int i;
	memset(pool.bytes,0xa5,sizeof(pool.bytes));
	for(i=0;i<sizeof(scratch.bytes);++i)scratch.bytes[i]=(unsigned char)(i*73u+(i>>8)*19u);
	memset(&binding,0,sizeof(binding));
	claimed.cpu=pool.bytes+64;claimed.physical=0x20000000;claimed.bytes=RAW;claimed.generation=7;
	binding.dev=&dev;binding.owner=&owner;binding.view=claimed;
	binding.geometry.component_physical=claimed.physical+0x41000;
	binding.geometry.relative_offset=0x6000+mixer*OWNER_PCM_BUFFER_BYTES;
	binding.geometry.banks=3;binding.geometry.bank_bytes=3072;binding.geometry.planes=2;
	binding.mixer=mixer;binding.scratch=scratch.bytes+unaligned;
	binding.scratch_bytes=OWNER_PCM_BUFFER_BYTES;binding.guard.context=&owner;binding.guard.verify=verify;
	offset_expected=offset;mixer_expected=mixer;
	physical_expected=binding.geometry.component_physical+binding.geometry.relative_offset+offset;
	access_calls=guards=writes=reads=trace_count=0;
	atomic_context=irq_off=live_change=callback_context=drop_write=corrupt_read=fail_guard=0;
	access_error=0;guard_error=-73;
	assert(!lock_depth);
}
static int invoke(const struct owner_pcm_retained_io_binding *b,unsigned int offset,
	unsigned int bytes,int modifies)
{
	struct owner_aproc_retained_ram_view saved=claimed;
	unsigned int i,at=64+physical_expected-claimed.physical;
	int rc;
	memcpy(expected,pool.bytes,sizeof(expected));
	memcpy(scratch_before,scratch.bytes,sizeof(scratch_before));
	if(modifies)for(i=0;i<3072;i+=4)
		if(i/4+1!=drop_write)memcpy(expected+at+i,(const unsigned char *)binding.scratch+offset_expected+i,4);
	rc=owner_pcm_retained_sync_linux(b,offset,bytes);++cases;
	assert(!memcmp(expected,pool.bytes,sizeof(expected)));
	assert(!memcmp(scratch_before,scratch.bytes,sizeof(scratch_before)));
	assert(!memcmp(&saved,&claimed,sizeof(saved)) && !lock_depth);
	return rc;
}
static void completed(void)
{
	unsigned int i;
	assert(access_calls==1 && guards==2 && writes==768 && reads==768 && trace_count==1540);
	assert(trace[0]=='G' && trace[769]=='B' && trace[1538]=='A' && trace[1539]=='G');
	for(i=1;i<=768;++i)assert(trace[i]=='W');
	for(i=770;i<1538;++i)assert(trace[i]=='R');
}
int main(void)
{
	unsigned int mixer,slot,k,sign;
	/* All three mixers, both planes and every bank; includes unaligned sources. */
	for(mixer=0;mixer<3;++mixer)for(slot=0;slot<6;++slot) {
		setup(mixer,slot*3072,(mixer+slot)%4);
		assert(invoke(&binding,slot*3072,3072,1)==0);completed();
	}
	/* Whole PCM window at both raw-extent boundaries; padding/canaries untouched. */
	for(k=0;k<2;++k) {
		setup(0,k ? 15360 : 0,1);
		binding.geometry.component_physical=claimed.physical;
		binding.geometry.relative_offset=k ? RAW-OWNER_PCM_BUFFER_BYTES : 0;
		physical_expected=claimed.physical+binding.geometry.relative_offset+offset_expected;
		assert(invoke(&binding,offset_expected,3072,1)==0);completed();
	}
	/* Invalid inputs refuse before retained access; no pool/scratch changes. */
	for(k=0;k<35;++k) {
		const struct owner_pcm_retained_io_binding *at=&binding;
		unsigned int off=0,bytes=3072;int rc=-EINVAL;
		setup(0,0,1);
		switch(k) {
		case 0:at=NULL;break;case 1:at=(void *)(ULONG_MAX-3);break;
		case 2:binding.dev=NULL;break;case 3:binding.owner=NULL;break;
		case 4:binding.guard.verify=NULL;break;case 5:binding.mixer=3;break;
		case 6:binding.scratch=NULL;break;case 7:binding.scratch=(void *)(ULONG_MAX-3);break;
		case 8:--binding.scratch_bytes;break;case 9:++binding.scratch_bytes;break;
		case 10:binding.view.cpu=NULL;break;case 11:binding.view.cpu=(void *)(ULONG_MAX-3);break;
		case 12:binding.view.cpu=(unsigned char *)claimed.cpu+1;break;
		case 13:++binding.view.physical;break;case 14:++binding.view.bytes;break;
		case 15:binding.view.bytes=0;break;case 16:binding.view.physical=UINT_MAX-3;break;
		case 17:binding.view.generation=0;break;case 18:binding.geometry.banks=2;break;
		case 19:binding.geometry.bank_bytes=3076;break;case 20:binding.geometry.planes=1;break;
		case 21:++binding.geometry.component_physical;break;
		case 22:++binding.geometry.relative_offset;break;
		case 23:binding.geometry.component_physical=UINT_MAX-3;binding.geometry.relative_offset=4;rc=-ERANGE;break;
		case 24:binding.geometry.component_physical=UINT_MAX-3;binding.geometry.relative_offset=0;rc=-ERANGE;break;
		case 25:binding.geometry.component_physical=claimed.physical-4;binding.geometry.relative_offset=0;rc=-ERANGE;break;
		case 26:binding.geometry.component_physical=claimed.physical+RAW-OWNER_PCM_BUFFER_BYTES+4;binding.geometry.relative_offset=0;rc=-ERANGE;break;
		case 27:off=1;break;case 28:off=18432;break;case 29:off=UINT_MAX;break;
		case 30:bytes=0;break;case 31:bytes=3071;break;case 32:bytes=3076;break;
		case 33:atomic_context=1;rc=-EWOULDBLOCK;break;
		case 34:irq_off=1;rc=-EWOULDBLOCK;break;
		}
		assert(invoke(at,off,bytes,0)==rc);
		assert(!access_calls && !trace_count && !writes && !reads);
	}
	for(k=0;k<3;++k) {
		const struct owner_pcm_retained_io_binding *at=&binding;
		setup(0,0,0);
		if(k==0)binding.scratch=(unsigned char *)claimed.cpu+RAW-4;
		if(k==1){memcpy(pool.bytes+128,&binding,sizeof(binding));at=(void *)(pool.bytes+128);}
		if(k==2){memcpy(scratch.bytes,&binding,sizeof(binding));at=(void *)scratch.bytes;}
		assert(invoke(at,0,3072,0)==-EINVAL && !access_calls && !trace_count);
	}
	/* Real service contract modeled: stale owner/view refuses without callback. */
	for(k=0;k<7;++k) {
		setup(0,0,1);
		if(k==0)binding.dev=&other_dev;if(k==1)binding.owner=&other_owner;
		if(k==2)++binding.view.generation;if(k==3)binding.view.cpu=(unsigned char *)claimed.cpu+4;
		if(k==4)binding.view.physical+=4;if(k==5)binding.view.bytes+=4;
		if(k==6)access_error=-ESTALE;
		assert(invoke(&binding,0,3072,0)==-ESTALE);
		assert(access_calls==1 && !trace_count);
	}
	/* Defensive callback revalidation, including context loss after admission. */
	for(k=1;k<=7;++k) {
		setup(0,0,3);
		if(k<=5)live_change=k;else callback_context=k-5;
		assert(invoke(&binding,0,3072,0)==(k<=5 ? -ESTALE : -EWOULDBLOCK));
		assert(access_calls==1 && !trace_count);
	}
	for(k=1;k<=2;++k)for(sign=0;sign<2;++sign) {
		setup(1,12288,1);fail_guard=k;guard_error=sign ? 73 : -73;
		assert(invoke(&binding,12288,3072,k==2)==guard_error);
		if(k==2)completed();else assert(access_calls==1 && guards==1 && trace_count==1 && !writes && !reads);
	}
	/* Full readback/final guard occur after early/middle/late corruption. */
	for(k=0;k<3;++k)for(sign=0;sign<2;++sign) {
		static const unsigned int word[]={1,384,768};
		setup(2,6144,2);
		if(sign)drop_write=word[k];else corrupt_read=word[k];
		assert(invoke(&binding,6144,3072,1)==-EIO);completed();
	}
	setup(0,9216,3);drop_write=384;fail_guard=2;guard_error=-73;
	assert(invoke(&binding,9216,3072,1)==-EIO);completed();
	printf("PASS: %u retained-PCM cases; exact plane IO/order, unaligned scratch, raw bounds, retained claim and failure contents\n",cases);
	return 0;
}
