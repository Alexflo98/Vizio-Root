/* SPDX-License-Identifier: MIT */
#include "star_stop_request.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int checks, cases;
#define CHECK(c) do { ++checks; if (!(c)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); \
} } while (0)
struct event { char kind; uint32_t offset, value; };
struct fixture {
    struct owner_star_stop_request request;
    struct owner_star_stop_report report, untouched;
    uint32_t raw[3], applied[4];
    uint64_t ticks[15];
    struct event events[22];
    unsigned int nevents, clocks, ios, reads, writes;
    unsigned int read_ok, write_ok;
    int fail_io, fail_clock, io_rc, clock_rc;
};
static struct fixture *active;

static void record(struct fixture *f, char kind, uint32_t offset, uint32_t value)
{
    CHECK(f == active);
    CHECK(f->request.consumed == 1);
    CHECK(!memcmp(&f->report, &f->untouched, sizeof(f->report)));
    CHECK(f->nevents < 22);
    f->events[f->nevents++] = (struct event){kind, offset, value};
}
static int rd(void *ctx, uint32_t offset, uint32_t *out)
{
    struct fixture *f = ctx ? ctx : active;
    unsigned int n = f->reads++;
    CHECK(n < 3);
    record(f, 'R', offset, f->raw[n]);
    ++f->ios;
    *out = f->raw[n];
    if ((int)f->ios == f->fail_io) { *out = 0xdeadbeefu; return f->io_rc; }
    f->read_ok |= 1u << n;
    return 0;
}
static int wr(void *ctx, uint32_t offset, uint32_t value)
{
    struct fixture *f = ctx ? ctx : active;
    unsigned int n = f->writes++;
    CHECK(n < 4);
    record(f, 'W', offset, value);
    f->applied[n] = value; /* A failing callback may still apply its write. */
    ++f->ios;
    if ((int)f->ios == f->fail_io) return f->io_rc;
    f->write_ok |= 1u << n;
    return 0;
}
static int now(void *ctx, uint64_t *out)
{
    struct fixture *f = ctx ? ctx : active;
    unsigned int n = f->clocks++;
    CHECK(n < 15);
    record(f, 'C', 0, 0);
    *out = f->ticks[n];
    if ((int)f->clocks == f->fail_clock) { *out = ~(uint64_t)0; return f->clock_rc; }
    return 0;
}
static void init(struct fixture *f)
{
    unsigned int i;
    memset(f, 0, sizeof(*f));
    memset(&f->report, 0xa5, sizeof(f->report));
    f->untouched = f->report;
    f->raw[0] = 0xa0; f->raw[1] = 0x80000002u; f->raw[2] = 0x401;
    for (i = 0; i < 15; ++i) f->ticks[i] = 100u + i;
    f->io_rc = -17; f->clock_rc = -23;
    active = f;
}
static const struct event expected_io[] = {
    {'W', 0x54, 0x1ff}, {'R', 0x34, 0xa0}, {'W', 0x34, 0xa2},
    {'R', 0x38, 0x80000002u}, {'W', 0x38, 0x80000002u},
    {'R', 0x50, 0x401}, {'W', 0x50, 0x401}
};
static void prefix(const struct fixture *f)
{
    unsigned int i, io = 0;
    for (i = 0; i < f->nevents; ++i) {
        const struct event *e = &f->events[i];
        if (i == 21 || i % 3 != 1) CHECK(e->kind == 'C');
        else {
            CHECK(io < 7);
            CHECK(e->kind == expected_io[io].kind);
            CHECK(e->offset == expected_io[io].offset);
            ++io;
        }
    }
    CHECK(io == f->ios);
}
static void run(struct fixture *f, int expected, uint64_t deadline, int null_context)
{
    struct owner_star_stop_ops ops = {null_context ? NULL : f, rd, wr, now};
    struct owner_star_stop_report saved;
    unsigned int n;
    int result = (int)owner_star_stop_request_once(&f->request, &ops, deadline, &f->report);
    ++cases;
    CHECK(result == expected); CHECK((int)f->report.result == expected);
    CHECK(f->request.consumed == 1);
    CHECK(f->report.deadline_ns == deadline);
    CHECK(f->report.clock_attempts == f->clocks);
    CHECK(f->report.read_attempts == f->reads);
    CHECK(f->report.write_attempts == f->writes);
    CHECK(f->report.write_attempt_mask == ((1u << f->writes) - 1u));
    CHECK(f->report.raw_valid_mask == f->read_ok);
    CHECK(f->report.write_success_mask == f->write_ok);
    for (n = 0; n < 3; ++n)
        CHECK(f->report.raw[n] == (f->read_ok & (1u << n) ? f->raw[n] : 0));
    for (n = 0; n < f->writes; ++n) CHECK(f->report.written[n] == f->applied[n]);
    prefix(f);
    saved = f->report; n = f->nevents;
    CHECK(owner_star_stop_request_once(&f->request, &ops, deadline, &f->report) == OWNER_STAR_STOP_SPENT);
    CHECK(!memcmp(&saved, &f->report, sizeof(saved)));
    CHECK(f->nevents == n);
}

