/* SPDX-License-Identifier: MIT */
#include "xhci_halt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static unsigned long cases, checks;
#define CHECK(c) do { ++checks; if (!(c)) { \
    fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #c); exit(1); } } while (0)
struct event { unsigned int write; uint32_t offset, value; };
struct model {
    struct owner_xhci_halt_request request;
    struct event events[64];
    unsigned int count, clocks, status_reads, command_reads;
    unsigned int halt_after, fail_io, fail_clock, back_clock, deadline_clock;
    unsigned int frozen, failed_write_effect, override_final, scripted;
    uint32_t status, command, poll_extra, final_command;
    uint64_t base, deadline, times[40];
};
static struct model m;

static void event(unsigned int write, uint32_t offset, uint32_t value)
{
    CHECK(m.request.consumed == 1);
    CHECK(m.count < 64);
    CHECK(offset == OWNER_XHCI_COMMAND || offset == OWNER_XHCI_STATUS);
    m.events[m.count].write = write;
    m.events[m.count].offset = offset;
    m.events[m.count].value = value;
    ++m.count;
}
static int read32(void *context, uint32_t offset, uint32_t *value)
{
    CHECK(context == &m);
    if (offset == OWNER_XHCI_STATUS) {
        ++m.status_reads;
        *value = m.status_reads == 1 ? m.status : m.poll_extra |
            ((m.status_reads - 1 >= m.halt_after) ? OWNER_XHCI_HALTED_BIT : 0);
    } else {
        ++m.command_reads;
        *value = m.command_reads > 1 && m.override_final ? m.final_command : m.command;
    }
    event(0, offset, *value);
    if (m.fail_io == m.count) { *value = 0xfeedfaceu; return -17; }
    return 0;
}
static int write32(void *context, uint32_t offset, uint32_t value)
{
    int fail;
    CHECK(context == &m && offset == OWNER_XHCI_COMMAND);
    event(1, offset, value);
    fail = m.fail_io == m.count;
    if (!fail || m.failed_write_effect) m.command = value;
    return fail ? -23 : 0;
}
static int now_ns(void *context, uint64_t *value)
{
    CHECK(context == &m && m.request.consumed == 1);
    ++m.clocks;
    CHECK(m.clocks <= 40);
    *value = m.scripted ? m.times[m.clocks - 1] :
        m.base + (m.frozen ? 0 : m.clocks - 1);
    if (m.fail_clock == m.clocks) { *value = 0xdead; return -9; }
    if (m.back_clock == m.clocks) *value = m.base - 1;
    if (m.deadline_clock == m.clocks) *value = m.deadline;
    return 0;
}
static struct owner_xhci_halt_io io = { &m, read32, write32, now_ns };
static void init(void)
{
    memset(&m, 0, sizeof(m));
    m.base = 100; m.deadline = 100000000; m.halt_after = 1;
    m.command = 0x8800080du; /* RUN, EIE/HSEIE; reserved and PM index preserved. */
}
static int invoke(unsigned int polls, struct owner_xhci_halt_report *r)
{ return owner_xhci_halt_once(&m.request, &io, polls, m.deadline, r); }
static void replay(unsigned int polls, struct owner_xhci_halt_report *r)
{
    struct owner_xhci_halt_report saved;
    unsigned int count = m.count, clocks = m.clocks;
    memcpy(&saved, r, sizeof(saved));
    CHECK(invoke(polls, r) == OWNER_XHCI_HALT_SPENT);
    CHECK(m.count == count && m.clocks == clocks && m.request.consumed == 1);
    CHECK(memcmp(&saved, r, sizeof(saved)) == 0);
}
static void counters(const struct owner_xhci_halt_report *r)
{
    unsigned int i, reads = 0, writes = 0;
    for (i = 0; i < m.count; ++i) {
        if (m.events[i].write) ++writes; else ++reads;
    }
    CHECK(r->read_attempts == reads && r->write_attempts == writes);
    CHECK(r->clock_attempts == m.clocks && writes <= 1);
    CHECK(r->polls == (m.status_reads ? m.status_reads - 1 : 0));
}
static void expect(int result, unsigned int polls)
{
    struct owner_xhci_halt_report r;
    ++cases;
    memset(&r, 0x5a, sizeof(r));
    CHECK(invoke(polls, &r) == result && r.result == result);
    counters(&r); replay(polls, &r);
}

