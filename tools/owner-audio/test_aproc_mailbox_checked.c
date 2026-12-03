/* Offline callback/failure model; no mapping, device or target execution. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aproc_mailbox_checked.h"

static unsigned int cases, checks;
#define CHECK(x) do { ++checks; if (!(x)) { \
	fprintf(stderr,"FAIL line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
struct event { unsigned int kind, offset, value; };
struct fixture {
	struct event events[410];
	unsigned int calls, reads, writes, waits, barriers;
	unsigned int busy_reads, extra, fail_call, effect_on_error;
	unsigned int command, argument, value, trigger, effect_mask;
	int failure;
};
static struct fixture f;
static struct owner_aproc_checked_io io;

static int event(unsigned int kind, unsigned int offset, unsigned int value)
{
	CHECK(f.calls < sizeof(f.events)/sizeof(f.events[0]));
	f.events[f.calls].kind=kind; f.events[f.calls].offset=offset;
	f.events[f.calls].value=value;
	return ++f.calls==f.fail_call ? f.failure : 0;
}
static int read_status(void *ctx, unsigned int offset, unsigned int *value)
{
	unsigned int v; int rc;
	CHECK(ctx==&f && offset==OWNER_APROC_BUSY);
	v=(f.reads++ < f.busy_reads) | f.extra;
	rc=event('R',offset,v);
	/* Failed callbacks deliberately supply plausible idle or arbitrary data. */
	*value=rc ? (f.effect_on_error ? UINT_MAX : 0) : v;
	return rc;
}
static int write_word(void *ctx, unsigned int offset, unsigned int value)
{
	unsigned int bit=0, *out=NULL; int rc;
	CHECK(ctx==&f); ++f.writes;
	switch(offset) {
	case OWNER_APROC_COMMAND: out=&f.command;bit=1;break;
	case OWNER_APROC_ARGUMENT: out=&f.argument;bit=2;break;
	case OWNER_APROC_VALUE: out=&f.value;bit=4;break;
	case OWNER_APROC_BUSY: out=&f.trigger;bit=8;break;
	default: CHECK(0);
	}
	rc=event('W',offset,value);
	if (!rc || f.effect_on_error) { *out=value;f.effect_mask|=bit; }
	return rc;
}
static int barrier(void *ctx)
{
	CHECK(ctx==&f); ++f.barriers;
	return event('B',0,0);
}
static int wait_once(void *ctx)
{
	CHECK(ctx==&f); ++f.waits;
	return event('D',0,0);
}
static void setup(void)
{
	memset(&f,0,sizeof(f));
	f.command=f.argument=f.value=f.trigger=0xccccccccu;
	io.context=&f;io.read=read_status;io.write=write_word;
	io.barrier=barrier;io.wait=wait_once;
}
static struct owner_aproc_checked_result queue(unsigned int mixer,
	unsigned int bank,unsigned int polls)
{
	++cases;
	return owner_aproc_queue_bank_checked(&io,mixer,bank,polls);
}
static void prefix(unsigned int idle_at,unsigned int mixer,unsigned int bank)
{
	static const struct event tail[] = {
		{'W',0x880,0}, {'W',0x884,2}, {'W',0x888,0},
		{'B',0,0}, {'W',0x920,1}, {'B',0,0}
	};
	unsigned int i;
	for(i=0;i<f.calls;++i) {
		struct event expected;
		if(i<=idle_at) {
			expected.kind=(i&1) ? 'D' : 'R';
			expected.offset=(i&1) ? 0 : OWNER_APROC_BUSY;
			expected.value=(i&1) ? 0 : f.extra | (i<idle_at);
		} else {
			CHECK(i-idle_at-1<6);
			expected=tail[i-idle_at-1];
			if(i==idle_at+1)expected.value=((0xa+mixer)<<8)|6;
			if(i==idle_at+3)expected.value=bank;
		}
		CHECK(f.events[i].kind==expected.kind);
		CHECK(f.events[i].offset==expected.offset);
		CHECK(f.events[i].value==expected.value);
	}
}
static void no_mutation(struct owner_aproc_checked_result r)
{
	CHECK(!f.writes && !f.barriers && !f.effect_mask);
	CHECK(!r.writes_attempted && !r.writes_completed);
	CHECK(!r.barriers_attempted && !r.barriers_completed);
	CHECK(f.command==0xccccccccu && f.argument==0xccccccccu &&
	      f.value==0xccccccccu && f.trigger==0xccccccccu);
}

