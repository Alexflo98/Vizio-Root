/* SPDX-License-Identifier: MIT */
#include "usb_dma_abort.h"
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long checks, cases;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #x); exit(1); } } while (0)

struct event { unsigned int write, width; uint32_t offset, value; };
struct model {
    unsigned char mem[0x300];
    struct event events[32];
    unsigned int count, clocks, fail_io, fail_clock, back_clock, late_clock;
    unsigned int failed_write_effect, frozen, mutate_irq, mutate_csr;
    uint64_t base, budget;
    struct owner_usb_dma_abort_request *request;
};
struct scenario {
    unsigned int count, channel, endpoint, transmit, debug;
    uint32_t irq, csr, control[8];
};

static uint32_t get(const struct model *m, uint32_t offset, unsigned int width)
{
    uint32_t value = 0;
    unsigned int i;
    CHECK(offset + width <= sizeof(m->mem));
    for (i = 0; i < width; ++i) value |= (uint32_t)m->mem[offset+i] << (i*8);
    return value;
}
static void put(struct model *m, uint32_t offset, uint32_t value, unsigned int width)
{
    unsigned int i;
    CHECK(offset + width <= sizeof(m->mem));
    for (i = 0; i < width; ++i) m->mem[offset+i] = (unsigned char)(value >> (i*8));
}
static void append(struct model *m, unsigned int write, unsigned int width,
                   uint32_t offset, uint32_t value)
{
    struct event *e;
    CHECK(m->count < 32);
    e = &m->events[m->count++];
    e->write = write; e->width = width; e->offset = offset; e->value = value;
}
static int read_common(struct model *m, uint32_t offset, unsigned int width,
                       uint32_t *value)
{
    CHECK(m->request->consumed == 1);
    CHECK(offset % width == 0);
    *value = get(m, offset, width);
    append(m, 0, width, offset, *value);
    if (width == 1 && m->mutate_irq) put(m, 0x200, 0x123456a5u, 4);
    if (width == 2 && m->mutate_csr) put(m, offset & ~3u, 0x5678abcd, 4);
    if (m->fail_io == m->count) { *value = 0xdeadbeefu; return -1; }
    return 0;
}
static int read8(void *p, uint32_t o, uint8_t *v)
{ uint32_t x; int r = read_common(p, o, 1, &x); *v = (uint8_t)x; return r; }
static int read16(void *p, uint32_t o, uint16_t *v)
{ uint32_t x; int r = read_common(p, o, 2, &x); *v = (uint16_t)x; return r; }
static int read32(void *p, uint32_t o, uint32_t *v)
{ return read_common(p, o, 4, v); }
static int write32(void *p, uint32_t offset, uint32_t value)
{
    struct model *m = p;
    int failed;
    CHECK(m->request->consumed == 1);
    CHECK(offset % 4 == 0);
    append(m, 1, 4, offset, value);
    failed = m->fail_io == m->count;
    if (!failed || m->failed_write_effect) {
        /* Model IRQ low byte as W1C; neighboring bytes are ordinary modeled RAM. */
        if (offset == 0x200)
            value = (value & ~0xffu) | (get(m, offset, 1) & ~(value & 0xffu));
        put(m, offset, value, 4);
    }
    return failed ? -1 : 0;
}
static int now_ns(void *p, uint64_t *value)
{
    struct model *m = p;
    CHECK(m->request->consumed == 1);
    ++m->clocks;
    if (m->fail_clock == m->clocks) { *value = 0; return -1; }
    *value = m->base + (m->frozen ? 0 : m->clocks-1);
    if (m->back_clock == m->clocks) *value = m->base-1;
    if (m->late_clock == m->clocks) *value = m->base + m->budget;
    return 0;
}
static struct owner_usb_dma_abort_io io_for(struct model *m)
{
    struct owner_usb_dma_abort_io io = { m, read8, read16, read32, write32, now_ns };
    return io;
}
static uint32_t csr_offset(const struct scenario *s)
{ return (s->transmit ? 0x102u : 0x106u) + 16u*s->endpoint; }
static void init(struct model *m, const struct scenario *s,
                 struct owner_usb_dma_abort_request *request)
{
    unsigned int i;
    memset(m, 0, sizeof(*m));
    request->consumed = 0;
    m->base = 100; m->budget = OWNER_USB_DMA_MAX_BUDGET_NS; m->request = request;
    put(m, 0x200, s->irq, 4);
    put(m, csr_offset(s) & ~3u, s->csr, 4);
    for (i = 0; i < 8; ++i) put(m, 0x204+16*i, s->control[i], 4);
}
static enum owner_usb_dma_abort_result invoke(
    struct model *m, const struct scenario *s, struct owner_usb_dma_abort_report *r)
{
    struct owner_usb_dma_abort_io io = io_for(m);
    return owner_usb_dma_abort_once(m->request, &io,
        s->transmit ? OWNER_USB_DMA_TX : OWNER_USB_DMA_RX, s->endpoint,
        s->count, s->channel, s->debug, m->budget, r);
}
static void spent(struct model *m, const struct scenario *s,
                  struct owner_usb_dma_abort_report *r)
{
    struct owner_usb_dma_abort_report saved;
    unsigned int n = m->count, clocks = m->clocks;
    memcpy(&saved, r, sizeof(saved));
    CHECK(invoke(m, s, r) == OWNER_USB_DMA_SPENT);
    CHECK(m->count == n && m->clocks == clocks);
    CHECK(!memcmp(&saved, r, sizeof(saved)));
    CHECK(m->request->consumed == 1);
}
static void report_matches(struct model *m, struct owner_usb_dma_abort_report *r)
{
    unsigned int i, reads = 0, writes = 0, goodwrites = 0, goodread = 0;
    for (i = 0; i < m->count; ++i) {
        struct event *e = &m->events[i];
        if (e->write) {
            ++writes;
            if (i+1 != m->fail_io) ++goodwrites;
        } else {
            ++reads;
            if (i+1 != m->fail_io) goodread = i+1;
        }
    }
    CHECK(r->read_attempts == reads);
    CHECK(r->write_attempts == writes);
    CHECK(r->successful_write_callbacks == goodwrites);
    CHECK(r->read_valid == !!goodread);
    if (goodread) {
        struct event *e = &m->events[goodread-1];
        CHECK(r->last_read_offset == e->offset && r->last_read_value == e->value);
        CHECK(r->last_read_width == e->width);
    }
    if (writes) {
        for (i = m->count; i > 0; --i) if (m->events[i-1].write) break;
        CHECK(r->last_write_offset == m->events[i-1].offset);
        CHECK(r->last_write_value == m->events[i-1].value);
        CHECK(r->last_write_succeeded == (i != m->fail_io));
    }
    CHECK(m->count <= 15 && m->clocks <= 30);
}
static void expect_event(const struct model *m, unsigned int *index,
                         unsigned int write, unsigned int width,
                         uint32_t offset, uint32_t value)
{
    const struct event *e;
    CHECK(*index < m->count);
    e = &m->events[(*index)++];
    CHECK(e->write == write && e->width == width);
    CHECK(e->offset == offset && e->value == value);
}
static void complete_trace(const struct model *m, const struct scenario *s)
{
    unsigned int n = 0, i;
    uint32_t bit = 1u << s->channel, mask = s->transmit ? 0x9400u : 0xe800u;
    uint32_t off = csr_offset(s), csr = s->csr >> 16;
    expect_event(m, &n, 0, 1, 0x200, s->irq & 255);
    if (s->irq & bit) {
        expect_event(m, &n, 0, 4, 0x200, s->irq);
        expect_event(m, &n, 1, 4, 0x200, (s->irq & 0xffffff00u) | bit);
    }
    expect_event(m, &n, 1, 4, 0x204+16*s->channel, 0);
    expect_event(m, &n, 0, 2, off, csr);
    if (csr & mask) {
        if (s->transmit && s->debug)
            for (i = 0; i < s->count; ++i)
                expect_event(m, &n, 0, 4, 0x204+16*i, i == s->channel ? 0 : s->control[i]);
        expect_event(m, &n, 0, 4, off & ~3u, s->csr);
        expect_event(m, &n, 1, 4, off & ~3u,
                     (s->csr & 0xffffu) | ((csr & (0xffffu ^ mask)) << 16));
    }
    CHECK(n == m->count);
}
static struct scenario full(void)
{
    struct scenario s = { 8, 7, 8, 1, 1, 0xa5b6c7ffu, 0xffff1357u, {0} };
    unsigned int i;
    for (i = 0; i < 8; ++i) s.control[i] = 0x12340001u | ((i+1) << 4);
    s.control[s.channel] = 0x83; /* Own active TX must be zeroed before scan. */
    return s;
}
static void success_cases(void)
{
    unsigned int count, ch, ep, tx, debug, ack, clear;
    for (count = 7; count <= 8; ++count)
    for (ch = 0; ch < count; ++ch)
    for (ep = 1; ep <= 8; ++ep)
    for (tx = 0; tx <= 1; ++tx)
    for (debug = 0; debug <= 1; ++debug)
    for (ack = 0; ack <= 1; ++ack)
    for (clear = 0; clear <= 1; ++clear) {
        struct scenario s = full();
        struct model m;
        struct owner_usb_dma_abort_request q;
        struct owner_usb_dma_abort_report r;
        s.count = count; s.channel = ch; s.endpoint = ep;
        s.transmit = tx; s.debug = debug;
        memset(s.control, 0, sizeof(s.control));
        s.control[ch] = (ep << 4) | 3;
        s.irq = 0x876543ffu & ~(ack ? 0 : 1u << ch);
        s.csr = clear ? 0xffffbde7u : (tx ? 0x6bffbde7u : 0x17ffbde7u);
        init(&m, &s, &q);
        CHECK(invoke(&m, &s, &r) == OWNER_USB_DMA_SEQUENCE_COMPLETE);
        CHECK(r.result == OWNER_USB_DMA_SEQUENCE_COMPLETE);
        CHECK(r.control_offset == 0x204+16*ch && r.csr_offset == csr_offset(&s));
        CHECK(r.time_valid && r.elapsed_ns == m.clocks-1);
        CHECK(!r.conflict_valid);
        CHECK(r.scanned_channels == (tx && debug && clear ? count : 0));
        CHECK(get(&m, 0x204+16*ch, 4) == 0);
        complete_trace(&m, &s); report_matches(&m, &r); spent(&m, &s, &r);
        ++cases;
    }
}
static void fault_cases(void)
{
    struct scenario s = full();
    unsigned int pos, type;
    for (type = 0; type < 5; ++type)
    for (pos = (type >= 3 ? 2u : 1u); pos <= (type < 2 ? 15u : 30u); ++pos) {
        struct model m;
        struct owner_usb_dma_abort_request q;
        struct owner_usb_dma_abort_report r;
        enum owner_usb_dma_abort_result expected;
        init(&m, &s, &q);
        if (type < 2) { m.fail_io = pos; m.failed_write_effect = type; }
        if (type == 2) m.fail_clock = pos;
        if (type == 3) m.back_clock = pos;
        if (type == 4) m.late_clock = pos;
        expected = type < 2 ? OWNER_USB_DMA_IO_ERROR :
                   type == 4 ? OWNER_USB_DMA_DEADLINE : OWNER_USB_DMA_CLOCK_ERROR;
        CHECK(invoke(&m, &s, &r) == expected && r.result == expected);
        CHECK(m.count == (type < 2 ? pos : pos/2));
        CHECK(m.clocks == (type < 2 ? 2*pos : pos));
        CHECK(r.time_valid == (type == 2 && pos == 1 ? 0u : 1u));
        if (type == 4) CHECK(r.elapsed_ns == m.budget);
        if (type < 2 && m.events[pos-1].write) {
            uint32_t offset = m.events[pos-1].offset;
            CHECK(!r.last_write_succeeded);
            if (offset != 0x200 && type == 1)
                CHECK(get(&m, offset, 4) == m.events[pos-1].value);
        }
        report_matches(&m, &r); spent(&m, &s, &r); ++cases;
    }
    /* A post-clock failure wins even when the write callback has also failed. */
    for (type = 0; type < 3; ++type) {
        struct model m; struct owner_usb_dma_abort_request q;
        struct owner_usb_dma_abort_report r;
        init(&m, &s, &q); m.fail_io = 4; m.failed_write_effect = 1;
        if (type == 0) m.fail_clock = 8;
        if (type == 1) m.back_clock = 8;
        if (type == 2) m.late_clock = 8;
        CHECK(invoke(&m, &s, &r) == (type == 2 ? OWNER_USB_DMA_DEADLINE : OWNER_USB_DMA_CLOCK_ERROR));
        CHECK(get(&m, 0x274, 4) == 0);
        report_matches(&m, &r); spent(&m, &s, &r); ++cases;
    }
}
static void conflicts(void)
{
    unsigned int count, channel, conflict;
    for (count = 7; count <= 8; ++count)
    for (channel = 0; channel < count; ++channel)
    for (conflict = 0; conflict < count; ++conflict) if (conflict != channel) {
        struct scenario s = full(); struct model m;
        struct owner_usb_dma_abort_request q; struct owner_usb_dma_abort_report r;
        s.count = count; s.channel = channel;
        memset(s.control, 0, sizeof(s.control));
        s.control[channel] = s.control[conflict] = 0x83;
        init(&m, &s, &q);
        CHECK(invoke(&m, &s, &r) == OWNER_USB_DMA_TX_CONFLICT);
        CHECK(r.conflict_valid && r.conflict_channel == conflict);
        CHECK(r.scanned_channels == conflict+1 && r.write_attempts == 2);
        CHECK(m.count == 6+conflict);
        CHECK(get(&m, csr_offset(&s) & ~3u, 4) == s.csr);
        report_matches(&m, &r); spent(&m, &s, &r); ++cases;
    }
}
static void changing_registers_and_clock(void)
{
    unsigned int tx, variant;
    for (tx = 0; tx <= 1; ++tx) {
        struct scenario s = full(); struct model m;
        struct owner_usb_dma_abort_request q; struct owner_usb_dma_abort_report r;
        s.transmit = tx; init(&m, &s, &q); m.mutate_irq = m.mutate_csr = 1;
        CHECK(invoke(&m, &s, &r) == OWNER_USB_DMA_SEQUENCE_COMPLETE);
        CHECK(m.events[2].value == 0x12345680u);
        CHECK(m.events[m.count-1].value == (tx ? 0x6bffabcdu : 0x17ffabcdu));
        report_matches(&m, &r); spent(&m, &s, &r); ++cases;
    }
    for (variant = 0; variant < 5; ++variant) {
        struct scenario s = full(); struct model m;
        struct owner_usb_dma_abort_request q; struct owner_usb_dma_abort_report r;
        init(&m, &s, &q);
        if (variant == 0) m.base = 0;
        if (variant == 1) { m.frozen = 1; m.budget = 1; }
        if (variant == 2) { m.base = UINT64_MAX-2; }
        if (variant == 3) { m.budget = 1; }
        if (variant == 4) { m.budget = 30; }
        CHECK(invoke(&m, &s, &r) == (variant == 2 ? OWNER_USB_DMA_CLOCK_ERROR :
              variant == 3 ? OWNER_USB_DMA_DEADLINE : OWNER_USB_DMA_SEQUENCE_COMPLETE));
        if (variant == 2) CHECK(m.clocks == 4 && m.count == 2 && r.elapsed_ns == 2);
        if (variant == 3) CHECK(m.count == 1 && r.read_valid && r.write_attempts == 0);
        report_matches(&m, &r); spent(&m, &s, &r); ++cases;
    }
}
static void invalid_cases(void)
{
    unsigned int test;
    for (test = 0; test < 22; ++test) {
        struct scenario s = full(); struct model m;
        struct owner_usb_dma_abort_request q, *qp = &q;
        struct owner_usb_dma_abort_report r, saved, *rp = &r;
        struct owner_usb_dma_abort_io io, *ip = &io;
        enum owner_usb_dma_direction dir = OWNER_USB_DMA_TX;
        init(&m, &s, &q); io = io_for(&m);
        memset(&r, 0xa5, sizeof(r)); memcpy(&saved, &r, sizeof(saved));
        switch (test) {
        case 0: qp = NULL; break;
        case 1: ip = NULL; break;
        case 2: rp = NULL; break;
        case 3: io.read8 = NULL; break;
        case 4: io.read16 = NULL; break;
        case 5: io.read32 = NULL; break;
        case 6: io.write32 = NULL; break;
        case 7: io.now_ns = NULL; break;
        case 8: dir = (enum owner_usb_dma_direction)-1; break;
        case 9: dir = (enum owner_usb_dma_direction)2; break;
        case 10: s.endpoint = 0; break;
        case 11: s.endpoint = 9; break;
        case 12: s.endpoint = UINT_MAX; break;
        case 13: s.count = 6; break;
        case 14: s.count = 9; break;
        case 15: s.count = 0; break;
        case 16: s.channel = s.count; break;
        case 17: s.channel = UINT_MAX; break;
        case 18: s.debug = 2; break;
        case 19: m.budget = 0; break;
        case 20: m.budget = OWNER_USB_DMA_MAX_BUDGET_NS+1; break;
        case 21: m.budget = UINT64_MAX; break;
        }
        CHECK(owner_usb_dma_abort_once(qp, ip, dir, s.endpoint, s.count,
              s.channel, s.debug, m.budget, rp) == OWNER_USB_DMA_INVALID);
        CHECK(m.count == 0 && m.clocks == 0 && q.consumed == 0);
        CHECK(!memcmp(&saved, &r, sizeof(saved))); ++cases;
    }
}
static uint32_t number(const char *p)
{
    char *end; unsigned long v;
    errno = 0; v = strtoul(p, &end, 0);
    if (errno || !*p || *end || *p == '-' || v > UINT32_MAX) {
        fprintf(stderr, "invalid trace number\n"); exit(2);
    }
    return (uint32_t)v;
}
static int trace(int argc, char **argv)
{
    struct scenario s; struct model m;
    struct owner_usb_dma_abort_request q; struct owner_usb_dma_abort_report r;
    enum owner_usb_dma_abort_result result;
    unsigned int i;
    if (argc != 17) { fprintf(stderr, "--trace count channel ep transmit debug irq_word CSRword control0..7\n"); return 2; }
    s.count = number(argv[2]); s.channel = number(argv[3]); s.endpoint = number(argv[4]);
    s.transmit = number(argv[5]); s.debug = number(argv[6]);
    s.irq = number(argv[7]); s.csr = number(argv[8]);
    for (i = 0; i < 8; ++i) s.control[i] = number(argv[9+i]);
    if (s.endpoint < 1 || s.endpoint > 8 || s.transmit > 1) return 2;
    init(&m, &s, &q); memset(&r, 0, sizeof(r)); result = invoke(&m, &s, &r);
    printf("{\"result\":%d,\"consumed\":%u,\"events\":[", result, q.consumed);
    for (i = 0; i < m.count; ++i) {
        const struct event *e = &m.events[i];
        printf("%s[\"%s\",%" PRIu32 ",%u,%" PRIu32 "]", i ? "," : "",
               e->write ? "write" : "read", e->offset, e->width, e->value);
    }
    printf("]}\n");
    return 0;
}
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--trace")) return trace(argc, argv);
    if (argc != 1) return 2;
    success_cases(); fault_cases(); conflicts(); changing_registers_and_clock(); invalid_cases();
    printf("PASS usb_dma_abort: %lu cases / %lu checks (modeled IO only)\n", cases, checks);
    return 0;
}