static void validation(void)
{
    struct owner_xhci_halt_report r, saved;
    struct owner_xhci_halt_io bad;
    unsigned int kind;
    ++cases;
    /* Independent archived/header contract, not a second generated mask. */
    CHECK(OWNER_XHCI_COMMAND == 0 && OWNER_XHCI_STATUS == 4);
    CHECK(OWNER_XHCI_IRQ_ENABLES == 0x40c && OWNER_XHCI_RUN == 1);
    CHECK(OWNER_XHCI_COMMAND_TRANSITION == 0x382);
    CHECK(OWNER_XHCI_STATUS_TRANSITION == 0xb00 && OWNER_XHCI_HALTED_BIT == 1);
    CHECK(OWNER_XHCI_HALT_ALLOWANCE_NS == 16000000ull);
    CHECK(OWNER_XHCI_MAX_POLLS == 1000000u);
    for (kind = 0; kind < 9; ++kind) {
        int result;
        init(); bad = io;
        memset(&r, 0x6b, sizeof(r)); memcpy(&saved, &r, sizeof(r));
        ++cases;
        switch (kind) {
        case 0: result = owner_xhci_halt_once(NULL, &io, 1, m.deadline, &r); break;
        case 1: result = owner_xhci_halt_once(&m.request, NULL, 1, m.deadline, &r); break;
        case 2: result = owner_xhci_halt_once(&m.request, &io, 1, m.deadline, NULL); break;
        case 3: bad.read32 = NULL; result = owner_xhci_halt_once(&m.request, &bad, 1, m.deadline, &r); break;
        case 4: bad.write32 = NULL; result = owner_xhci_halt_once(&m.request, &bad, 1, m.deadline, &r); break;
        case 5: bad.now_ns = NULL; result = owner_xhci_halt_once(&m.request, &bad, 1, m.deadline, &r); break;
        case 6: result = invoke(0, &r); break;
        case 7: result = invoke(OWNER_XHCI_MAX_POLLS + 1, &r); break;
        default: result = owner_xhci_halt_once(&m.request, &io, 1, 0, &r); break;
        }
        CHECK(result == OWNER_XHCI_HALT_INVALID);
        CHECK(!m.request.consumed && !m.count && !m.clocks);
        CHECK(!memcmp(&r, &saved, sizeof(r)));
    }
    init(); m.request.consumed = 9;
    memset(&r, 0x6b, sizeof(r)); memcpy(&saved, &r, sizeof(r)); ++cases;
    CHECK(invoke(1, &r) == OWNER_XHCI_HALT_SPENT);
    CHECK(m.request.consumed == 9 && !m.count && !m.clocks);
    CHECK(!memcmp(&r, &saved, sizeof(r)));
}

static void successful_sequences(void)
{
    struct owner_xhci_halt_report r;
    unsigned int bit, halted, delay;
    for (halted = 0; halted < 2; ++halted)
        for (bit = 0; bit < 32; ++bit) {
            uint32_t initial, written;
            if ((1u << bit) & (OWNER_XHCI_COMMAND_TRANSITION | OWNER_XHCI_RUN)) continue;
            init(); m.status = halted; m.command = (1u << bit) |
                OWNER_XHCI_IRQ_ENABLES | (halted ? 0 : OWNER_XHCI_RUN);
            initial = m.command; written = initial & 0xfffffbf2u;
            ++cases; CHECK(invoke(1, &r) == OWNER_XHCI_HALT_CONFIRMED);
            CHECK(m.count == 5 && m.clocks == 11);
            CHECK(!m.events[0].write && m.events[0].offset == 4);
            CHECK(!m.events[1].write && m.events[1].offset == 0);
            CHECK(m.events[2].write && m.events[2].offset == 0 && m.events[2].value == written);
            CHECK(!m.events[3].write && m.events[3].offset == 4);
            CHECK(!m.events[4].write && m.events[4].offset == 0);
            CHECK(r.initial_status == halted && r.initial_command == initial);
            CHECK(r.written_command == written && r.final_command == written && r.last_status == 1);
            CHECK(r.halt_time_valid && r.halt_start_ns == m.base + 5);
            CHECK(r.halt_elapsed_ns == 5 && r.elapsed_ns == 10);
            CHECK(r.stage == OWNER_XHCI_HALT_FINAL_TIME && r.write_succeeded);
            counters(&r); replay(1, &r);
        }
    for (delay = 1; delay <= 5; ++delay) {
        init(); m.halt_after = delay; ++cases;
        CHECK(invoke(delay, &r) == 0 && r.polls == delay);
        CHECK(r.write_attempts == 1 && r.read_attempts == delay + 3);
        counters(&r); replay(delay, &r);
    }
    init(); expect(0, OWNER_XHCI_MAX_POLLS); /* Admission boundary, one actual poll. */
    init(); m.command = 0; expect(0, 1); /* A halt already in progress. */
}

