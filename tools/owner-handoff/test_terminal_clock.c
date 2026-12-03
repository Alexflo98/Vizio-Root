/* SPDX-License-Identifier: MIT */
#include "terminal_clock.h"
#include "usb_terminal_sequence.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long cases, checks;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define MAX_TICKS (~0ull / 1000000000ull)
#define SENTINEL 0xabcdef0123456789ull

static struct {
    struct owner_terminal_clock clock;
    struct owner_terminal_clock_binding binding;
    owner_terminal_counter_fn slot;
    uint32_t rate;
    uint64_t next, step, glitch_ticks;
    unsigned int a_reads, b_reads, unexpected_reads, getter_calls;
    unsigned int change_slot_in_getter, glitch_at;
    unsigned int ios, writes, qmu_active;
} m;

static uint64_t ticks(void)
{
    uint64_t result = m.next;
    unsigned int reads = m.a_reads + m.b_reads;
    CHECK(m.clock.phase == OWNER_TERMINAL_CLOCK_READY ||
          m.clock.phase == OWNER_TERMINAL_CLOCK_ACTIVE);
    if (m.glitch_at == reads) result = m.glitch_ticks;
    m.next += m.step; /* Only the model may deliberately wrap. */
    return result;
}
static uint64_t counter_a(void) { ++m.a_reads; return ticks(); }
static uint64_t counter_b(void) { ++m.b_reads; return ticks(); }
static uint64_t unknown_counter(void) { ++m.unexpected_reads; return 0; }
static uint32_t get_rate(void)
{
    ++m.getter_calls;
    CHECK(m.clock.phase == OWNER_TERMINAL_CLOCK_PREPARING);
    CHECK(m.clock.reader == counter_a || m.clock.reader == counter_b);
    if (m.change_slot_in_getter) m.slot = unknown_counter;
    return m.rate;
}
static void init(uint32_t rate)
{
    memset(&m, 0, sizeof(m));
    m.slot = counter_a; m.rate = rate;
    m.binding.selected_reader_slot = &m.slot;
    m.binding.get_rate = get_rate;
    m.binding.physical_helpers[0] = counter_a;
    m.binding.physical_helpers[1] = counter_b;
}
static int prepare(void) { return owner_terminal_clock_prepare(&m.clock, &m.binding); }
static int sample(uint64_t raw, uint64_t *out)
{ m.next = raw; return owner_terminal_clock_now_ns(&m.clock, out); }
static unsigned int reads(void) { return m.a_reads + m.b_reads + m.unexpected_reads; }
static void spent(void)
{
    struct owner_terminal_clock before = m.clock;
    unsigned int calls = m.getter_calls, n = reads();
    CHECK(prepare() == OWNER_TERMINAL_CLOCK_SPENT);
    CHECK(!memcmp(&before, &m.clock, sizeof(before)));
    CHECK(m.getter_calls == calls && reads() == n);
}
static void no_more_reads(int cause)
{
    struct owner_terminal_clock before = m.clock;
    uint64_t out = SENTINEL;
    unsigned int n = reads();
    m.next = before.last_ticks + 1;
    CHECK(owner_terminal_clock_now_ns(&m.clock, &out) == cause);
    CHECK(out == SENTINEL && reads() == n);
    CHECK(!memcmp(&before, &m.clock, sizeof(before)));
    spent();
}
static void invalid_and_binding(void)
{
    unsigned int i;
    for (i = 0; i < 8; ++i) {
        struct owner_terminal_clock before;
        struct owner_terminal_clock *s;
        struct owner_terminal_clock_binding *b;
        init(1000); s = &m.clock; b = &m.binding;
        /* Invalid calls preserve even nonzero payload in an unconsumed state. */
        memset(&m.clock, 0xa5, sizeof(m.clock));
        m.clock.phase = OWNER_TERMINAL_CLOCK_FRESH;
        before = m.clock;
        switch (i) {
        case 0: s = NULL; break;
        case 1: b = NULL; break;
        case 2: b->selected_reader_slot = NULL; break;
        case 3: b->get_rate = NULL; break;
        case 4: b->physical_helpers[0] = NULL; break;
        case 5: b->physical_helpers[1] = NULL; break;
        case 6: b->physical_helpers[1] = counter_a; break;
        case 7: b->physical_helpers[0] = counter_b; break;
        }
        CHECK(owner_terminal_clock_prepare(s, b) == OWNER_TERMINAL_CLOCK_INVALID);
        CHECK(!memcmp(&before, &m.clock, sizeof(before)));
        CHECK(!reads() && !m.getter_calls);
        ++cases;
    }
    for (i = 0; i < 2; ++i) {
        init(1000); m.slot = i ? unknown_counter : NULL;
        CHECK(prepare() == OWNER_TERMINAL_CLOCK_UNSUPPORTED_READER);
        CHECK(m.clock.phase == OWNER_TERMINAL_CLOCK_FAILED);
        CHECK(m.clock.reader == m.slot && !m.getter_calls && !reads());
        no_more_reads(OWNER_TERMINAL_CLOCK_UNSUPPORTED_READER); ++cases;
    }
    init(0); CHECK(prepare() == OWNER_TERMINAL_CLOCK_ZERO_RATE);
    CHECK(m.getter_calls == 1 && !reads() && !m.clock.sample_valid);
    no_more_reads(OWNER_TERMINAL_CLOCK_ZERO_RATE); ++cases;
    for (i = 0; i < 2; ++i) {
        uint64_t value = SENTINEL;
        init(3); m.slot = i ? counter_b : counter_a;
        m.change_slot_in_getter = 1;
        CHECK(prepare() == OWNER_TERMINAL_CLOCK_OK);
        CHECK(m.slot == unknown_counter && m.clock.rate_hz == 3 && !reads());
        CHECK(m.clock.phase == OWNER_TERMINAL_CLOCK_READY);
        spent();
        /* Prepared context does not consult binding/getter/slot ever again. */
        memset(&m.binding, 0, sizeof(m.binding)); m.rate = 0; m.slot = NULL;
        CHECK(sample(900, &value) == 0 && value == 0);
        CHECK(sample(902, &value) == 0 && value == 666666666ull);
        CHECK(sample(903, &value) == 0 && value == 1000000000ull);
        CHECK(m.getter_calls == 1 && m.unexpected_reads == 0);
        CHECK(m.a_reads == (i ? 0u : 3u) && m.b_reads == (i ? 3u : 0u));
        ++cases;
    }
    {
        struct owner_terminal_clock before;
        uint64_t value = SENTINEL;
        init(1); before = m.clock;
        CHECK(owner_terminal_clock_now_ns(NULL, &value) == OWNER_TERMINAL_CLOCK_INVALID);
        CHECK(owner_terminal_clock_now_ns(&m.clock, &value) == OWNER_TERMINAL_CLOCK_NOT_PREPARED);
        CHECK(value == SENTINEL && !memcmp(&before, &m.clock, sizeof(before)));
        CHECK(prepare() == 0); before = m.clock;
        CHECK(owner_terminal_clock_now_ns(&m.clock, NULL) == OWNER_TERMINAL_CLOCK_INVALID);
        CHECK(!memcmp(&before, &m.clock, sizeof(before)) && !reads());
        spent(); ++cases;
    }
}

