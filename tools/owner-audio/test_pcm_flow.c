/* Offline integration model: a processor consumes only published banks. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "pcm_flow.h"

struct fixture {
	unsigned char arena[OWNER_PCM_BUFFER_BYTES+128];
	struct owner_pcm_flow flow;
	struct owner_pcm_io io;
	unsigned int consumer, queue[2], queued, submitted;
	unsigned int reads, syncs, mailbox_reads, writes, waits, barriers, calls;
	unsigned int busy_reads, cancel_wait, read_fail, read_fail_at, sync_fail;
	unsigned int sync_mask, command_step, barrier_seen, command_bank;
	unsigned int mailbox_fail_at, write_fail_at, barrier_fail_at, wait_fail_at;
	unsigned int fail_after_effect;
	int backend_error;
};
static struct fixture f;
static unsigned char input[3072], expected[OWNER_PCM_BUFFER_BYTES+128];
static unsigned char active[6144];
static unsigned int assertions_calls;
static unsigned int fault_scenarios;

static unsigned int value(unsigned int frame, unsigned int channel)
{
	return (frame*(channel ? 37u : 73u)+(channel ? 54321u : 12345u))&65535u;
}
static void fill_input(unsigned int frame, unsigned int frames)
{
	unsigned int i, c;
	for (i=0;i<frames;++i)
		for (c=0;c<2;++c) {
			unsigned int v=value(frame+i,c);
			input[4*i+2*c]=(unsigned char)v;
			input[4*i+2*c+1]=(unsigned char)(v>>8);
		}
}
static int read_shared(void *ctx, unsigned int word, unsigned int *result)
{
	struct fixture *p=ctx;
	++p->calls;
	assert(word==0x7f0+p->flow.mixer);
	++p->reads;
	if (p->read_fail || p->reads==p->read_fail_at)return -1;
	*result=p->consumer;
	return 0;
}
static int sync_pcm(void *ctx, unsigned int offset, unsigned int bytes)
{
	struct fixture *p=ctx;
	unsigned int channel=offset/9216, bank=(offset%9216)/3072, i;
	++p->calls;
	assert(channel<2 && bank==p->flow.bank && bank!=p->consumer);
	assert(offset%3072==0 && bytes==3072 && p->flow.pending);
	/* Every sample must already be present before either channel is synced. */
	for(i=0;i<768;++i) {
		unsigned int v=value(p->submitted*768+i,channel);
		const unsigned char *s=p->arena+64+offset+i*4;
		assert(s[0]==0 && s[1]==0 && s[2]==(v&255) && s[3]==(v>>8));
	}
	++p->syncs;
	if (p->sync_fail && p->syncs==p->sync_fail)return -1;
	p->sync_mask|=1u<<channel;
	return 0;
}
static int read_mailbox(void *ctx, unsigned int offset, unsigned int *out)
{
	struct fixture *p=ctx;
	++p->calls;
	assert(offset==0x920);
	++p->mailbox_reads;
	/* Supplying a plausible idle value on error must not authorize writes. */
	*out=0;
	if (p->mailbox_reads==p->mailbox_fail_at)return p->backend_error;
	if (p->busy_reads) { --p->busy_reads;*out=1; }
	return 0;
}
static int write_mailbox(void *ctx, unsigned int offset, unsigned int v)
{
	struct fixture *p=ctx;
	int rc;
	++p->calls;
	++p->writes;
	rc=p->writes==p->write_fail_at ? p->backend_error : 0;
	if(rc && !p->fail_after_effect)return rc;
	switch(p->command_step++) {
	case 0: assert(offset==0x880 && v==((0xa+p->flow.mixer)<<8|6));break;
	case 1: assert(offset==0x884 && v==2);break;
	case 2: assert(offset==0x888 && v==p->flow.bank);p->command_bank=v;break;
	case 3:
		assert(offset==0x920 && v==1 && p->barrier_seen && p->sync_mask==3);
		assert(p->queued<2 && p->command_bank!=p->consumer);
		p->queue[p->queued++]=p->command_bank;
		++p->submitted;
		break;
	default: assert(0);
	}
	return rc;
}
static int barrier(void *ctx)
{
	struct fixture *p=ctx;
	++p->calls;++p->barriers;
	assert((p->command_step==3 || p->command_step==4) && p->sync_mask==3);
	if(p->barriers==p->barrier_fail_at)return p->backend_error;
	if(p->command_step==3)p->barrier_seen=1;
	else p->command_step=p->barrier_seen=p->sync_mask=0;
	return 0;
}
static int wait_once(void *ctx)
{
	struct fixture *p=ctx;
	++p->calls;++p->waits;
	if(p->waits==p->wait_fail_at)return p->backend_error;
	return p->waits==p->cancel_wait;
}
static void setup(unsigned int mixer, unsigned int bank)
{
	memset(&f,0,sizeof(f));memset(f.arena,0xa5,sizeof(f.arena));
	f.backend_error=-71;
	assert(owner_pcm_flow_init(&f.flow,mixer,bank)==0);
	f.consumer=(bank+2)%3;
	f.io.context=&f;f.io.read_shared=read_shared;f.io.sync_pcm=sync_pcm;
	f.io.mailbox.context=&f;f.io.mailbox.read=read_mailbox;
	f.io.mailbox.write=write_mailbox;f.io.mailbox.barrier=barrier;
	f.io.mailbox.wait=wait_once;
}
static void advance(void)
{
	assert(f.queued);
	f.consumer=f.queue[0];f.queue[0]=f.queue[1];--f.queued;
}
static struct owner_pcm_flow_result push(unsigned int bytes, unsigned int polls)
{
	struct owner_pcm_flow_result r;
	unsigned int offset=f.consumer*3072;
	if(f.consumer<3) {
		memcpy(active,f.arena+64+offset,3072);
		memcpy(active+3072,f.arena+64+9216+offset,3072);
	}
	r=owner_pcm_flow_push(&f.flow,f.arena+64,18432,input,bytes,&f.io,polls);
	if(f.consumer<3) {
		assert(!memcmp(active,f.arena+64+offset,3072));
		assert(!memcmp(active+3072,f.arena+64+9216+offset,3072));
	}
	++assertions_calls;
	return r;
}

