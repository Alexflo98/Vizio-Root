/* SPDX-License-Identifier: MIT
 * Local callback models only: no MMIO, controller, queue or DMA is exercised.
 */
#include "usb_qmu_stop.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int cases, checks;
#define CHECK(test) do { ++checks; if (!(test)) { \
    fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #test); exit(1); \
} } while (0)

struct event { char kind; uint32_t offset, value; };
struct fixture {
    struct owner_usb_qmu_stop_request *request;
    uint32_t status[128], offset;
    unsigned int status_count, reads, writes, clocks, effects, events;
    unsigned int fail_read, fail_write, fail_clock, special_clock;
    uint64_t first, step, special_time;
    int error;
    struct event event[1024];
};

static void add(struct fixture *f, char kind, uint32_t offset, uint32_t value)
{
    CHECK(f->request->consumed == 1);
    CHECK(f->events < 1024);
    f->event[f->events++] = (struct event){ kind, offset, value };
}

static int read32(void *context, uint32_t offset, uint32_t *value)
{
    struct fixture *f = context;
    unsigned int index = f->reads++;
    CHECK(offset == f->offset);
    CHECK(f->status_count > 0);
    *value = f->status[index < f->status_count ? index : f->status_count - 1];
    add(f, 'R', offset, *value);
    if (f->reads == f->fail_read) {
        *value = UINT32_C(0xdeadbeef); /* Failed callbacks may clobber output. */
        return f->error;
    }
    return 0;
}

static int write32(void *context, uint32_t offset, uint32_t value)
{
    struct fixture *f = context;
    CHECK(offset == f->offset && value == OWNER_USB_QMU_STOP);
    ++f->writes;
    ++f->effects; /* An error can happen after a write has taken effect. */
    add(f, 'W', offset, value);
    return f->writes == f->fail_write ? f->error : 0;
}

static int now_ns(void *context, uint64_t *value)
{
    struct fixture *f = context;
    ++f->clocks;
    add(f, 'T', 0, 0);
    *value = f->clocks == f->special_clock ? f->special_time :
        f->first + (uint64_t)(f->clocks - 1) * f->step;
    return f->clocks == f->fail_clock ? f->error : 0;
}

static struct owner_usb_qmu_stop_io setup(struct fixture *f,
    struct owner_usb_qmu_stop_request *request, uint32_t offset)
{
    memset(f, 0, sizeof(*f));
    *request = (struct owner_usb_qmu_stop_request){ 0 };
    f->request = request;
    f->offset = offset;
    f->first = 10000;
    f->step = 1;
    f->error = -7;
    f->status[0] = OWNER_USB_QMU_ACTIVE | 0x21;
    f->status[1] = OWNER_USB_QMU_ACTIVE | 0x32;
    f->status[2] = 0x123;
    f->status_count = 3;
    return (struct owner_usb_qmu_stop_io){ f, read32, write32, now_ns };
}

/* Every admitted outcome must remain terminal, preserving its last report. */
static enum owner_usb_qmu_stop_result perform(struct fixture *f,
    struct owner_usb_qmu_stop_io *io, enum owner_usb_qmu_direction direction,
    unsigned int endpoint, unsigned int polls, uint64_t budget,
    struct owner_usb_qmu_stop_report *report)
{
    enum owner_usb_qmu_stop_result rc;
    struct owner_usb_qmu_stop_report saved;
    unsigned int events;
    ++cases;
    memset(report, 0xa5, sizeof(*report));
    rc = owner_usb_qmu_stop_once(f->request, io, direction, endpoint, polls, budget, report);
    CHECK(rc != OWNER_USB_QMU_INVALID && rc != OWNER_USB_QMU_SPENT);
    CHECK(report->result == rc && f->request->consumed == 1);
    CHECK(report->polls == f->reads && report->write_attempts == f->writes);
    CHECK(f->reads <= polls && f->writes < polls);
    memcpy(&saved, report, sizeof(saved));
    events = f->events;
    CHECK(owner_usb_qmu_stop_once(f->request, io, direction, endpoint, polls, budget, report)
          == OWNER_USB_QMU_SPENT);
    CHECK(f->events == events && !memcmp(report, &saved, sizeof(saved)));
    return rc;
}