/* Independent quotient/remainder oracle avoids the core's checked product. */
static uint64_t expected_ns(uint64_t delta, uint32_t rate)
{
    return (delta / rate) * 1000000000ull +
           ((delta % rate) * 1000000000ull) / rate;
}
static void conversions(void)
{
    const uint32_t rates[] = {1, 2, 3, 7, 1000, 1000000, 24000000,
                              27000000, 1000000000, 0xfffffffeu, 0xffffffffu};
    unsigned int i, j;
    for (i = 0; i < sizeof(rates)/sizeof(rates[0]); ++i) {
        uint64_t deltas[] = {0, 1, rates[i]/3, (uint64_t)rates[i]-1,
                            rates[i], (uint64_t)rates[i]+1, MAX_TICKS-1, MAX_TICKS};
        for (j = 0; j < sizeof(deltas)/sizeof(deltas[0]); ++j) {
            uint64_t value = SENTINEL, epoch = (~0ull - MAX_TICKS);
            init(rates[i]); CHECK(prepare() == 0);
            CHECK(sample(epoch, &value) == 0 && value == 0);
            CHECK(sample(epoch + deltas[j], &value) == 0);
            CHECK(value == expected_ns(deltas[j], rates[i]));
            CHECK(m.clock.epoch_ticks == epoch && m.clock.last_ticks == epoch + deltas[j]);
            CHECK(m.clock.last_ns == value && m.clock.sample_valid == 1);
            CHECK(sample(epoch + deltas[j], &value) == 0);
            CHECK(m.getter_calls == 1 && m.a_reads == 3);
            spent(); ++cases;
        }
    }
    /* Distinct ticks may legitimately round to the same nanosecond. */
    {
        uint64_t value = SENTINEL;
        init(0xffffffffu); CHECK(prepare() == 0);
        CHECK(sample(0, &value) == 0 && value == 0);
        CHECK(sample(1, &value) == 0 && value == 0);
        CHECK(sample(4, &value) == 0 && value == 0);
        CHECK(sample(5, &value) == 0 && value == 1);
        ++cases;
    }
}
static void conversion_failures(void)
{
    const uint64_t starts[] = {100, ~0ull-1, (1ull<<56)-2, 0, 0};
    const uint64_t seconds[] = {105, ~0ull, (1ull<<56)-1, MAX_TICKS, 1};
    const uint64_t bad[] = {104, 0, 0, MAX_TICKS+1, ~0ull};
    unsigned int i;
    for (i = 0; i < 5; ++i) {
        struct owner_terminal_clock before;
        int cause = i < 3 ? OWNER_TERMINAL_CLOCK_BACKWARD : OWNER_TERMINAL_CLOCK_OVERFLOW;
        uint64_t value;
        init(i == 4 ? 0xffffffffu : 3); CHECK(prepare() == 0);
        CHECK(sample(starts[i], &value) == 0);
        CHECK(sample(seconds[i], &value) == 0);
        before = m.clock; value = SENTINEL;
        CHECK(sample(bad[i], &value) == cause && value == SENTINEL);
        CHECK(m.clock.phase == OWNER_TERMINAL_CLOCK_FAILED && m.clock.result == cause);
        CHECK(m.clock.sample_valid == before.sample_valid && m.clock.epoch_ticks == before.epoch_ticks);
        CHECK(m.clock.last_ticks == before.last_ticks && m.clock.last_ns == before.last_ns);
        CHECK(m.clock.reader == before.reader && m.clock.rate_hz == before.rate_hz);
        CHECK(m.a_reads == 3 && m.getter_calls == 1);
        no_more_reads(cause); ++cases;
    }
}