static void streaming(unsigned int mixer,unsigned int first,unsigned int chunk)
{
	unsigned int consumed=0,total=97*768+123,iterations=0;
	setup(mixer,first);memcpy(expected,f.arena,sizeof(expected));
	while(consumed<total) {
		struct owner_pcm_flow_result r;
		unsigned int count=total-consumed,i,c;
		if(count>chunk)count=chunk;
		fill_input(consumed,count);r=push(count*4,3);
		assert(r.status==OWNER_FLOW_OK || r.status==OWNER_FLOW_AGAIN);
		assert(r.accepted_bytes<=count*4 && !(r.accepted_bytes&3));
		for(i=0;i<r.accepted_bytes/4;++i)
			for(c=0;c<2;++c) {
				unsigned int at=((first*768+consumed+i)%2304)*4+c*9216+64;
				unsigned int v=value(consumed+i,c);
				expected[at]=expected[at+1]=0;
				expected[at+2]=(unsigned char)v;expected[at+3]=(unsigned char)(v>>8);
			}
		consumed+=r.accepted_bytes/4;
		assert(!memcmp(f.arena,expected,sizeof(expected)));
		if(r.status==OWNER_FLOW_AGAIN || (iterations%5==0 && f.queued))advance();
		assert(++iterations<total*2);
	}
	assert(f.submitted==97 && f.flow.frames==123 && !f.flow.pending);
	assert(push(0,3).status==0 && f.submitted==97);
}

