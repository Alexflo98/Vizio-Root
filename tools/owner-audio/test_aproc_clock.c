#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_clock.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define CONTROL 0xd0c0u
#define COUNTER 0xd0ccu
#define START 0x8000u
#define FLAGS 0xc0000000u
static unsigned int control, counter, busy_reads, calls, fail_at, corrupt_at, corrupt_mask;
static unsigned int writes, waits, polls, counter_reads, started, checks;
static unsigned int written[8], delayed[OWNER_APROC_CLOCK_MAX_POLLS+1];
static char operations[4096];
static int token, ignore_start;
static struct owner_aproc_clock_sample result, before;

static int operation(char type)
{ assert(calls<sizeof(operations));operations[calls++]=type;return calls==fail_at; }
static int read_io(void *ctx,unsigned int offset,unsigned int *value)
{
	int fail;
	assert(ctx==&token && (offset==CONTROL || offset==COUNTER));fail=operation('r');
	if(offset==COUNTER){++counter_reads;*value=counter;}
	else {
		if(started && (control&START)) {
			++polls;
			if(busy_reads)--busy_reads;else control&=~START;
		}
		*value=control;
	}
	if(calls==corrupt_at)*value^=corrupt_mask;
	return fail;
}
static int write_io(void *ctx,unsigned int offset,unsigned int value)
{
	int fail;
	assert(ctx==&token && offset==CONTROL && writes<8);fail=operation('w');
	written[writes++]=value;control=ignore_start ? value&~START : value;
	if(value&START)started=1;
	return fail; /* Model a failed write that may already have taken effect. */
}
static int delay_io(void *ctx,unsigned int us)
{
	assert(ctx==&token && (us==1 || us==10) && waits<OWNER_APROC_CLOCK_MAX_POLLS+1);
	delayed[waits++]=us;return operation('d');
}
static const struct owner_aproc_register_io io={&token,read_io,write_io};
static void reset(unsigned int initial,unsigned int count,unsigned int pending)
{
	control=initial;counter=count;busy_reads=pending;
	calls=fail_at=corrupt_at=corrupt_mask=writes=waits=polls=counter_reads=started=0;ignore_start=0;
	memset(operations,0,sizeof(operations));memset(written,0,sizeof(written));
	memset(&result,0xa5,sizeof(result));before=result;
}
static int measure(unsigned int source,unsigned int budget)
{ return owner_aproc_measure_audio_clock(&io,delay_io,source,budget,&result); }
static void unchanged(int rc,int expected)
{ assert(rc==expected && !memcmp(&result,&before,sizeof(result)));++checks; }
static void success(unsigned int source,unsigned int initial,unsigned int count,unsigned int pending)
{
	unsigned int v=initial,i;
	unsigned long long khz=((unsigned long long)count*24000u)>>11;
	reset(initial,count,pending);assert(!measure(source,pending+1));
	assert(result.source==source && result.counter==count && result.khz==khz && result.hz==khz*1000);
	assert(result.polls==pending+1 && writes==5 && waits==pending+1 && counter_reads==1);
	assert(written[0]==(v&=~0x7f00u));assert(written[1]==(v&=~3u));
	assert(written[2]==(v&=~0x70000u));v=(v&~0x7f00u)|(source<<8);
	assert(written[3]==v && written[4]==(v|START) && control==v);
	for(i=0;i<pending;++i)assert(delayed[i]==1);
	assert(delayed[pending]==10);++checks;
}
int main(void)
{
	unsigned int source,i,j,n,readbacks[64],nr;
	static const unsigned int counts[]={0,1,11560,12583,178956,178957,366503};
	for(source=3;source<=5;source+=2) {
		for(i=0;i<32;++i) {
			if(i<30)success(source,(1u<<i)&~START,12583,i%4+1);
			success(source,~(1u<<i)&~(START|FLAGS),11560,i%4+1);
		}
		for(i=0;i<sizeof(counts)/sizeof(counts[0]);++i)success(source,0x2bcdef03u&~START,counts[i],1);
		success(source,0,12583,OWNER_APROC_CLOCK_MAX_POLLS-1);
		reset(0x2bc00000,12583,2);assert(!measure(source,3));n=calls;
		/* Every IO and delay boundary can fail, including a write with effect. */
		for(i=1;i<=n;++i) {
			char kind=operations[i-1];
			reset(0x2bc00000,12583,2);fail_at=i;
			unchanged(measure(source,3),kind=='d'?OWNER_CLOCK_CANCELLED:OWNER_CLOCK_IO);
			assert(calls==i);
			reset(0x2bc00000,12583,2);assert(!measure(source,3));
		}
		/* Failure/reset fields are checked at every control read, including
		 * initial reads and reads on both sides of publishing the count. */
		reset(0,12583,1);assert(!measure(source,2));n=calls;nr=0;
		for(i=1;i<=n;++i)if(operations[i-1]=='r' && i!=n-1)readbacks[nr++]=i;
		for(i=0;i<nr;++i)for(j=1;j<=3;++j) {
			reset(0,12583,1);corrupt_at=readbacks[i];corrupt_mask=j<<30;
			unchanged(measure(source,2),j&2?OWNER_CLOCK_FAILED:OWNER_CLOCK_RESET_SET);
			assert(calls==readbacks[i]);
		}
		for(j=1;j<=3;++j) {
			reset((j<<30)|START,12583,1);
			unchanged(measure(source,2),j&2?OWNER_CLOCK_FAILED:OWNER_CLOCK_RESET_SET);
			assert(calls==1 && !writes && !waits && !counter_reads);
		}
		/* Drift at every setup readback, before start, during completion and
		 * around the counter read. Initial-state reads may legitimately differ. */
		reset(0,12583,1);assert(!measure(source,2));n=calls;nr=0;
		for(i=1;i<=n;++i)
			if(operations[i-1]=='r' && (i==3 || i==6 || i==9 || i>=12) && i!=n-1)readbacks[nr++]=i;
		for(i=0;i<nr;++i) {
			reset(0,12583,1);corrupt_at=readbacks[i];corrupt_mask=1u<<16;
			unchanged(measure(source,2),OWNER_CLOCK_MISMATCH);
		}
		for(i=1;i<=3;++i) {
			unsigned int budget=i==3?OWNER_APROC_CLOCK_MAX_POLLS:i;
			reset(0,12583,budget);unchanged(measure(source,budget),OWNER_CLOCK_TIMEOUT);
			assert(writes==5 && polls==budget && waits==budget-1 && !counter_reads);
		}
		reset(START,12583,0);unchanged(measure(source,1),OWNER_CLOCK_BUSY);
		assert(calls==1 && !writes && !waits);
		reset(0,~0u,1);unchanged(measure(source,2),OWNER_CLOCK_RANGE);assert(counter_reads==1);
		/* Busy reappears after the settling delay or after reading the count. */
		reset(0,12583,1);assert(!measure(source,2));n=calls;
		for(j=0;j<2;++j) {
			reset(0,12583,1);corrupt_at=n-j*2;corrupt_mask=START;
			unchanged(measure(source,2),OWNER_CLOCK_BUSY);
		}
		reset(0,12583,0);unchanged(measure(source,2),OWNER_CLOCK_UNOBSERVED);
		assert(writes==5 && !waits && !counter_reads);
		reset(0,12583,1);ignore_start=1;
		unchanged(measure(source,2),OWNER_CLOCK_UNOBSERVED);
		assert(writes==5 && !waits && !counter_reads);
	}
	for(i=0;i<8;++i) {
		struct owner_aproc_register_io bad=io;
		reset(0,12583,0);
		if(i==2)bad.read=NULL;if(i==3)bad.write=NULL;
		unchanged(owner_aproc_measure_audio_clock(i==0?NULL:&bad,i==1?NULL:delay_io,
			i==4?4:3,i==5?0:i==6?OWNER_APROC_CLOCK_MAX_POLLS+1:1,i==7?NULL:&result),OWNER_CLOCK_INVALID);
		assert(!calls);
	}
	printf("PASS: %u bounded audio clock measurement cases\n",checks);
	return 0;
}