static int io_read8(void *ctx, unsigned int slot, uint32_t offset, uint8_t *value)
{
    CHECK(ctx == &m && slot == 2 && offset == 0x200);
    ++m.ios; *value = 0; return 0;
}
static int io_read16(void *ctx, unsigned int slot, uint32_t offset, uint16_t *value)
{
    CHECK(ctx == &m && slot == 2 && offset == 0x182);
    ++m.ios; *value = 0; return 0;
}
static int io_read32(void *ctx, unsigned int slot, uint32_t offset, uint32_t *value)
{
    CHECK(ctx == &m && slot == 0 && offset == 0x810);
    ++m.ios; *value = m.qmu_active ? OWNER_USB_QMU_ACTIVE : 0; return 0;
}
static int io_write32(void *ctx, unsigned int slot, uint32_t offset, uint32_t value)
{
    CHECK(ctx == &m); ++m.ios; ++m.writes;
    if (slot == 0) {
        CHECK(offset == 0x810 && value == OWNER_USB_QMU_STOP);
        m.qmu_active = 0;
    } else CHECK(slot == 2 && offset == 0x274 && value == 0);
    return 0;
}
static int io_now(void *ctx, uint64_t *value)
{ CHECK(ctx == &m); return owner_terminal_clock_now_ns(&m.clock, value); }
static const struct owner_usb_sequence_controller controllers[] = {
    {0, OWNER_USB_SEQUENCE_QMU7}, {2, OWNER_USB_SEQUENCE_DMA8}
};
static const struct owner_usb_sequence_operation operations[] = {
    {0, OWNER_USB_SEQUENCE_QMU_STOP, OWNER_USB_SEQUENCE_RX, 1, 0, 3, 0},
    {2, OWNER_USB_SEQUENCE_DMA_ABORT, OWNER_USB_SEQUENCE_TX, 8, 7, 0, 0}
};
static const struct owner_usb_sequence_plan plan = {controllers, 2, operations, 2};
static const struct owner_usb_sequence_io io = {
    &m, io_read8, io_read16, io_read32, io_write32, io_now
};
static struct owner_usb_sequence_request request;
static struct owner_usb_sequence_report report;
static void integration_init(uint32_t rate, uint64_t step)
{
    init(rate); m.next = 1000; m.step = step; m.qmu_active = 1;
    CHECK(prepare() == 0); request.consumed = 0;
    memset(&report, 0xa5, sizeof(report));
    m.rate = 0; m.slot = unknown_counter; /* Frozen real converter remains in use. */
}
static int run(uint64_t budget)
{ return owner_usb_terminal_once(&request, &io, &plan, budget, &report); }
static void integration(void)
{
    unsigned int pos, kind;
    /* Whole sequence is15 raw samples and6 IO across two controllers. */
    integration_init(24000000, 1);
    CHECK(run(5000000) == OWNER_USB_SEQUENCES_COMPLETE);
    CHECK(report.operations_completed == 2 && report.operation_index == 2);
    CHECK(report.children[0].result == OWNER_USB_QMU_INACTIVE_AFTER_STOP);
    CHECK(m.a_reads == 15 && m.getter_calls == 1 && !m.unexpected_reads);
    CHECK(m.ios == 6 && m.writes == 2 && m.clock.epoch_ticks == 1000);
    CHECK(report.elapsed_ns == 583 && m.clock.last_ns == 583);
    CHECK(m.clock.last_ticks == 1014); spent(); ++cases;
    integration_init(1, 0);
    CHECK(run(1) == OWNER_USB_SEQUENCES_COMPLETE && report.elapsed_ns == 0);
    CHECK(m.a_reads == 15 && m.ios == 6); ++cases;
    for (pos = 2; pos <= 15; ++pos) {
        /* Actual conversion drives equality-expiry at every observation. */
        integration_init(1000000000, 1);
        CHECK(run(pos-1) == OWNER_USB_SEQUENCE_DEADLINE);
        CHECK(m.a_reads == pos && report.clock_attempts == pos);
        CHECK(report.elapsed_ns == pos-1 && m.clock.last_ns == pos-1);
        CHECK(m.clock.phase == OWNER_TERMINAL_CLOCK_ACTIVE);
        if (pos == 8) CHECK(report.operations_completed == 1 && !report.children[1].started);
        if (pos == 15) CHECK(report.operations_completed == 2 && report.operation_index == 2);
        CHECK(m.getter_calls == 1 && !m.unexpected_reads); ++cases;
    }
    for (kind = 0; kind < 2; ++kind) for (pos = 2; pos <= 15; ++pos) {
        uint64_t last;
        unsigned int n;
        int cause = kind ? OWNER_TERMINAL_CLOCK_OVERFLOW : OWNER_TERMINAL_CLOCK_BACKWARD;
        integration_init(1000000000, 1);
        m.glitch_at = pos; m.glitch_ticks = kind ? 1000 + MAX_TICKS + 1 : 999;
        CHECK(run(5000000) == OWNER_USB_SEQUENCE_CLOCK_ERROR);
        CHECK(m.a_reads == pos && m.clock.result == cause && m.clock.phase == OWNER_TERMINAL_CLOCK_FAILED);
        CHECK(m.clock.last_ticks == 1000 + pos-2 && m.clock.last_ns == pos-2);
        CHECK(report.elapsed_ns == pos-2 && report.clock_attempts == pos);
        if (pos == 8) CHECK(report.operations_completed == 1 && !report.children[1].started);
        if (pos == 12) {
            CHECK(report.operations_completed == 1 && report.children[1].started);
            CHECK(report.children[1].result == OWNER_USB_DMA_CLOCK_ERROR);
            CHECK(report.children[1].observed.dma.write_attempts == 1 && m.writes == 2);
        }
        if (pos == 15) CHECK(report.operations_completed == 2);
        no_more_reads(cause);
        n = reads(); last = m.clock.last_ns;
        CHECK(run(5000000) == OWNER_USB_SEQUENCE_SPENT);
        CHECK(reads() == n && m.clock.last_ns == last); ++cases;
    }
    /* A just-expired aggregate does not get a new epoch for the second child. */
    integration_init(1000000, 100);
    CHECK(run(700000) == OWNER_USB_SEQUENCE_DEADLINE);
    CHECK(m.a_reads == 8 && m.ios == 3 && m.writes == 1);
    CHECK(report.operations_completed == 1 && report.elapsed_ns == 700000);
    CHECK(m.clock.epoch_ticks == 1000); ++cases;
    integration_init(1000000000, 1);
    CHECK(run(15) == OWNER_USB_SEQUENCES_COMPLETE && report.elapsed_ns == 14);
    CHECK(m.a_reads == 15 && m.getter_calls == 1); ++cases;
}

int main(void)
{
    invalid_and_binding(); conversions(); conversion_failures(); integration();
    printf("PASS %lu cases / %lu checks\n", cases, checks);
    return 0;
}