static void refusals(void)
{
    struct owner_xhci_halt_report r;
    unsigned int bit;
    for (bit = 0; bit < 32; ++bit) {
        if ((1u << bit) & OWNER_XHCI_COMMAND_TRANSITION) {
            init(); m.command |= 1u << bit; expect(OWNER_XHCI_HALT_TRANSITION, 1);
            CHECK(m.count == 2);
            init(); m.override_final = 1; m.final_command = 1u << bit;
            expect(OWNER_XHCI_HALT_TRANSITION, 1); CHECK(m.count == 5);
        }
        if ((1u << bit) & OWNER_XHCI_STATUS_TRANSITION) {
            init(); m.status = 1u << bit; expect(OWNER_XHCI_HALT_TRANSITION, 1);
            CHECK(m.count == 1);
            init(); m.poll_extra = 1u << bit; expect(OWNER_XHCI_HALT_TRANSITION, 1);
            CHECK(m.count == 4);
        }
        if ((1u << bit) & (OWNER_XHCI_RUN | OWNER_XHCI_IRQ_ENABLES)) {
            init(); m.override_final = 1; m.final_command = 1u << bit;
            expect(OWNER_XHCI_HALT_READBACK, 1);
        }
    }
    init(); m.status = 1; expect(OWNER_XHCI_HALT_INCONSISTENT, 1); CHECK(m.count == 2);
    init(); m.status = UINT32_MAX; expect(OWNER_XHCI_HALT_REMOVED, 1); CHECK(m.count == 1);
    init(); m.command = UINT32_MAX; expect(OWNER_XHCI_HALT_REMOVED, 1); CHECK(m.count == 2);
    init(); m.poll_extra = UINT32_MAX; expect(OWNER_XHCI_HALT_REMOVED, 1); CHECK(m.count == 4);
    init(); m.override_final = 1; m.final_command = UINT32_MAX;
    expect(OWNER_XHCI_HALT_REMOVED, 1); CHECK(m.count == 5);
    init(); m.frozen = 1; m.halt_after = 9; ++cases;
    CHECK(invoke(8, &r) == OWNER_XHCI_HALT_POLL_LIMIT);
    CHECK(r.polls == 8 && r.write_attempts == 1 && !r.elapsed_ns && !r.halt_elapsed_ns);
    counters(&r); replay(8, &r);
    init(); m.halt_after = 2; expect(OWNER_XHCI_HALT_POLL_LIMIT, 1); CHECK(m.count == 4);
}