int main(void)
{
    struct fixture f;
    unsigned int i, j, sign;
    const uint32_t action[] = {1, 4, 5};
    const unsigned int read_io[] = {2, 4, 6};
    const unsigned int write_io[] = {1, 3, 5, 7};

    for (j = 0; j < 2; ++j) {
        init(&f); run(&f, 0, 1000, (int)j);
        CHECK(f.nevents == 22 && f.ios == 7 && f.clocks == 15);
        CHECK(f.report.stage == OWNER_STAR_STOP_FINAL_TIME);
        CHECK(f.report.phase == OWNER_STAR_STOP_FINISH_CLOCK);
        CHECK(f.report.raw_valid_mask == 7 && f.report.write_success_mask == 15);
        CHECK(f.report.first_ns == 100 && f.report.last_ns == 114 && f.report.elapsed_ns == 14);
        for (i = 0; i < 7; ++i) CHECK(f.events[i * 3 + 1].value == expected_io[i].value);
    }
    init(&f); for (i = 0; i < 15; ++i) f.ticks[i] = 100;
    run(&f, 0, 101, 0); CHECK(f.report.elapsed_ns == 0);
    init(&f); for (i = 0; i < 15; ++i) f.ticks[i] = ~(uint64_t)0 - 16 + i;
    run(&f, 0, ~(uint64_t)0, 0); CHECK(f.report.elapsed_ns == 14);

    /* Every IO failure sign, including writes that took effect before error. */
    for (sign = 0; sign < 2; ++sign) for (i = 1; i <= 7; ++i) {
        init(&f); f.fail_io = (int)i; f.io_rc = sign ? 17 : -17;
        run(&f, OWNER_STAR_STOP_IO_ERROR, 1000, 0);
        CHECK(f.ios == i && f.clocks == i * 2);
        CHECK(f.report.stage == (enum owner_star_stop_stage)(i - 1));
        CHECK(f.report.phase == OWNER_STAR_STOP_POST_CLOCK);
        CHECK(f.report.io_error == f.io_rc && !f.report.clock_error);
        for (j = 0; j < 3; ++j) {
            CHECK(!!(f.report.raw_valid_mask & (1u << j)) == (read_io[j] < i));
            if (read_io[j] >= i) CHECK(f.report.raw[j] == 0);
        }
        for (j = 0; j < 4; ++j)
            CHECK(!!(f.report.write_success_mask & (1u << j)) == (write_io[j] < i));
    }
    /* Every clock failure sign: no failed output is admitted as a timestamp. */
    for (sign = 0; sign < 2; ++sign) for (i = 1; i <= 15; ++i) {
        init(&f); f.fail_clock = (int)i; f.clock_rc = sign ? 23 : -23;
        run(&f, OWNER_STAR_STOP_CLOCK_ERROR, 1000, 0);
        CHECK(f.clocks == i && f.ios == i / 2);
        CHECK(f.report.clock_error == f.clock_rc && !f.report.io_error);
        CHECK(f.report.stage == (enum owner_star_stop_stage)((i - 1) / 2));
        CHECK(f.report.phase == (i == 15 ? OWNER_STAR_STOP_FINISH_CLOCK :
              i & 1u ? OWNER_STAR_STOP_PRE_CLOCK : OWNER_STAR_STOP_POST_CLOCK));
        CHECK(f.report.time_valid == (i != 1));
        CHECK(f.report.last_ns == (i == 1 ? 0 : 98 + i));
    }
    /* Expiry includes the expired sample; no later IO occurs, even at final check. */
    for (i = 1; i <= 15; ++i) {
        init(&f); f.ticks[i - 1] = 1000;
        run(&f, OWNER_STAR_STOP_DEADLINE, 1000, 0);
        CHECK(f.clocks == i && f.ios == i / 2);
        CHECK(f.report.last_ns == 1000 && f.report.time_valid == 1);
    }
    /* Backward samples and a uint64 wrap never replace the last accepted time. */
    for (i = 2; i <= 15; ++i) for (j = 0; j < 2; ++j) {
        init(&f); f.ticks[i - 1] = j ? 0 : 97 + i;
        run(&f, OWNER_STAR_STOP_TIME_BACKWARD, 1000, 0);
        CHECK(f.clocks == i && f.ios == i / 2);
        CHECK(f.report.last_ns == 98 + i);
    }
    /* Post-IO clock errors win while preserving independent raw IO failures. */
    for (i = 1; i <= 7; ++i) {
        init(&f); f.fail_io = (int)i; f.fail_clock = (int)(2 * i);
        run(&f, OWNER_STAR_STOP_CLOCK_ERROR, 1000, 0);
        CHECK(f.report.io_error == -17 && f.report.clock_error == -23);
        CHECK(f.ios == i && f.clocks == 2 * i);
    }
    for (i = 0; i < 2; ++i) for (j = 0; j < 3; ++j) {
        init(&f); f.raw[i] |= action[j];
        run(&f, OWNER_STAR_STOP_ACTION_BITS, 1000, 0);
        CHECK(f.ios == read_io[i] && f.writes == i + 1);
        CHECK(f.report.raw[i] == f.raw[i]);
        CHECK(f.report.raw_valid_mask == (1u << (i + 1)) - 1u);
    }
    for (i = 0; i < 3; ++i) {
        init(&f); f.raw[i] = 0xffffffffu;
        run(&f, OWNER_STAR_STOP_ALL_ONES, 1000, 0);
        CHECK(f.ios == read_io[i] && f.writes == i + 1);
        CHECK(f.report.raw[i] == 0xffffffffu);
        init(&f); f.raw[i] = 0xffffffffu; f.fail_clock = (int)(2 * read_io[i]);
        run(&f, OWNER_STAR_STOP_CLOCK_ERROR, 1000, 0);
        CHECK(f.report.raw[i] == 0xffffffffu);
    }
    /* Opaque bits and an already-set STOP survive; zero status is echoed as zero. */
    init(&f); f.raw[0] = 0xfffffffau; f.raw[1] = 2; f.raw[2] = 0;
    run(&f, 0, 1000, 0);
    CHECK(f.applied[1] == 0xfffffffau && f.applied[2] == 2 && f.applied[3] == 0);

    /* Invalid and already-consumed admission cannot perform even a clock read. */
    for (i = 0; i < 8; ++i) {
        struct owner_star_stop_ops ops;
        int rc;
        init(&f); ops = (struct owner_star_stop_ops){&f, rd, wr, now};
        if (i == 3) ops.read32 = NULL;
        if (i == 4) ops.write32 = NULL;
        if (i == 5) ops.now_ns = NULL;
        if (i == 7) f.request.consumed = 9;
        rc = (int)owner_star_stop_request_once(i == 0 ? NULL : &f.request,
            i == 1 ? NULL : &ops, i == 6 ? 0 : 1000, i == 2 ? NULL : &f.report);
        CHECK(rc == (i == 7 ? OWNER_STAR_STOP_SPENT : OWNER_STAR_STOP_INVALID));
        CHECK(f.request.consumed == (i == 7 ? 9u : 0u));
        CHECK(!memcmp(&f.report, &f.untouched, sizeof(f.report)));
        CHECK(!f.nevents); ++cases;
    }
    printf("PASS: %u scenarios / %u checks\n", cases, checks);
    return 0;
}