int main(void)
{
	struct owner_aproc_checked_result r;
	unsigned int m,b,i,j,k,e;
	/* Every legal payload; busy bit is only bit0, and both barriers are ordered. */
	for(m=0;m<3;++m)for(b=0;b<3;++b) {
		setup();f.extra=0xa5a50000u;r=queue(m,b,1);prefix(0,m,b);
		CHECK(r.status==0 && r.stage==OWNER_APROC_CHECK_COMPLETE && !r.backend_rc);
		CHECK(r.reads==1 && !r.waits && f.calls==7);
		CHECK(r.writes_attempted==15 && r.writes_completed==15);
		CHECK(r.barriers_attempted==3 && r.barriers_completed==3);
		CHECK(f.command==((0xa+m)<<8|6) && f.argument==2 && f.value==b && f.trigger==1);
	}
	/* Boundary polling: no wait after final busy read; final allowed idle works. */
	for(i=1;i<=OWNER_APROC_MAX_POLLS;i+=200) {
		setup();f.busy_reads=i;r=queue(1,2,i);prefix(2*i,1,2);
		CHECK(r.status==OWNER_APROC_CHECKED_BUSY && r.stage==OWNER_APROC_CHECK_READ_BUSY);
		CHECK(r.reads==i && r.waits==i-1 && f.calls==2*i-1 && !r.backend_rc);no_mutation(r);
		setup();f.busy_reads=i-1;r=queue(1,2,i);prefix(2*(i-1),1,2);
		CHECK(r.status==0 && r.reads==i && r.waits==i-1 && f.calls==2*i+5);
	}
	/* Every submission failure stops at that callback, with or without effects. */
	for(i=1;i<=7;++i)for(j=0;j<2;++j)for(e=0;e<2;++e) {
		static const unsigned int stages[]={0,OWNER_APROC_CHECK_READ_BUSY,
			OWNER_APROC_CHECK_COMMAND,OWNER_APROC_CHECK_ARGUMENT,
			OWNER_APROC_CHECK_VALUE,OWNER_APROC_CHECK_PAYLOAD_BARRIER,
			OWNER_APROC_CHECK_TRIGGER,OWNER_APROC_CHECK_TRIGGER_BARRIER};
		static const unsigned int attempted[]={0,0,1,3,7,7,15,15};
		static const unsigned int completed[]={0,0,0,1,3,7,7,15};
		static const unsigned int ba[]={0,0,0,0,0,1,1,3};
		static const unsigned int bc[]={0,0,0,0,0,0,1,1};
		setup();f.fail_call=i;f.failure=j ? 71 : -71;f.effect_on_error=e;
		r=queue(2,0,3);prefix(0,2,0);
		CHECK(f.calls==i && r.backend_rc==f.failure && r.stage==stages[i]);
		CHECK(r.status==(i==1 ? OWNER_APROC_CHECKED_IO_ERROR :
			i<6 ? OWNER_APROC_CHECKED_DIRTY : OWNER_APROC_CHECKED_POSSIBLY_QUEUED));
		CHECK(r.reads==1 && !r.waits);
		CHECK(r.writes_attempted==attempted[i] && r.writes_completed==completed[i]);
		CHECK(r.barriers_attempted==ba[i] && r.barriers_completed==bc[i]);
		CHECK(f.effect_mask==(completed[i] | (e ? attempted[i]^completed[i] : 0)));
		if(i==1)no_mutation(r);
		if(i==6)CHECK(f.trigger==(e ? 1u : 0xccccccccu));
		if(i==7)CHECK(f.trigger==1);
		if(i<6)CHECK(f.trigger==0xccccccccu);
	}
	/* Failure after an actual wait: idle output written on read error is ignored. */
	for(i=2;i<=5;++i)for(j=0;j<2;++j) {
		setup();f.busy_reads=3;f.fail_call=i;f.failure=j ? 9 : -9;
		r=queue(0,1,4);prefix(6,0,1);
		CHECK(f.calls==i && r.backend_rc==f.failure);
		CHECK(r.reads==(i+1)/2 && r.waits==i/2);
		CHECK(r.stage==(i&1 ? OWNER_APROC_CHECK_READ_BUSY : OWNER_APROC_CHECK_WAIT));
		CHECK(r.status==(!(i&1) && j ? OWNER_APROC_CHECKED_CANCELLED : OWNER_APROC_CHECKED_IO_ERROR));
		no_mutation(r);
	}
	/* Invalid configuration never calls an IO callback. */
	for(i=0;i<10;++i) {
		setup();m=b=0;k=1;
		switch(i) {
		case 0:io.read=NULL;break;case 1:io.write=NULL;break;
		case 2:io.barrier=NULL;break;case 3:io.wait=NULL;break;
		case 4:m=3;break;case 5:b=3;break;case 6:m=UINT_MAX;break;
		case 7:k=0;break;case 8:k=OWNER_APROC_MAX_POLLS+1;break;case 9:k=UINT_MAX;break;
		}
		r=queue(m,b,k);
		CHECK(r.status==OWNER_APROC_CHECKED_INVALID && r.stage==OWNER_APROC_CHECK_VALIDATE);
		CHECK(!r.backend_rc && !r.reads && !r.waits && !f.calls);no_mutation(r);
	}
	setup();++cases;r=owner_aproc_queue_bank_checked(NULL,0,0,1);
	CHECK(r.status==OWNER_APROC_CHECKED_INVALID && !f.calls);no_mutation(r);
	printf("PASS: %u checked-mailbox cases, %u checks; fixed payload/order, bounded polls, all callback failures and uncertain effects\n",cases,checks);
	return 0;
}