static void trace(const struct fixture *f, const char *expected)
{
    unsigned int i, at = 0;
    for (i = 0; i < f->events; ++i) {
        if (f->event[i].kind == 'T') continue;
        CHECK(f->event[i].kind == expected[at++]);
        CHECK(i > 0 && i + 1 < f->events);
        CHECK(f->event[i - 1].kind == 'T' && f->event[i + 1].kind == 'T');
    }
    CHECK(expected[at] == '\0');
}

static void supported_queues(void)
{
    unsigned int direction, ep, initially;
    for (direction = 0; direction < 2; ++direction) {
        for (ep = 1; ep <= (direction == OWNER_USB_QMU_RX ? 4u : 1u); ++ep) {
            for (initially = 0; initially < 2; ++initially) {
                struct fixture f;
                struct owner_usb_qmu_stop_request q;
                struct owner_usb_qmu_stop_report r;
                uint32_t offset = direction == OWNER_USB_QMU_RX ? 0x810 + 16 * (ep - 1) : 0xa00;
                struct owner_usb_qmu_stop_io io = setup(&f, &q, offset);
                if (initially) f.status[0] = 0x7fff;
                CHECK(perform(&f, &io, (enum owner_usb_qmu_direction)direction, ep,
                              128, OWNER_USB_QMU_MAX_BUDGET_NS, &r) ==
                      (initially ? OWNER_USB_QMU_INITIALLY_INACTIVE : OWNER_USB_QMU_INACTIVE_AFTER_STOP));
                CHECK(r.status_valid && r.time_valid && r.csr_offset == offset);
                CHECK(r.last_status == (initially ? 0x7fff : 0x123));
                CHECK(r.polls == (initially ? 1u : 3u) && r.write_attempts == (initially ? 0u : 2u));
                CHECK(r.elapsed_ns == (initially ? 1u : 9u));
                trace(&f, initially ? "R" : "RWRWR");
            }
        }
    }
}

static void limits(void)
{
    unsigned int budget;
    for (budget = 1; budget <= 128; ++budget) {
        struct fixture f;
        struct owner_usb_qmu_stop_request q;
        struct owner_usb_qmu_stop_report r;
        struct owner_usb_qmu_stop_io io = setup(&f, &q, 0x810);
        f.status[0] = 0xffffffff; f.status_count = 1; f.step = 0;
        CHECK(perform(&f, &io, OWNER_USB_QMU_RX, 1, budget, 1, &r) == OWNER_USB_QMU_POLL_LIMIT);
        CHECK(r.polls == budget && r.write_attempts == budget - 1);
        CHECK(r.last_status == 0xffffffff && r.status_valid && r.elapsed_ns == 0);
        CHECK(f.event[f.events - 2].kind == 'R');
    }
    {
        struct fixture f;
        struct owner_usb_qmu_stop_request q;
        struct owner_usb_qmu_stop_report r;
        struct owner_usb_qmu_stop_io io = setup(&f, &q, 0xa00);
        unsigned int i;
        for (i = 0; i < 127; ++i) f.status[i] = OWNER_USB_QMU_ACTIVE;
        f.status[127] = 0; f.status_count = 128;
        CHECK(perform(&f, &io, OWNER_USB_QMU_TX, 1, 128, 510, &r) == OWNER_USB_QMU_INACTIVE_AFTER_STOP);
        CHECK(r.polls == 128 && r.write_attempts == 127 && r.elapsed_ns == 509);
    }
}

