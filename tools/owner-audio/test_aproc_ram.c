#define OWNER_APROC_RAM_TEST 1
#include "tests/ram_platform.h"
#include "kernel/owner_aproc_ram.h"
#include "kernel/aproc_ram_owner.inc"
#include <stdio.h>

static struct device_node consumer, pool;
static struct device device;
static unsigned char size_be[4], align_be[4], range_be[8], handle_be[4], empty;
static int irq_off, interrupt_context, fail_request, fail_map, invalid_map;
static int live_resource, live_map, requests, maps, unmaps, releases, guards;
static unsigned int pfn_calls, ram_page, stop_error, checks;
static unsigned long mapped = 0xd8000000u;
static int identity;
static unsigned int accesses;
static int access_error;
static int inspect_mapping(const struct owner_aproc_ram_view *live, void *ctx)
{
	assert(ctx==&identity && ram_lock_depth==1 && live_resource && live_map);
	assert(live->cpu==(void *)mapped && live->physical==0x6e000000u && live->bytes==OWNER_APROC_RAM_BYTES);
	++accesses;return access_error;
}
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static int access_entered,release_attempted,allow_exit,release_done;
static struct owner_aproc_ram_view concurrent_view;
static int paused_access(const struct owner_aproc_ram_view *view,void *ctx)
{
	assert(!inspect_mapping(view,ctx));
	assert(!pthread_mutex_lock(&gate));access_entered=1;assert(!pthread_cond_broadcast(&changed));
	while(!allow_exit)assert(!pthread_cond_wait(&changed,&gate));
	assert(live_resource && live_map && !release_done);
	assert(!pthread_mutex_unlock(&gate));return -EIO;
}
static void *hold_access(void *unused)
{
	(void)unused;
	assert(owner_aproc_ram_access(&device,&identity,&concurrent_view,paused_access,&identity)==-EIO);
	return NULL;
}

