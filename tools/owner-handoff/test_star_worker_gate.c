/* SPDX-License-Identifier: MIT */
/* Local process-list/callback model only; no Linux or driver code executes. */
#include "star_worker_gate.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int checks, cases;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "line %u: %s\n", (unsigned int)__LINE__, #x); exit(1); } } while (0)
enum kind { ENTER=1, NEXT, INSPECT, EXIT, PAUSE };
struct task { unsigned int match, pending; uint32_t state; int refs; };
struct fixture {
    struct task tasks[19];
    unsigned int links[19], count, in_scan, enters, leaves, calls[6];
    unsigned int acquired, released, releases[32], clock_calls;
    unsigned int fail_kind, fail_at, inspect_mode, clock_fail, clock_back, clock_jump;
    unsigned int expiry_kind, expiry_at, release_advance;
    uint64_t now, step, jump_value, deadline;
    unsigned int after_inspect, after_leave, after_exit, after_pause;
};
static unsigned int index_of(struct fixture *f, void *task)
{
    unsigned int i;
    for (i=0;i<19;++i) if (task==&f->tasks[i]) return i;
    CHECK(0); return 0;
}
static int fault(struct fixture *f,unsigned int kind)
{
    ++f->calls[kind];
    if (f->expiry_kind==kind && f->expiry_at==f->calls[kind]) f->now=f->deadline;
    return f->fail_kind==kind && f->fail_at==f->calls[kind];
}
static int enter(void *ctx)
{
    struct fixture *f=ctx;
    CHECK(!f->in_scan);
    if (fault(f,ENTER)) return -71;
    f->in_scan=1; ++f->enters; return 0;
}
static void leave(void *ctx)
{
    struct fixture *f=ctx;
    CHECK(f->in_scan); f->in_scan=0; ++f->leaves;
    f->after_leave=f->clock_calls+1;
}
static int next(void *ctx,void *cursor,void **task)
{
    struct fixture *f=ctx;
    CHECK(f->in_scan);
    if (fault(f,NEXT)) return -72;
    *task=f->links[index_of(f,cursor)]==99 ? NULL : &f->tasks[f->links[index_of(f,cursor)]];
    return 0;
}
static int inspect(void *ctx,void *task,void **retained)
{
    struct fixture *f=ctx; unsigned int i=index_of(f,task), mode;
    CHECK(f->in_scan); CHECK(i>0);
    mode=fault(f,INSPECT) ? f->inspect_mode : 0;
    if (f->fail_kind==INSPECT && f->fail_at==f->calls[INSPECT] && !mode) return -73;
    if (mode==3) return OWNER_STAR_MATCH; /* malformed MATCH with NULL */
    if (mode==4) i=1; /* transferred alias is a separate acquired ref */
    if (f->tasks[i].match || mode) {
        ++f->tasks[i].refs; ++f->acquired; *retained=&f->tasks[i];
    }
    f->after_inspect=f->clock_calls+1;
    if (mode==1) return -73;
    if (mode==2) return OWNER_STAR_NOT_MATCH;
    return *retained ? OWNER_STAR_MATCH : OWNER_STAR_NOT_MATCH;
}
static int exit_state(void *ctx,void *task,uint32_t *state)
{
    struct fixture *f=ctx; unsigned int i=index_of(f,task);
    CHECK(!f->in_scan); CHECK(f->tasks[i].refs>0);
    if (fault(f,EXIT)) return -74;
    *state=f->tasks[i].pending ? (--f->tasks[i].pending,0u) : f->tasks[i].state;
    f->after_exit=f->clock_calls+1; return 0;
}
static int pause_worker(void *ctx,uint64_t deadline)
{
    struct fixture *f=ctx;
    CHECK(!f->in_scan); CHECK(deadline==f->deadline);
    f->after_pause=f->clock_calls+1;
    return fault(f,PAUSE) ? -75 : 0;
}
static int now(void *ctx,uint64_t *value)
{
    struct fixture *f=ctx; ++f->clock_calls;
    if (f->clock_calls==f->clock_fail) return -76;
    if (f->clock_calls==f->clock_jump) f->now=f->jump_value;
    *value=f->clock_calls==f->clock_back ? 0 : f->now;
    f->now+=f->step; return 0;
}
static void put(void *ctx,void *task)
{
    struct fixture *f=ctx; unsigned int i=index_of(f,task);
    CHECK(!f->in_scan); CHECK(f->tasks[i].refs>0); CHECK(f->released<32);
    --f->tasks[i].refs; f->releases[f->released++]=i;
    f->now+=f->release_advance;
}
static void init(struct fixture *f,unsigned int count)
{
    unsigned int i;
    memset(f,0,sizeof(*f)); f->count=count; f->now=100; f->step=1; f->deadline=10000;
    for(i=0;i<count;++i) f->links[i]=i+1;
    for(i=1;i<=count;++i) { f->tasks[i].match=1; f->tasks[i].state=i%2 ? 0x10 : 0x20; }
}
static struct owner_star_worker_ops ops(struct fixture *f)
{
    struct owner_star_worker_ops o={ f,&f->tasks[0],enter,leave,next,inspect,exit_state,pause_worker,now,put };
    return o;
}
static struct owner_star_worker_limits limits(struct fixture *f)
{
    struct owner_star_worker_limits l={ 32,16,32,0 }; l.deadline_ns=f->deadline; return l;
}
static int execute(struct fixture *f,struct owner_star_worker_limits *l,
                   struct owner_star_worker_report *r)
{
    struct owner_star_worker_request q={0}; struct owner_star_worker_ops o=ops(f);
    unsigned int i; int result;
    ++cases;
    memset(r,0xa5,sizeof(*r));
    result=owner_star_worker_gate_once(&q,&o,l,r);
    CHECK(q.consumed==1); CHECK((int)r->result==result); CHECK(!f->in_scan);
    CHECK(f->enters==f->leaves); CHECK(f->acquired==f->released);
    CHECK(r->acquired==f->acquired); CHECK(r->released==f->released);
    for(i=0;i<19;++i) CHECK(!f->tasks[i].refs);
    return result;
}
static void successful_scans(void)
{
    struct fixture f; struct owner_star_worker_limits l; struct owner_star_worker_report r;
    init(&f,0); l=limits(&f); l.scan_steps=1;
    CHECK(execute(&f,&l,&r)==0); CHECK(r.scan_complete && r.scan_steps==1 && r.matched==0);
    init(&f,3); f.tasks[2].match=0; f.tasks[1].pending=2; l=limits(&f); l.scan_steps=4;
    CHECK(execute(&f,&l,&r)==0); CHECK(r.matched==2 && r.completed==2 && r.polls==4 && r.pauses==2);
    CHECK(r.workers[0].last_state==0x10 && r.workers[1].last_state==0x10);
    CHECK(f.releases[0]==3 && f.releases[1]==1);
    init(&f,16); l=limits(&f); l.scan_steps=17;
    CHECK(execute(&f,&l,&r)==0); CHECK(r.matched==16 && r.completed==16 && r.polls==16);
    CHECK(f.releases[0]==16 && f.releases[15]==1);
    init(&f,1); f.step=0; l=limits(&f); l.deadline_ns=101; f.deadline=101;
    CHECK(execute(&f,&l,&r)==0); CHECK(r.elapsed_ns==0 && r.last_ns==100);
}
static void scan_refusals(void)
{
    struct fixture f; struct owner_star_worker_limits l; struct owner_star_worker_report r;
    init(&f,1); l=limits(&f); l.scan_steps=1;
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_SCAN_LIMIT); CHECK(!r.scan_complete && !r.polls);
    init(&f,17); l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_CAPACITY); CHECK(r.matched==16 && r.acquired==17);
    CHECK(f.releases[0]==17 && f.releases[1]==16); CHECK(!r.polls);
    init(&f,2); f.links[2]=1; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_MALFORMED); CHECK(r.acquired==3 && !r.polls);
    CHECK(f.releases[0]==1 && f.releases[1]==2 && f.releases[2]==1);
    init(&f,2); f.tasks[1].match=f.tasks[2].match=0; f.links[2]=1; l=limits(&f); l.scan_steps=5;
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_SCAN_LIMIT); CHECK(r.scan_steps==5 && !r.scan_complete);
    init(&f,1); f.links[1]=1; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_MALFORMED);
    init(&f,1); f.links[1]=99; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_MALFORMED);
}
static void callback_failures(void)
{
    struct fixture f; struct owner_star_worker_limits l; struct owner_star_worker_report r;
    unsigned int kind,at,max,mode;
    for(kind=ENTER;kind<=PAUSE;++kind) {
        max=kind==NEXT ? 4 : (kind==INSPECT || kind==EXIT ? 3 : 1);
        for(at=1;at<=max;++at) {
            init(&f,3); f.tasks[2].match=0; f.tasks[1].pending=1;
            f.fail_kind=kind; f.fail_at=at; l=limits(&f);
            CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_CALLBACK);
            CHECK(r.callback_rc==-(70+(int)kind)); CHECK(f.calls[kind]==at);
            if(kind==ENTER) CHECK(!r.scan_entered && !r.acquired);
            if(kind==NEXT || kind==INSPECT) CHECK(!r.polls);
        }
    }
    for(mode=1;mode<=4;++mode) {
        init(&f,2); f.fail_kind=INSPECT; f.fail_at=2; f.inspect_mode=mode; l=limits(&f);
        CHECK(execute(&f,&l,&r)==(mode==1 ? OWNER_STAR_WORKER_CALLBACK : OWNER_STAR_WORKER_MALFORMED));
        CHECK(r.acquired==(mode==3 ? 1u : 2u)); CHECK(!r.polls);
        if(mode==4) CHECK(f.releases[0]==1 && f.releases[1]==1);
    }
}
static void wait_boundaries(void)
{
    struct fixture f; struct owner_star_worker_limits l; struct owner_star_worker_report r;
    init(&f,2); l=limits(&f); l.exit_polls=1;
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_POLL_LIMIT); CHECK(r.completed==1 && r.polls==1 && !r.pauses);
    init(&f,1); f.tasks[1].pending=5; l=limits(&f); l.exit_polls=2;
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_POLL_LIMIT); CHECK(r.polls==2 && r.pauses==1);
    CHECK(r.workers[0].state_valid && !r.workers[0].last_state);
    init(&f,1); f.tasks[1].state=0x30; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_EXIT_STATE); CHECK(r.workers[0].last_state==0x30 && !r.completed);
    init(&f,1); f.tasks[1].pending=1; f.fail_kind=EXIT; f.fail_at=2; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_CALLBACK); CHECK(r.workers[0].state_valid && !r.workers[0].last_state);
}
static void clock_boundaries(void)
{
    struct fixture baseline,f; struct owner_star_worker_limits l; struct owner_star_worker_report r;
    unsigned int points[7],i,mode;
    init(&baseline,1); baseline.tasks[1].pending=1; l=limits(&baseline);
    CHECK(execute(&baseline,&l,&r)==0);
    points[0]=1; points[1]=2; points[2]=baseline.after_inspect;
    points[3]=baseline.after_leave; points[4]=baseline.after_exit;
    points[5]=baseline.after_pause; points[6]=baseline.clock_calls;
    for(i=0;i<7;++i) for(mode=0;mode<3;++mode) {
        if(mode==1 && points[i]==1) continue;
        init(&f,1); f.tasks[1].pending=1; l=limits(&f);
        if(mode==0) f.clock_fail=points[i];
        if(mode==1) f.clock_back=points[i];
        if(mode==2) { f.clock_jump=points[i]; f.jump_value=f.deadline; }
        CHECK(execute(&f,&l,&r)==(mode==2 ? OWNER_STAR_WORKER_DEADLINE : OWNER_STAR_WORKER_CLOCK));
        CHECK(f.clock_calls==points[i]);
        if(mode==2) CHECK(r.last_ns==f.deadline);
        if(points[i]==baseline.clock_calls) CHECK(r.completed==1 && r.released==1 && r.stage==OWNER_STAR_STAGE_FINISH);
    }
    init(&f,1); f.fail_kind=INSPECT; f.fail_at=1; f.inspect_mode=1;
    f.expiry_kind=INSPECT; f.expiry_at=1; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_DEADLINE); CHECK(r.callback_rc==-73 && r.released==1);
    init(&f,1); f.release_advance=10000; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_DEADLINE); CHECK(r.completed==1 && r.released==1);
    init(&f,0); f.now=~(uint64_t)0-20; f.deadline=~(uint64_t)0; l=limits(&f);
    CHECK(execute(&f,&l,&r)==0);
    init(&f,0); f.now=~(uint64_t)0-2; f.step=2; f.deadline=~(uint64_t)0; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_DEADLINE);
    init(&f,0); f.now=~(uint64_t)0-3; f.step=2; f.deadline=~(uint64_t)0; l=limits(&f);
    CHECK(execute(&f,&l,&r)==OWNER_STAR_WORKER_CLOCK);
}
static void invalid_and_spent(void)
{
    struct fixture f; struct owner_star_worker_ops o,bad;
    struct owner_star_worker_limits l,invalid;
    struct owner_star_worker_report r,saved;
    struct owner_star_worker_request q={0};
    unsigned int i,before;
    init(&f,0); o=ops(&f); l=limits(&f); memset(&r,0xa5,sizeof(r)); saved=r;
    for(i=0;i<8;++i) {
        invalid=l;
        if(i==0) invalid.scan_steps=0;
        if(i==1) invalid.scan_steps=OWNER_STAR_MAX_SCAN_STEPS+1;
        if(i==2) invalid.workers=0;
        if(i==3) invalid.workers=OWNER_STAR_MAX_WORKERS+1;
        if(i==4) invalid.exit_polls=0;
        if(i==5) invalid.exit_polls=OWNER_STAR_MAX_EXIT_POLLS+1;
        if(i==6) invalid.deadline_ns=0;
        bad=o; if(i==7) bad.inspect_get=NULL;
        ++cases; CHECK(owner_star_worker_gate_once(&q,&bad,&invalid,&r)==OWNER_STAR_WORKER_INVALID);
        CHECK(!q.consumed && !f.clock_calls); CHECK(!memcmp(&r,&saved,sizeof(r)));
    }
    ++cases; CHECK(owner_star_worker_gate_once(&q,&o,&l,&r)==0); saved=r; before=f.clock_calls;
    ++cases; CHECK(owner_star_worker_gate_once(&q,&o,&l,&r)==OWNER_STAR_WORKER_SPENT);
    CHECK(f.clock_calls==before && !memcmp(&r,&saved,sizeof(r)));
    q.consumed=0; init(&f,0); f.clock_fail=1;
    ++cases; CHECK(owner_star_worker_gate_once(&q,&o,&l,&r)==OWNER_STAR_WORKER_CLOCK); saved=r;
    ++cases; CHECK(owner_star_worker_gate_once(&q,&o,&l,&r)==OWNER_STAR_WORKER_SPENT);
    CHECK(f.clock_calls==1 && !memcmp(&r,&saved,sizeof(r)));
}
int main(void)
{
    successful_scans(); scan_refusals(); callback_failures(); wait_boundaries();
    clock_boundaries(); invalid_and_spent();
    printf("PASS %u cases / %u checks (modeled callbacks only)\n",cases,checks);
    return 0;
}