static void callback_failures(void)
{
    unsigned int kind, at, span;
    for (span = 3; span <= 128; span += 125) {
      for (kind = 0; kind < 3; ++kind) {
        unsigned int count = kind == 0 ? span : kind == 1 ? span - 1 : 4 * span - 2;
        for (at = 1; at <= count; ++at) {
            struct fixture f;
            struct owner_usb_qmu_stop_request q;
            struct owner_usb_qmu_stop_report r;
            struct owner_usb_qmu_stop_io io = setup(&f, &q, 0x820);
            unsigned int i;
            for (i = 0; i + 1 < span; ++i) f.status[i] = OWNER_USB_QMU_ACTIVE | (i + 1);
            f.status[span - 1] = 0x123;
            f.status_count = span;
            if (kind == 0) f.fail_read = at;
            if (kind == 1) f.fail_write = at;
            if (kind == 2) f.fail_clock = at;
            CHECK(perform(&f, &io, OWNER_USB_QMU_RX, 2, 128, 1000, &r) ==
                  (kind == 2 ? OWNER_USB_QMU_CLOCK_ERROR : OWNER_USB_QMU_IO_ERROR));
            if (kind == 0) {
                CHECK(r.polls == at && r.write_attempts == at - 1);
                CHECK(r.status_valid == (at != 1));
                CHECK(r.last_status == (at == 1 ? 0 : f.status[at - 2]));
                CHECK(f.clocks == 4 * (at - 1) + 2); /* Includes error postcheck. */
            } else if (kind == 1) {
                CHECK(r.polls == at && r.write_attempts == at && f.effects == at);
                CHECK(r.last_status == f.status[at - 1]);
                CHECK(f.clocks == 4 * at);
            } else {
                CHECK(f.clocks == at && r.time_valid == (at != 1));
                CHECK(r.elapsed_ns == (at <= 2 ? 0 : at - 2));
            }
        }
      }
    }
    {
        struct fixture f;
        struct owner_usb_qmu_stop_request q;
        struct owner_usb_qmu_stop_report r;
        struct owner_usb_qmu_stop_io io = setup(&f, &q, 0x810);
        f.fail_read = 1; f.fail_clock = 2; f.error = 1;
        CHECK(perform(&f, &io, OWNER_USB_QMU_RX, 1, 3, 100, &r) == OWNER_USB_QMU_CLOCK_ERROR);
        CHECK(r.polls == 1 && !r.status_valid && !r.write_attempts);
    }
}

static void clocks_and_deadlines(void)
{
    unsigned int at, backwards;
    for (backwards = 0; backwards < 2; ++backwards) {
        for (at = 2; at <= 10; ++at) {
            struct fixture f;
            struct owner_usb_qmu_stop_request q;
            struct owner_usb_qmu_stop_report r;
            struct owner_usb_qmu_stop_io io = setup(&f, &q, 0x830);
            f.special_clock = at;
            f.special_time = backwards ? f.first + at - 3 : f.first + 100;
            CHECK(perform(&f, &io, OWNER_USB_QMU_RX, 3, 128, 100, &r) ==
                  (backwards ? OWNER_USB_QMU_CLOCK_ERROR : OWNER_USB_QMU_DEADLINE));
            CHECK(f.clocks == at && r.time_valid);
            CHECK(r.elapsed_ns == (backwards ? at - 2 : 100));
            if (at == 10) CHECK(r.last_status == 0x123 && r.status_valid && r.write_attempts == 2);
        }
    }
    {
        struct fixture f;
        struct owner_usb_qmu_stop_request q;
        struct owner_usb_qmu_stop_report r;
        struct owner_usb_qmu_stop_io io = setup(&f, &q, 0x840);
        f.first = UINT64_MAX - 1;
        CHECK(perform(&f, &io, OWNER_USB_QMU_RX, 4, 128, 100, &r) == OWNER_USB_QMU_CLOCK_ERROR);
        CHECK(f.clocks == 3 && r.polls == 1 && !r.write_attempts && r.elapsed_ns == 1);
        io = setup(&f, &q, 0x840); f.first = 0; f.step = 0; f.status[0] = 0;
        CHECK(perform(&f, &io, OWNER_USB_QMU_RX, 4, 1, 1, &r) == OWNER_USB_QMU_INITIALLY_INACTIVE);
        CHECK(r.time_valid && r.elapsed_ns == 0);
        io = setup(&f, &q, 0x840); f.status[0] = 0; f.step = OWNER_USB_QMU_MAX_BUDGET_NS;
        CHECK(perform(&f, &io, OWNER_USB_QMU_RX, 4, 1, OWNER_USB_QMU_MAX_BUDGET_NS, &r) == OWNER_USB_QMU_DEADLINE);
        CHECK(r.status_valid && !r.last_status && !r.write_attempts);
    }
}