static int in_interrupt(void) { return interrupt_context; }
static int irqs_disabled(void) { return irq_off; }
static const void *of_get_property(const struct device_node *n,const char *name,int *length)
{
	unsigned int i;
	for (i=0;i<n->count;++i) if (!strcmp(name,n->props[i].name)) {
		if (length) *length=n->props[i].length;
		return n->props[i].value;
	}
	if (length) *length=-1;
	return NULL;
}
static const void *of_get_flat_dt_prop(unsigned long n,const char *name,int *length)
{ return of_get_property((struct device_node *)n,name,length); }
static int of_device_is_available(struct device_node *n) { return n->available; }
static struct device_node *of_parse_phandle(struct device_node *n,const char *name,int index)
{
	assert(n==device.of_node && !strcmp(name,"memory-region") && index==0);
	if (device.region) __sync_add_and_fetch(&device.region->refs,1);
	return device.region;
}
static void of_node_put(struct device_node *n) { assert(__sync_sub_and_fetch(&n->refs,1)>=0); }
static struct reserved_mem *__find_rmem(struct device_node *n)
{
	unsigned int i;
	for (i=0;i<reserved_mem_count;++i) if (reserved_mem[i].phandle==n->phandle) return &reserved_mem[i];
	return NULL;
}
static int pfn_valid(unsigned long pfn) { ++pfn_calls;return pfn==ram_page; }
static void *request_mem_region_exclusive(phys_addr_t base,phys_addr_t size,const char *name)
{
	assert(ram_lock_depth==1 && !irq_off && base==0x6e000000u && size==OWNER_APROC_RAM_BYTES);
	assert(!strcmp(name,"owner-aproc-ram"));++requests;
	if (fail_request) return NULL;
	assert(!live_resource);live_resource=1;return &live_resource;
}
static void release_mem_region(phys_addr_t base,phys_addr_t size)
{
	assert(ram_lock_depth==1 && live_resource && !live_map);
	assert(base==0x6e000000u && size==OWNER_APROC_RAM_BYTES);
	live_resource=0;++releases;
}
static void *ioremap_wc(phys_addr_t base,phys_addr_t size)
{
	assert(ram_lock_depth==1 && live_resource && !live_map);
	assert(base==0x6e000000u && size==OWNER_APROC_RAM_BYTES);++maps;
	if (fail_map) return NULL;
	live_map=1;return (void *)(invalid_map ? mapped+1 : mapped);
}
static void iounmap(void *ptr)
{
	assert(ram_lock_depth==1 && live_resource && live_map);
	assert((unsigned long)ptr==(invalid_map ? mapped+1 : mapped));
	live_map=0;++unmaps;
}
static struct device *get_device(struct device *d)
{ assert(ram_lock_depth==1);__sync_add_and_fetch(&d->refs,1);return d; }
static void put_device(struct device *d)
{ assert(!ram_lock_depth);assert(__sync_sub_and_fetch(&d->refs,1)>=1); }
static int stopped(void *ctx)
{
	assert(ctx==&identity && ram_lock_depth==1 && live_resource && live_map);
	++guards;return (int)stop_error;
}
static void *wait_release(void *unused)
{
	(void)unused;
	assert(!pthread_mutex_lock(&gate));release_attempted=1;assert(!pthread_cond_broadcast(&changed));assert(!pthread_mutex_unlock(&gate));
	assert(!owner_aproc_ram_release(&device,&identity,&concurrent_view,stopped,&identity));
	assert(!pthread_mutex_lock(&gate));release_done=1;assert(!pthread_mutex_unlock(&gate));return NULL;
}
static void be(unsigned char *p,unsigned int x)
{ p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x; }
static void reset(void)
{
	assert(!live_resource && !live_map && !ram_lock_depth);
	memset(&consumer,0,sizeof(consumer));memset(&pool,0,sizeof(pool));
	memset(reserved_mem,0,sizeof(reserved_mem));memset(owner_aproc_ram_claims,0,sizeof(owner_aproc_ram_claims));
	memset(&device,0,sizeof(device));device.of_node=&consumer;device.region=&pool;device.refs=1;
	pool.available=consumer.available=1;pool.phandle=4;
	be(size_be,OWNER_APROC_RAM_BYTES);be(align_be,OWNER_APROC_RAM_ALIGNMENT);
	be(range_be,0x1000000);be(range_be+4,0x7f000000);be(handle_be,4);
	pool.props[0]=(struct property){"compatible",OWNER_APROC_RAM_COMPAT,sizeof(OWNER_APROC_RAM_COMPAT)};
	pool.props[1]=(struct property){"no-map",&empty,0};
	pool.props[2]=(struct property){"size",size_be,4};
	pool.props[3]=(struct property){"alignment",align_be,4};
	pool.props[4]=(struct property){"alloc-ranges",range_be,8};pool.count=5;
	consumer.props[0]=(struct property){"compatible","owner,mg186-aproc",sizeof("owner,mg186-aproc")};
	consumer.props[1]=(struct property){"memory-region",handle_be,4};consumer.count=2;
	reserved_mem[0]=(struct reserved_mem){"owner-aproc-dma",(unsigned long)&pool,4,NULL,0x6e000000u,OWNER_APROC_RAM_BYTES,NULL};
	reserved_mem_count=1;reserved_regions[0]=(struct memblock_region){0x6d000000u,0x4000000};reserved_count=1;
	irq_off=interrupt_context=fail_request=fail_map=invalid_map=0;
	requests=maps=unmaps=releases=guards=0;pfn_calls=ram_page=stop_error=0;owner_aproc_ram_generation=0;mapped=0xd8000000;
	accesses=0;access_error=0;
	assert(owner_aproc_ram_setup(&reserved_mem[0])==0);
	assert(pfn_calls==OWNER_APROC_RAM_BYTES/PAGE_SIZE && !reserved_mem[0].ops->device_init && !reserved_mem[0].ops->device_release);
	pfn_calls=0;
}
static void rejected(int expected)
{
	struct owner_aproc_ram_view v,old;
	memset(&v,0xa5,sizeof(v));old=v;
	assert(owner_aproc_ram_claim(&device,&identity,&v)==expected);
	assert(!memcmp(&v,&old,sizeof(v)) && !live_resource && !live_map && !pool.refs && device.refs==1);
	++checks;
}
static void close_view(struct owner_aproc_ram_view *v)
{
	assert(owner_aproc_ram_release(&device,&identity,v,stopped,&identity)==0);
	assert(!live_resource && !live_map && !reserved_mem[0].priv && !pool.refs && device.refs==1);
}
struct concurrent { int rc;struct owner_aproc_ram_view view; };
static void *race_claim(void *context)
{
	struct concurrent *c=context;c->rc=owner_aproc_ram_claim(&device,&identity,&c->view);return NULL;
}