static void failures(void)
{
    struct owner_xhci_halt_report r;
    unsigned int i;
    for (i = 1; i <= 5; ++i) {
        init(); m.fail_io = i; ++cases;
        CHECK(invoke(1, &r) == OWNER_XHCI_HALT_IO_ERROR);
        CHECK(m.count == i && r.io_error == (i == 3 ? -23 : -17));
        CHECK(r.write_succeeded == (i > 3));
        if (i == 1) CHECK(!r.initial_status_valid);
        if (i == 2) CHECK(!r.initial_command_valid);
        if (i == 4) CHECK(!r.last_status_valid);
        if (i == 5) CHECK(!r.final_command_valid);
        counters(&r); replay(1, &r);
    }
    init(); m.fail_io = 3; m.failed_write_effect = 1; ++cases;
    CHECK(invoke(1, &r) == OWNER_XHCI_HALT_IO_ERROR);
    CHECK(m.command == r.written_command && !r.write_succeeded && r.halt_time_valid);
    replay(1, &r);
    init(); m.halt_after = 3; m.fail_io = 5; ++cases;
    CHECK(invoke(3, &r) == OWNER_XHCI_HALT_IO_ERROR);
    CHECK(r.last_status_valid && r.last_status == 0 && r.polls == 2);
    replay(3, &r);
    for (i = 1; i <= 11; ++i) {
        init(); m.fail_clock = i; ++cases;
        CHECK(invoke(1, &r) == OWNER_XHCI_HALT_CLOCK_ERROR);
        CHECK(m.clocks == i && r.time_valid == (i > 1));
        if (i > 1) CHECK(r.last_ns == m.base + i - 2 && r.elapsed_ns == i - 2);
        counters(&r); replay(1, &r);
        init(); m.deadline_clock = i; expect(OWNER_XHCI_HALT_SHARED_DEADLINE, 1); CHECK(m.clocks == i);
        if (i > 1) {
            init(); m.back_clock = i; expect(OWNER_XHCI_HALT_CLOCK_ERROR, 1); CHECK(m.clocks == i);
        }
    }
    init(); m.fail_io = 3; m.fail_clock = 6; ++cases;
    CHECK(invoke(1, &r) == OWNER_XHCI_HALT_CLOCK_ERROR);
    CHECK(r.io_error == -23 && !r.halt_time_valid && r.write_attempts == 1);
    replay(1, &r);
    init(); m.fail_io = 4; m.deadline_clock = 8; ++cases;
    CHECK(invoke(1, &r) == OWNER_XHCI_HALT_SHARED_DEADLINE && r.io_error == -17);
    CHECK(!r.last_status_valid); replay(1, &r);
    init(); m.deadline_clock = 8; ++cases;
    CHECK(invoke(1, &r) == OWNER_XHCI_HALT_SHARED_DEADLINE);
    CHECK(r.last_status_valid && r.last_status == 1 && !r.final_command_valid);
    replay(1, &r);
}

static void timing(void)
{
    struct owner_xhci_halt_report r;
    unsigned int i, at;
    /* Long preparation does not consume the separate POST-write allowance. */
    init(); m.scripted = 1;
    m.times[0] = 0; m.times[1] = 1000; m.times[2] = 10000000;
    m.times[3] = 20000000; m.times[4] = 30000000; m.times[5] = 40000000;
    for (i = 6; i < 11; ++i) m.times[i] = 55999999;
    ++cases; CHECK(invoke(1, &r) == 0);
    CHECK(r.halt_start_ns == 40000000 && r.halt_elapsed_ns == 15999999 && r.elapsed_ns == 55999999);
    replay(1, &r);
    for (at = 7; at <= 11; ++at) {
        init(); m.scripted = 1;
        for (i = 0; i < 11; ++i) m.times[i] = 1000 + i;
        m.times[at-1] = 1005 + OWNER_XHCI_HALT_ALLOWANCE_NS;
        expect(OWNER_XHCI_HALT_TIMEOUT, 1); CHECK(m.clocks == at);
    }
    init(); m.scripted = 1;
    for (i = 0; i < 11; ++i) m.times[i] = 1000 + i;
    m.deadline = 1005 + OWNER_XHCI_HALT_ALLOWANCE_NS;
    m.times[7] = m.deadline; expect(OWNER_XHCI_HALT_SHARED_DEADLINE, 1);
    init(); m.base = UINT64_MAX - 20; m.deadline = UINT64_MAX;
    expect(0, 1); /* No start+allowance overflow. */
    init(); m.base = UINT64_MAX - 4; m.deadline = UINT64_MAX;
    expect(OWNER_XHCI_HALT_SHARED_DEADLINE, 1);
    init(); m.scripted = 1; m.times[0] = UINT64_MAX - 1; m.times[1] = 0;
    m.deadline = UINT64_MAX; expect(OWNER_XHCI_HALT_CLOCK_ERROR, 1);
}

int main(void)
{
    validation(); successful_sequences(); refusals(); failures(); timing();
    printf("PASS %lu cases / %lu checks\n", cases, checks);
    return 0;
}
