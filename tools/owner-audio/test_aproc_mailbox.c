/* Offline protocol tests: all IO callbacks write only the fixture below. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "aproc_mailbox.h"

struct event { unsigned int kind, offset, value; };
struct fixture {
	struct event events[410];
	unsigned int count, reads, waits, writes;
	unsigned int busy_reads, status_extra, cancel_on_wait;
};

static void event(struct fixture *f, unsigned int kind, unsigned int offset,
		  unsigned int value)
{
	assert(f->count < sizeof(f->events)/sizeof(f->events[0]));
	f->events[f->count].kind = kind;
	f->events[f->count].offset = offset;
	f->events[f->count++].value = value;
}
static unsigned int read_status(void *ctx, unsigned int offset)
{
	struct fixture *f = ctx;
	unsigned int status = (f->reads++ < f->busy_reads) | f->status_extra;
	assert(offset == OWNER_APROC_BUSY);
	event(f, 'R', offset, status);
	return status;
}
static void write_word(void *ctx, unsigned int offset, unsigned int value)
{
	struct fixture *f = ctx;
	++f->writes;
	event(f, 'W', offset, value);
}
static void barrier(void *ctx) { event(ctx, 'B', 0, 0); }
static int wait_once(void *ctx)
{
	struct fixture *f = ctx;
	++f->waits;
	event(f, 'D', 0, 0);
	return f->cancel_on_wait && f->waits == f->cancel_on_wait;
}

int main(void)
{
	struct fixture f;
	struct owner_aproc_io io = { &f, read_status, write_word, barrier, wait_once };
	unsigned int mixer, bank, busy, extra, cases = 0;
	for (mixer = 0; mixer < 3; ++mixer)
		for (bank = 0; bank < 3; ++bank)
			for (busy = 0; busy <= 201; ++busy)
				for (extra = 0; extra < 2; ++extra) {
					unsigned int polls[] = {1, 2, 17, 201}, j;
					for (j = 0; j < sizeof(polls)/sizeof(polls[0]); ++j) {
						unsigned int n = polls[j], k;
						int queued = busy < n;
						memset(&f, 0, sizeof(f));
						f.busy_reads = busy;
						f.status_extra = extra ? 0xfffffffeu : 0;
						assert(owner_aproc_queue_bank(&io, mixer, bank, n) ==
							(queued ? OWNER_APROC_QUEUED : OWNER_APROC_STILL_BUSY));
						assert(f.reads == (queued ? busy+1 : n));
						assert(f.waits == (queued ? busy : n-1));
						assert(f.writes == (queued ? 4u : 0u));
						for (k = 0; k < f.waits; ++k) {
							assert(f.events[2*k].kind == 'R');
							assert(f.events[2*k+1].kind == 'D');
						}
						if (queued) {
							struct event expected[] = {
								{'W', 0x880, ((0xa+mixer)<<8)|6},
								{'W', 0x884, 2}, {'W', 0x888, bank},
								{'B', 0, 0}, {'W', 0x920, 1}
							};
							assert(f.count >= 5);
							assert(!memcmp(f.events+f.count-5, expected, sizeof(expected)));
						}
						++cases;
					}
				}
	/* Cancellation at every possible wait must leave all command words alone. */
	for (busy = 1; busy <= 200; ++busy) {
		memset(&f, 0, sizeof(f));f.busy_reads = UINT_MAX;f.cancel_on_wait = busy;
		assert(owner_aproc_queue_bank(&io, 0, 0, 201) == OWNER_APROC_CANCELLED);
		assert(f.reads == busy && f.waits == busy && !f.writes);
		++cases;
	}
	/* Every argument/callback guard runs before any IO. */
	memset(&f, 0, sizeof(f));
	assert(owner_aproc_queue_bank(NULL, 0, 0, 201) == OWNER_APROC_INVALID);
	assert(owner_aproc_queue_bank(&io, 3, 0, 201) == OWNER_APROC_INVALID);
	assert(owner_aproc_queue_bank(&io, 0, 3, 201) == OWNER_APROC_INVALID);
	assert(owner_aproc_queue_bank(&io, UINT_MAX, 0, 201) == OWNER_APROC_INVALID);
	assert(owner_aproc_queue_bank(&io, 0, UINT_MAX, 201) == OWNER_APROC_INVALID);
	assert(owner_aproc_queue_bank(&io, 0, 0, 0) == OWNER_APROC_INVALID);
	assert(owner_aproc_queue_bank(&io, 0, 0, 202) == OWNER_APROC_INVALID);
	assert(owner_aproc_queue_bank(&io, 0, 0, UINT_MAX) == OWNER_APROC_INVALID);
	io.read = NULL;
	assert(owner_aproc_queue_bank(&io, 0, 0, 201) == OWNER_APROC_INVALID);
	io.read = read_status;io.write = NULL;
	assert(owner_aproc_queue_bank(&io, 0, 0, 201) == OWNER_APROC_INVALID);
	io.write = write_word;io.barrier = NULL;
	assert(owner_aproc_queue_bank(&io, 0, 0, 201) == OWNER_APROC_INVALID);
	io.barrier = barrier;io.wait = NULL;
	assert(owner_aproc_queue_bank(&io, 0, 0, 201) == OWNER_APROC_INVALID);
	assert(!f.count);
	cases += 12;
	printf("PASS: %u mailbox cases; payload/trigger order, busy timeout, cancellation, invalid inputs\n", cases);
	return 0;
}