int main(void)
{
	struct owner_aproc_ram_view v,old,bad;
	unsigned int i,winner;
	struct concurrent c[32];pthread_t threads[32];
	reset();assert(owner_aproc_ram_claim(&device,&identity,&v)==0);
	assert(v.cpu==(void *)mapped && v.physical==0x6e000000u && v.bytes==OWNER_APROC_RAM_BYTES && v.generation==1);
	assert(pfn_calls==OWNER_APROC_RAM_BYTES/PAGE_SIZE && device.refs==2 && !pool.refs && requests==1 && maps==1);
	assert(owner_aproc_ram_claim(&device,&identity,&bad)==-EBUSY && requests==1);
	stop_error=(unsigned int)-EAGAIN;
	assert(owner_aproc_ram_release(&device,&identity,&v,stopped,&identity)==-EAGAIN);
	assert(live_map && live_resource && device.refs==2 && !unmaps && !releases);
	stop_error=0;old=v;close_view(&v);++checks;
	assert(owner_aproc_ram_release(&device,&identity,&old,stopped,&identity)==-ENOENT);++checks;
	assert(owner_aproc_ram_claim(&device,&identity,&v)==0 && v.generation==2);
	assert(owner_aproc_ram_release(&device,&identity,&old,stopped,&identity)==-ESTALE && guards==2);++checks;
	assert(owner_aproc_ram_access(&device,&identity,&old,inspect_mapping,&identity)==-ESTALE && !accesses);++checks;
	assert(!owner_aproc_ram_access(&device,&identity,&v,inspect_mapping,&identity) && accesses==1);++checks;
	access_error=-ECANCELED;
	assert(owner_aproc_ram_access(&device,&identity,&v,inspect_mapping,&identity)==-ECANCELED && accesses==2);
	assert(live_map && live_resource && device.refs==2);access_error=0;++checks;
	close_view(&v);
	assert(owner_aproc_ram_access(&device,&identity,&v,inspect_mapping,&identity)==-ENOENT && accesses==2);++checks;
	for (i=0;i<26;++i) {
		reset();
		switch(i) {
		case 0:device.of_node=NULL;break;
		case 1:consumer.available=0;break;
		case 2:consumer.props[0].length--;break;
		case 3:consumer.props[1].length=8;break;
		case 4:device.dma_mem=&identity;break;
		case 5:device.region=NULL;break;
		case 6:pool.available=0;break;
		case 7:pool.phandle=9;break;
		case 8:reserved_mem[0].ops=NULL;break;
		case 9:reserved_mem[0].priv=&identity;break;
		case 10:pool.props[0].value="shared-dma-pool";pool.props[0].length=sizeof("shared-dma-pool");break;
		case 11:pool.props[1].length=1;break;
		case 12:pool.props[1].name="reusable";break;
		case 13:pool.props[5]=(struct property){"reg",&empty,0};pool.count=6;break;
		case 14:pool.props[2].length=8;break;
		case 15:be(size_be,0x1048000);break;
		case 16:be(align_be,4096);break;
		case 17:be(range_be,0);break;
		case 18:reserved_mem[0].base=0x6e001000;break;
		case 19:reserved_mem[0].base=0x7f000000;break;
		case 20:reserved_mem[0].size=0;break;
		case 21:reserved_regions[0].size=0x2000000;break; /* overlap only */
		case 22:reserved_count=0;break;
		case 23:ram_page=0x6e000u;break;
		case 24:ram_page=0x6f234u;break;
		case 25:ram_page=0x6ffffu;break;
		}
		rejected(i==5 ? -ENODEV : i==9 ? -EBUSY : -EINVAL);
		assert(!requests && !maps);
	}
	reset();irq_off=1;rejected(-EWOULDBLOCK);
	reset();interrupt_context=1;rejected(-EWOULDBLOCK);
	reset();fail_request=1;rejected(-EBUSY);assert(requests==1 && !maps && !releases);
	reset();fail_map=1;rejected(-ENOMEM);assert(maps==1 && releases==1 && !unmaps);
	reset();invalid_map=1;rejected(-ERANGE);assert(maps==1 && releases==1 && unmaps==1);
	reset();mapped=0xff000000u;rejected(-ERANGE);assert(unmaps==1 && releases==1);
	reset();owner_aproc_ram_generation=~0u;rejected(-EOVERFLOW);assert(!requests);
	reset();assert(owner_aproc_ram_claim(&device,&identity,&v)==0);
	for(i=0;i<6;++i) {
		bad=v;
		if(i==0)bad.cpu=(void *)(mapped+4096);
		if(i==1)bad.physical+=4096;
		if(i==2)bad.bytes-=4096;
		if(i==3)bad.generation++;
		if(i==4)reserved_mem[0].priv=NULL;
		if(i==5)reserved_mem[0].ops=NULL;
		assert(owner_aproc_ram_release(&device,&identity,&bad,stopped,&identity)==-ESTALE);
		assert(owner_aproc_ram_access(&device,&identity,&bad,inspect_mapping,&identity)==-ESTALE && !accesses);++checks;
		assert(!guards && !unmaps && live_map && live_resource && device.refs==2);
		reserved_mem[0].priv=&owner_aproc_ram_claims[0];reserved_mem[0].ops=&owner_aproc_ram_ops;++checks;
	}
	assert(owner_aproc_ram_release(&device,&old,&v,stopped,&identity)==-ENOENT);++checks;
	assert(owner_aproc_ram_release(&device,&identity,&v,NULL,&identity)==-EINVAL);++checks;
	irq_off=1;assert(owner_aproc_ram_release(&device,&identity,&v,stopped,&identity)==-EWOULDBLOCK);irq_off=0;++checks;
	close_view(&v);
	reset();memset(c,0,sizeof(c));winner=32;
	for(i=0;i<32;++i)assert(!pthread_create(&threads[i],NULL,race_claim,&c[i]));
	for(i=0;i<32;++i) {
		assert(!pthread_join(threads[i],NULL));
		if(!c[i].rc) { assert(winner==32);winner=i; } else assert(c[i].rc==-EBUSY);
		++checks;
	}
	assert(winner<32 && requests==1 && maps==1 && !pool.refs && device.refs==2);
	close_view(&c[winner].view);
	reset();assert(!owner_aproc_ram_claim(&device,&identity,&concurrent_view));
	assert(!pthread_create(&threads[0],NULL,hold_access,NULL));
	assert(!pthread_mutex_lock(&gate));while(!access_entered)assert(!pthread_cond_wait(&changed,&gate));assert(!pthread_mutex_unlock(&gate));
	assert(!pthread_create(&threads[1],NULL,wait_release,NULL));
	assert(!pthread_mutex_lock(&gate));while(!release_attempted)assert(!pthread_cond_wait(&changed,&gate));
	assert(!release_done && !guards && live_map && live_resource);allow_exit=1;assert(!pthread_cond_broadcast(&changed));assert(!pthread_mutex_unlock(&gate));
	assert(!pthread_join(threads[0],NULL));assert(!pthread_join(threads[1],NULL));
	assert(release_done && !live_map && !live_resource && accesses==1 && guards==1 && device.refs==1);++checks;
	printf("PASS: %u owner RAM ownership/lifetime cases\n",checks);
	return 0;
}
