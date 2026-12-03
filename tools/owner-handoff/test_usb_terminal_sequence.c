/* SPDX-License-Identifier: MIT */
#include "usb_terminal_sequence.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long cases, checks;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #x); exit(1); } } while (0)
struct event { unsigned int slot, width, write; uint32_t offset, value; };
static struct {
    unsigned char mem[3][0xc00];
    struct event events[5000];
    unsigned int ios, clocks, last_io_clock, reads, writes;
    unsigned int fail_io, fail_clock, late_clock, back_clock, partial, frozen;
    uint64_t base, budget;
} m;
static struct owner_usb_sequence_request request;
static struct owner_usb_sequence_report report, saved_report;
static struct owner_usb_sequence_controller controllers[4];
static struct owner_usb_sequence_operation ops[40];
static struct owner_usb_sequence_plan plan;

static uint32_t get(unsigned int slot, uint32_t offset, unsigned int width)
{
    uint32_t v = 0; unsigned int i;
    CHECK(slot < 3 && offset + width <= 0xc00 && !(offset % width));
    for (i=0; i<width; ++i) v |= (uint32_t)m.mem[slot][offset+i] << (8*i);
    return v;
}
static void put(unsigned int slot, uint32_t offset, uint32_t v, unsigned int width)
{
    unsigned int i;
    CHECK(slot < 3 && offset + width <= 0xc00 && !(offset % width));
    for (i=0; i<width; ++i) m.mem[slot][offset+i] = (unsigned char)(v >> (8*i));
}
static void append(unsigned int slot, unsigned int width, unsigned int write,
                   uint32_t offset, uint32_t value)
{
    struct event *e;
    CHECK(request.consumed == 1 && m.ios < 5000);
    e = &m.events[m.ios++];
    e->slot=slot; e->width=width; e->write=write; e->offset=offset; e->value=value;
    m.last_io_clock=m.clocks;
    if (write) ++m.writes; else ++m.reads;
}
static int read_common(unsigned int slot, uint32_t offset, unsigned int width, uint32_t *v)
{
    *v = get(slot,offset,width); append(slot,width,0,offset,*v);
    if (m.fail_io == m.ios) { *v=0xdeadbeef; return -1; }
    return 0;
}
static int read8(void *context, unsigned int slot, uint32_t off, uint8_t *v)
{ uint32_t x; int r; CHECK(context==&m); r=read_common(slot,off,1,&x); *v=(uint8_t)x; return r; }
static int read16(void *context, unsigned int slot, uint32_t off, uint16_t *v)
{ uint32_t x; int r; CHECK(context==&m); r=read_common(slot,off,2,&x); *v=(uint16_t)x; return r; }
static int read32(void *context, unsigned int slot, uint32_t off, uint32_t *v)
{ CHECK(context==&m); return read_common(slot,off,4,v); }
static int write32(void *context, unsigned int slot, uint32_t off, uint32_t v)
{
    int failed;
    CHECK(context==&m); append(slot,4,1,off,v); failed=m.fail_io==m.ios;
    if (!failed || m.partial) {
        if ((off>=0x810 && off<=0x840 && !(off&15)) || off==0xa00) {
            CHECK(v==OWNER_USB_QMU_STOP); put(slot,off,0,4);
        } else put(slot,off,v,4);
    }
    return failed ? -1 : 0;
}
static int now_ns(void *context, uint64_t *v)
{
    CHECK(context==&m && request.consumed==1); ++m.clocks;
    if (m.fail_clock==m.clocks) return -1;
    *v=m.base+(m.frozen ? 0 : m.clocks-1);
    if (m.back_clock==m.clocks) *v=m.base-1;
    if (m.late_clock==m.clocks) *v=m.base+m.budget;
    return 0;
}
static struct owner_usb_sequence_io io;
static struct owner_usb_sequence_operation operation(unsigned int slot,
    enum owner_usb_sequence_kind kind, enum owner_usb_sequence_direction dir,
    unsigned int ep, unsigned int channel, unsigned int polls, unsigned int debug)
{
    struct owner_usb_sequence_operation o={slot,kind,dir,ep,channel,polls,debug};
    return o;
}
static void init(void)
{
    struct owner_usb_sequence_io initial={&m,read8,read16,read32,write32,now_ns};
    memset(&m,0,sizeof(m)); memset(&report,0xa5,sizeof(report));
    memset(controllers,0,sizeof(controllers)); memset(ops,0,sizeof(ops));
    request.consumed=0; m.base=100; m.budget=OWNER_USB_SEQUENCE_MAX_BUDGET_NS;
    io=initial;
    controllers[0].slot=0; controllers[0].profile=OWNER_USB_SEQUENCE_QMU7;
    controllers[1].slot=2; controllers[1].profile=OWNER_USB_SEQUENCE_DMA8;
    ops[0]=operation(0,OWNER_USB_SEQUENCE_QMU_STOP,OWNER_USB_SEQUENCE_RX,1,0,3,0);
    ops[1]=operation(2,OWNER_USB_SEQUENCE_DMA_ABORT,OWNER_USB_SEQUENCE_TX,8,7,0,1);
    ops[2]=operation(0,OWNER_USB_SEQUENCE_QMU_STOP,OWNER_USB_SEQUENCE_TX,1,0,2,0);
    plan.controllers=controllers; plan.controller_count=2;
    plan.operations=ops; plan.operation_count=3;
    put(0,0x810,OWNER_USB_QMU_ACTIVE,4);
    put(2,0x274,0x83,4); put(2,0x180,0xffff1357u,4);
}
static enum owner_usb_sequence_result run(void)
{ return owner_usb_terminal_once(&request,&io,&plan,m.budget,&report); }
static void totals(void)
{
    unsigned int i, started=0, completed=0;
    CHECK(report.read_attempts==m.reads && report.write_attempts==m.writes);
    CHECK(report.clock_attempts==m.clocks);
    for (i=0; i<plan.operation_count; ++i) {
        started+=report.children[i].started;
        completed+=report.children[i].succeeded;
        if (!report.children[i].started) CHECK(!report.children[i].succeeded);
    }
    CHECK(started==report.operations_started && completed==report.operations_completed);
}
static void spent(void)
{
    unsigned int clocks=m.clocks, ios=m.ios;
    memcpy(&saved_report,&report,sizeof(report));
    CHECK(run()==OWNER_USB_SEQUENCE_SPENT);
    CHECK(m.clocks==clocks && m.ios==ios && request.consumed==1);
    CHECK(!memcmp(&saved_report,&report,sizeof(report)));
}
static void mixed_success(void)
{
    unsigned int i;
    init(); CHECK(run()==OWNER_USB_SEQUENCES_COMPLETE);
    CHECK(report.operations_completed==3 && report.operation_index==3);
    CHECK(report.children[0].result==OWNER_USB_QMU_INACTIVE_AFTER_STOP);
    CHECK(report.children[1].result==OWNER_USB_DMA_SEQUENCE_COMPLETE);
    CHECK(report.children[2].result==OWNER_USB_QMU_INITIALLY_INACTIVE);
    CHECK(m.ios==17 && m.clocks==38 && report.elapsed_ns==37);
    for(i=0;i<3;++i) CHECK(m.events[i].slot==0);
    for(i=3;i<16;++i) CHECK(m.events[i].slot==2);
    CHECK(m.events[16].slot==0 && m.events[16].offset==0xa00);
    CHECK(get(2,0x274,4)==0 && get(2,0x180,4)==0x6bff1357u);
    totals(); spent(); ++cases;
    /* Opposite RX/TX endpoint aliases remain distinct, even on the same controller. */
    init(); plan.operation_count=4;
    ops[3]=operation(2,OWNER_USB_SEQUENCE_DMA_ABORT,OWNER_USB_SEQUENCE_RX,8,0,0,0);
    CHECK(run()==OWNER_USB_SEQUENCES_COMPLETE && report.operations_completed==4);
    totals(); spent(); ++cases;
}
static void faults(void)
{
    unsigned int type,pos;
    for(type=0;type<5;++type)
    for(pos=type>=3 ? 2u:1u;pos<=(type<2 ? 17u:38u);++pos) {
        enum owner_usb_sequence_result expected;
        init();
        if(type<2) {m.fail_io=pos;m.partial=type;}
        if(type==2) m.fail_clock=pos;
        if(type==3) m.back_clock=pos;
        if(type==4) m.late_clock=pos;
        expected=type<2 ? OWNER_USB_SEQUENCE_CHILD_FAILED :
                 type==4 ? OWNER_USB_SEQUENCE_DEADLINE : OWNER_USB_SEQUENCE_CLOCK_ERROR;
        CHECK(run()==expected && report.result==expected && request.consumed);
        if(type<2) {
            CHECK(m.ios==pos && m.clocks==m.last_io_clock+1);
            CHECK(report.children[report.operation_index].result==
                (report.children[report.operation_index].kind==OWNER_USB_SEQUENCE_QMU_STOP ?
                    OWNER_USB_QMU_IO_ERROR : OWNER_USB_DMA_IO_ERROR));
        } else CHECK(m.clocks==pos);
        if(type==4) CHECK(report.elapsed_ns==m.budget);
        if(type==2 && pos==1) CHECK(!report.time_valid && !report.operations_started && !m.ios);
        if(type>=2 && pos==8) {
            CHECK(report.operation_index==1 && report.operations_completed==1);
            CHECK(!report.children[1].started && report.children[0].succeeded);
        }
        if(type>=2 && pos==38) {
            CHECK(report.operation_index==3 && report.operations_completed==3);
            CHECK(report.children[2].succeeded);
        }
        totals(); spent(); ++cases;
    }
    /* Failure at a write's post-clock wins globally without erasing raw child failure. */
    for(type=0;type<3;++type) {
        init(); m.fail_io=2; m.partial=1;
        if(type==0)m.fail_clock=5;
        if(type==1)m.back_clock=5;
        if(type==2)m.late_clock=5;
        CHECK(run()==(type==2 ? OWNER_USB_SEQUENCE_DEADLINE : OWNER_USB_SEQUENCE_CLOCK_ERROR));
        CHECK(m.ios==2 && m.clocks==5 && get(0,0x810,4)==0);
        CHECK(report.children[0].result==OWNER_USB_QMU_CLOCK_ERROR);
        CHECK(report.children[0].observed.qmu.write_attempts==1);
        CHECK(!report.children[1].started);
        totals(); spent(); ++cases;
    }
}
static void boundaries_and_child_causes(void)
{
    unsigned int mode;
    for(mode=0;mode<6;++mode) {
        init();
        if(mode==0)m.budget=38;
        if(mode==1)m.budget=37;
        if(mode==2){m.frozen=1;m.budget=1;}
        if(mode==3)m.base=0;
        if(mode==4)m.base=UINT64_MAX;
        if(mode==5)m.budget=1;
        CHECK(run()==(mode==1 || mode==5 ? OWNER_USB_SEQUENCE_DEADLINE :
                      mode==4 ? OWNER_USB_SEQUENCE_CLOCK_ERROR : OWNER_USB_SEQUENCES_COMPLETE));
        if(mode==1) CHECK(report.operations_completed==3 && report.operation_index==3);
        if(mode==4 || mode==5) CHECK(m.ios==0 && report.children[0].started && !report.children[0].succeeded);
        totals(); spent(); ++cases;
    }
    init(); ops[0].max_polls=1;
    CHECK(run()==OWNER_USB_SEQUENCE_CHILD_FAILED);
    CHECK(report.children[0].result==OWNER_USB_QMU_POLL_LIMIT && m.ios==1 && m.clocks==3);
    CHECK(!m.writes && !report.children[1].started); totals(); spent(); ++cases;
    init(); put(2,0x224,0x83,4);
    CHECK(run()==OWNER_USB_SEQUENCE_CHILD_FAILED);
    CHECK(report.children[1].result==OWNER_USB_DMA_TX_CONFLICT);
    CHECK(report.children[1].observed.dma.conflict_channel==2);
    CHECK(report.operations_completed==1 && !report.children[2].started);
    CHECK(m.clocks==m.last_io_clock+1 && get(2,0x180,4)==0xffff1357u);
    totals(); spent(); ++cases;
}
static void maximum_plan(void)
{
    unsigned int slot,ep,n=0;
    init(); memset(m.mem,0,sizeof(m.mem)); m.frozen=1;
    plan.controller_count=3;
    for(slot=0;slot<3;++slot) {
        controllers[slot].slot=slot; controllers[slot].profile=OWNER_USB_SEQUENCE_QMU7;
        for(ep=1;ep<=4;++ep)
            ops[n++]=operation(slot,OWNER_USB_SEQUENCE_QMU_STOP,OWNER_USB_SEQUENCE_RX,ep,0,128,0);
        ops[n++]=operation(slot,OWNER_USB_SEQUENCE_QMU_STOP,OWNER_USB_SEQUENCE_TX,1,0,128,0);
        for(ep=2;ep<=8;++ep)
            ops[n++]=operation(slot,OWNER_USB_SEQUENCE_DMA_ABORT,OWNER_USB_SEQUENCE_TX,ep,ep-2,0,1);
    }
    plan.operation_count=n;
    CHECK(n==36 && run()==OWNER_USB_SEQUENCES_COMPLETE && report.operations_completed==36);
    CHECK(m.ios==78 && m.clocks==193 && report.elapsed_ns==0);
    totals(); spent(); ++cases;
}
static void invalid_cases(void)
{
    unsigned int mode;
    for(mode=0;mode<41;++mode) {
        struct owner_usb_sequence_request *q=&request;
        struct owner_usb_sequence_report *r=&report;
        const struct owner_usb_sequence_plan *p=&plan;
        const struct owner_usb_sequence_io *callbacks=&io;
        init(); memcpy(&saved_report,&report,sizeof(report));
        switch(mode) {
        case 0:q=NULL;break; case 1:r=NULL;break; case 2:p=NULL;break; case 3:callbacks=NULL;break;
        case 4:io.read8=NULL;break; case 5:io.read16=NULL;break; case 6:io.read32=NULL;break;
        case 7:io.write32=NULL;break; case 8:io.now_ns=NULL;break;
        case 9:m.budget=0;break; case 10:m.budget=OWNER_USB_SEQUENCE_MAX_BUDGET_NS+1;break;
        case 11:plan.controllers=NULL;break; case 12:plan.operations=NULL;break;
        case 13:plan.controller_count=0;break;case 14:plan.controller_count=4;break;
        case 15:plan.operation_count=0;break;case 16:plan.operation_count=40;break;
        case 17:controllers[1].slot=0;break;case 18:controllers[1].slot=3;break;
        case 19:controllers[1].profile=(enum owner_usb_sequence_profile)UINT_MAX;break;
        case 20:plan.controller_count=3;controllers[2].slot=1;break;
        case 21:ops[2].slot=1;break;
        case 22:ops[2].kind=(enum owner_usb_sequence_kind)UINT_MAX;break;
        case 23:ops[2].direction=(enum owner_usb_sequence_direction)UINT_MAX;break;
        case 24:ops[2].endpoint=0;break;case 25:ops[2].endpoint=2;break;
        case 26:ops[0].endpoint=5;break;case 27:ops[0].max_polls=0;break;
        case 28:ops[0].max_polls=129;break;case 29:ops[0].channel=1;break;
        case 30:ops[0].tx_debug_scan=1;break;
        case 31:ops[1].endpoint=9;break;case 32:ops[1].channel=8;break;
        case 33:ops[1].max_polls=1;break;case 34:ops[1].tx_debug_scan=2;break;
        case 35:controllers[1].profile=OWNER_USB_SEQUENCE_QMU7;break;
        case 36:controllers[0].profile=OWNER_USB_SEQUENCE_DMA8;break;
        case 37:ops[2]=operation(2,OWNER_USB_SEQUENCE_DMA_ABORT,OWNER_USB_SEQUENCE_RX,7,7,0,0);break;
        case 38:ops[2]=operation(2,OWNER_USB_SEQUENCE_DMA_ABORT,OWNER_USB_SEQUENCE_TX,8,6,0,0);break;
        case 39:ops[2]=operation(0,OWNER_USB_SEQUENCE_DMA_ABORT,OWNER_USB_SEQUENCE_RX,1,0,0,0);break;
        case 40:ops[2]=ops[0];break;
        }
        CHECK(owner_usb_terminal_once(q,callbacks,p,m.budget,r)==OWNER_USB_SEQUENCE_INVALID);
        CHECK(!request.consumed && !m.clocks && !m.ios);
        CHECK(!memcmp(&saved_report,&report,sizeof(report))); ++cases;
    }
}
int main(void)
{
    mixed_success(); faults(); boundaries_and_child_causes(); maximum_plan(); invalid_cases();
    printf("PASS usb_terminal_sequence: %lu cases / %lu checks (modeled callbacks only)\n",cases,checks);
    return 0;
}