static void checked_faults(void)
{
	unsigned int target, sign, effect, stage, j;
	/* Exercise full input, finishing a partial bank, and retrying a pending bank.
	 * A trigger that took effect on error is deliberately visible to the model;
	 * software must still keep its bank/accepted count and refuse all retries. */
	for(target=0;target<6;++target)for(sign=0;sign<2;++sign)
	for(effect=0;effect<2;++effect)for(stage=0;stage<3;++stage) {
		struct owner_pcm_flow saved;
		struct owner_pcm_flow_result r;
		unsigned int accepted=3072, before;
		int expected_status;
		setup(2,1);fill_input(0,768);
		if(stage==1) {
			assert(push(68,3).status==0);
			fill_input(17,751);accepted=3004;
		} else if(stage==2) {
			f.busy_reads=1;r=push(3072,1);
			assert(r.status==OWNER_FLOW_AGAIN && r.accepted_bytes==3072);
			fill_input(768,768);accepted=0;
		}
		f.backend_error=sign ? 71 : -71;f.fail_after_effect=effect;
		if(target<3)f.write_fail_at=target+1;
		else if(target==3)f.barrier_fail_at=1;
		else if(target==4)f.write_fail_at=4;
		else f.barrier_fail_at=2;
		before=f.calls;r=push(stage==1 ? 3004 : 3072,3);
		expected_status=target<4 ? OWNER_FLOW_MAILBOX_FAULT : OWNER_FLOW_SUBMISSION_UNCERTAIN;
		assert(r.status==expected_status && r.accepted_bytes==accepted);
		assert(f.calls==before+(stage==2 ? 5 : 6)+target);
		assert(f.flow.bank==1 && f.flow.pending && f.flow.frames==768);
		assert(f.flow.fault==(target<4 ? OWNER_PCM_MAILBOX_FAULT : OWNER_PCM_SUBMISSION_UNCERTAIN));
		assert(f.submitted==(target==5 || (target==4 && effect)));
		saved=f.flow;memcpy(expected,f.arena,sizeof(expected));before=f.calls;
		f.write_fail_at=f.barrier_fail_at=0;
		for(j=0;j<3;++j) {
			r=push(j ? 3072 : 0,3);
			assert(r.status==expected_status && !r.accepted_bytes);
			assert(f.calls==before && !memcmp(&saved,&f.flow,sizeof(saved)));
			assert(!memcmp(expected,f.arena,sizeof(expected)));
		}
		++fault_scenarios;
	}
	/* Read and wait errors happen before any mailbox write and remain retryable. */
	for(target=0;target<3;++target)for(sign=0;sign<2;++sign) {
		struct owner_pcm_flow_result r;
		setup(1,1);fill_input(0,768);f.backend_error=sign ? 91 : -91;
		if(target==0)f.mailbox_fail_at=1;
		else {f.busy_reads=2;f.wait_fail_at=target;}
		r=push(3072,3);
		assert(r.status==(target && sign ? OWNER_FLOW_CANCELLED : OWNER_FLOW_IO_ERROR));
		assert(r.accepted_bytes==3072 && !f.flow.fault && f.flow.pending && !f.writes);
		assert(!f.barriers && !f.submitted);
		memcpy(expected,f.arena,sizeof(expected));
		f.mailbox_fail_at=f.wait_fail_at=f.busy_reads=0;
		r=push(0,3);
		assert(r.status==0 && !r.accepted_bytes && f.submitted==1);
		assert(f.flow.bank==2 && !f.flow.frames && !f.flow.pending && !f.flow.fault);
		assert(!memcmp(expected,f.arena,sizeof(expected)));
		++fault_scenarios;
	}
}