static void invalid_arguments(void)
{
    unsigned int which;
    for (which = 0; which < 16; ++which) {
        struct fixture f;
        struct owner_usb_qmu_stop_request q, saved_q;
        struct owner_usb_qmu_stop_report r, saved_r;
        struct owner_usb_qmu_stop_io io = setup(&f, &q, 0x810);
        struct owner_usb_qmu_stop_io *ip = &io;
        struct owner_usb_qmu_stop_request *qp = &q;
        struct owner_usb_qmu_stop_report *rp = &r;
        enum owner_usb_qmu_direction direction = OWNER_USB_QMU_RX;
        unsigned int endpoint = 1, polls = 128;
        uint64_t budget = OWNER_USB_QMU_MAX_BUDGET_NS;
        switch (which) {
        case 0: qp = NULL; break;
        case 1: ip = NULL; break;
        case 2: rp = NULL; break;
        case 3: io.read32 = NULL; break;
        case 4: io.write32 = NULL; break;
        case 5: io.now_ns = NULL; break;
        case 6: direction = (enum owner_usb_qmu_direction)-1; break;
        case 7: direction = (enum owner_usb_qmu_direction)2; break;
        case 8: endpoint = 0; break;
        case 9: endpoint = 5; break;
        case 10: direction = OWNER_USB_QMU_TX; endpoint = 2; break;
        case 11: polls = 0; break;
        case 12: polls = 129; break;
        case 13: polls = UINT_MAX; break;
        case 14: budget = 0; break;
        case 15: budget = OWNER_USB_QMU_MAX_BUDGET_NS + 1; break;
        }
        memset(&r, 0xa5, sizeof(r));
        memcpy(&saved_r, &r, sizeof(r)); memcpy(&saved_q, &q, sizeof(q));
        ++cases;
        CHECK(owner_usb_qmu_stop_once(qp, ip, direction, endpoint, polls, budget, rp) == OWNER_USB_QMU_INVALID);
        CHECK(!f.events && !memcmp(&q, &saved_q, sizeof(q)) && !memcmp(&r, &saved_r, sizeof(r)));
    }
    {
        struct fixture f;
        struct owner_usb_qmu_stop_request q;
        struct owner_usb_qmu_stop_report r, saved;
        struct owner_usb_qmu_stop_io io = setup(&f, &q, 0x810);
        q.consumed = UINT_MAX; memset(&r, 0x5a, sizeof(r)); memcpy(&saved, &r, sizeof(r));
        ++cases;
        CHECK(owner_usb_qmu_stop_once(&q, &io, OWNER_USB_QMU_RX, 1, 128, 100, &r) == OWNER_USB_QMU_SPENT);
        CHECK(!f.events && q.consumed == UINT_MAX && !memcmp(&r, &saved, sizeof(r)));
    }
}

int main(void)
{
    supported_queues();
    limits();
    callback_failures();
    clocks_and_deadlines();
    invalid_arguments();
    printf("PASS %u cases, %u checks; callback models only, no hardware or DMA drain proof\n", cases, checks);
    return 0;
}