int main(void)
{
	unsigned int mixer,bank,k,chunks[]={1,17,48,256,768};
	struct owner_pcm_flow_result r;
	for(mixer=0;mixer<3;++mixer)
		for(bank=0;bank<3;++bank)
			for(k=0;k<5;++k)streaming(mixer,bank,chunks[k]);
	checked_faults();
	/* Full-bank busy timeout retains the data and consumes input only once. */
	setup(0,1);fill_input(0,768);f.busy_reads=2;
	r=push(3072,2);assert(r.status==OWNER_FLOW_AGAIN && r.accepted_bytes==3072);
	assert(f.flow.pending && f.flow.frames==768 && f.flow.bank==1 && !f.submitted);
	memcpy(expected,f.arena,sizeof(expected));r=push(0,2);
	assert(r.status==0 && !r.accepted_bytes && f.submitted==1 && f.flow.bank==2);
	assert(!memcmp(expected,f.arena,sizeof(expected)));
	/* A retry may publish the previous bank and accept NEW input in one call. */
	setup(0,1);fill_input(0,768);f.busy_reads=1;
	r=push(3072,1);assert(r.status==OWNER_FLOW_AGAIN && r.accepted_bytes==3072);
	fill_input(768,768);r=push(3072,3);
	assert(r.status==0 && r.accepted_bytes==3072 && f.submitted==2);
	assert(f.flow.bank==0 && !f.flow.frames && !f.flow.pending);
	/* Cancellation and either cache-sync failure preserve a retryable bank. */
	for(k=0;k<3;++k) {
		setup(1,1);fill_input(0,768);
		if(k==0){f.busy_reads=2;f.cancel_wait=1;}else f.sync_fail=k;
		r=push(3072,3);
		assert(r.status==(k==0 ? OWNER_FLOW_CANCELLED : OWNER_FLOW_IO_ERROR));
		assert(r.accepted_bytes==3072 && f.flow.pending && !f.writes);
		f.busy_reads=f.cancel_wait=f.sync_fail=0;
		r=push(0,3);assert(r.status==0 && !r.accepted_bytes && f.submitted==1);
	}
	/* Fresh-read failure never turns an uninitialized result into a free bank. */
	setup(2,1);fill_input(0,768);f.read_fail=1;memcpy(expected,f.arena,sizeof(expected));
	r=push(3072,3);assert(r.status==OWNER_FLOW_IO_ERROR && !r.accepted_bytes);
	assert(!memcmp(expected,f.arena,sizeof(expected)) && !f.writes && !f.syncs);
	/* Failure after staging but before publication retains a full pending bank. */
	setup(0,1);fill_input(0,768);f.read_fail_at=2;
	r=push(3072,3);assert(r.status==OWNER_FLOW_IO_ERROR && r.accepted_bytes==3072);
	assert(f.flow.pending && !f.writes && !f.syncs);
	f.read_fail_at=0;r=push(0,3);assert(r.status==0 && !r.accepted_bytes && f.submitted==1);
	/* A partial bank cannot be silently reused when the consumer reaches it. */
	setup(0,1);fill_input(0,17);assert(push(68,3).status==0);
	f.consumer=1;fill_input(17,1);memcpy(expected,f.arena,sizeof(expected));
	r=push(4,3);assert(r.status==OWNER_FLOW_PROTOCOL_ERROR && !r.accepted_bytes && f.flow.fault);
	assert(!memcmp(expected,f.arena,sizeof(expected)) && !f.writes);
	k=f.reads;r=push(0,3);assert(r.status==OWNER_FLOW_PROTOCOL_ERROR && f.reads==k);
	setup(0,1);f.consumer=UINT_MAX;r=push(4,3);
	assert(r.status==OWNER_FLOW_PROTOCOL_ERROR && !r.accepted_bytes && !f.writes);
	/* Invalid requests/callbacks cause no progress or IO. */
	setup(0,1);memcpy(expected,f.arena,sizeof(expected));
	assert(push(3,3).status==OWNER_FLOW_INVALID);
	assert(push(3076,3).status==OWNER_FLOW_INVALID);
	assert(push(4,0).status==OWNER_FLOW_INVALID);
	assert(push(4,202).status==OWNER_FLOW_INVALID);
	r=owner_pcm_flow_push(&f.flow,f.arena+64,18431,input,4,&f.io,3);
	assert(r.status==OWNER_FLOW_INVALID && !r.accepted_bytes);
	r=owner_pcm_flow_push(&f.flow,f.arena+64,18432,f.arena+64,4,&f.io,3);
	assert(r.status==OWNER_FLOW_INVALID && !r.accepted_bytes);
	r=owner_pcm_flow_push((void *)(f.arena+64),f.arena+64,18432,input,4,&f.io,3);
	assert(r.status==OWNER_FLOW_INVALID && !r.accepted_bytes);
	r=owner_pcm_flow_push(&f.flow,f.arena+64,18432,input,4,(void *)(f.arena+64),3);
	assert(r.status==OWNER_FLOW_INVALID && !r.accepted_bytes);
	f.io.mailbox.write=NULL;assert(push(4,3).status==OWNER_FLOW_INVALID);
	assert(!f.reads && !f.syncs && !f.writes && !f.flow.frames);
	assert(!memcmp(expected,f.arena,sizeof(expected)));
	printf("PASS: %u flow calls, 45 streaming scenarios, %u checked-failure scenarios; protected consumer bank, partial input, safe retries and latched uncertain submission\n",assertions_calls,fault_scenarios);
	return 0;
}
