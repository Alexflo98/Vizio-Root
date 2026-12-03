/* SPDX-License-Identifier: MIT */
#include "star_external_observer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int cases, checks;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "FAIL line %u case %u: %s\n", \
            (unsigned int)__LINE__, cases, #x); exit(1); } } while (0)

struct fixture {
    struct owner_star_external_request request;
    struct owner_star_external_report report, untouched;
    struct owner_star_external_ops ops;
    uint32_t words[4];
    uint64_t times[9];
    int read_rc[4], clock_rc[9];
    unsigned int failed_read_writes, reads, clocks, events;
    char trace[14];
};

static void callback_entry(struct fixture *f, char event)
{
    CHECK(f->request.consumed == 1);
    CHECK(!memcmp(&f->report, &f->untouched, sizeof(f->report)));
    CHECK(f->events < 13);
    f->trace[f->events++] = event;
}

static int read_word(void *context, enum owner_star_external_bank bank,
                     uint32_t offset, uint32_t *out)
{
    /* Independent literal sequence: a wrong bank/offset or extra read fails. */
    static const uint32_t offsets[] = { 0x90, 0x94, 0x164, 0x1c0 };
    struct fixture *f = context;
    unsigned int n = f->reads;
    callback_entry(f, 'R');
    CHECK(n < 4);
    CHECK(bank == (n < 2 ? OWNER_STAR_EXTERNAL_PDWNC : OWNER_STAR_EXTERNAL_CKGEN));
    CHECK(offset == offsets[n]);
    ++f->reads;
    if (!f->read_rc[n]) *out = f->words[n];
    else if (f->failed_read_writes) *out = 0xdeadbeefu;
    return f->read_rc[n];
}

static int read_time(void *context, uint64_t *out)
{
    struct fixture *f = context;
    unsigned int n = f->clocks;
    callback_entry(f, 'C');
    CHECK(n < 9);
    ++f->clocks;
    /* Error callbacks deliberately supply garbage; caller must ignore it. */
    *out = f->clock_rc[n] ? UINT64_MAX : f->times[n];
    return f->clock_rc[n];
}

static void init(struct fixture *f)
{
    unsigned int i;
    memset(f, 0, sizeof(*f));
    memset(&f->report, 0xa5, sizeof(f->report));
    f->untouched = f->report;
    f->ops.context = f;
    f->ops.read32 = read_word;
    f->ops.now_ns = read_time;
    f->words[0] = 0x0fu;
    f->words[1] = 1u;
    f->words[2] = 0;
    f->words[3] = 0x06000000u;
    for (i = 0; i < 9; ++i) f->times[i] = 100u + i;
}

static void run(struct fixture *f, uint64_t deadline,
                enum owner_star_external_result expected)
{
    static const char sequence[] = "CRCCRCCRCCRCC";
    struct owner_star_external_report saved;
    unsigned int events;
    ++cases;
    CHECK(owner_star_external_observe_once(&f->request, &f->ops, deadline,
                                          &f->report) == expected);
    CHECK(f->report.result == expected);
    CHECK(f->report.deadline_ns == deadline);
    CHECK(f->report.read_attempts == f->reads);
    CHECK(f->report.clock_attempts == f->clocks);
    CHECK(f->request.consumed == 1);
    CHECK(!memcmp(f->trace, sequence, f->events));
    saved = f->report;
    events = f->events;
    CHECK(owner_star_external_observe_once(&f->request, &f->ops, deadline,
                                          &f->report) == OWNER_STAR_EXTERNAL_SPENT);
    CHECK(!memcmp(&saved, &f->report, sizeof(saved)));
    CHECK(f->events == events && f->request.consumed == 1);
}

static void successes_and_predicates(void)
{
    struct fixture f;
    const uint32_t masks[] = { 0x0fu, 0x1f7u, 2u, 0x06000000u };
    unsigned int i, bit;
    init(&f);
    run(&f, 1000, OWNER_STAR_EXTERNAL_BITS_MATCHED);
    CHECK(f.reads == 4 && f.clocks == 9);
    CHECK(f.report.read_completions == 4 && f.report.valid_mask == 15);
    CHECK(!memcmp(f.words, f.report.raw, sizeof(f.words)));
    CHECK(f.report.stage == OWNER_STAR_EXTERNAL_FINAL_TIME);
    CHECK(f.report.phase == OWNER_STAR_EXTERNAL_FINISH_CLOCK);
    CHECK(f.report.mismatch_index == 4);
    CHECK(f.report.time_valid && f.report.first_ns == 100);
    CHECK(f.report.last_ns == 108 && f.report.elapsed_ns == 8);
    CHECK(!f.report.io_error && !f.report.clock_error);

    /* Every tested bit independently affects only its specified predicate. */
    for (i = 0; i < 4; ++i) for (bit = 0; bit < 32; ++bit) {
        init(&f);
        f.words[i] ^= (uint32_t)1u << bit;
        run(&f, 1000, masks[i] & ((uint32_t)1u << bit) ?
            OWNER_STAR_EXTERNAL_PREREQUISITE_MISMATCH : OWNER_STAR_EXTERNAL_BITS_MATCHED);
        if (masks[i] & ((uint32_t)1u << bit)) {
            CHECK(f.reads == i + 1 && f.clocks == 2 * (i + 1));
            CHECK(f.report.mismatch_index == i &&
                  f.report.stage == (enum owner_star_external_stage)i);
            CHECK(f.report.valid_mask == (1u << (i + 1)) - 1u);
            CHECK(f.report.phase == OWNER_STAR_EXTERNAL_POST_CLOCK);
        } else {
            CHECK(f.reads == 4 && f.clocks == 9 && f.report.mismatch_index == 4);
        }
        CHECK(f.report.raw[i] == f.words[i]);
    }
    init(&f);
    for (i = 0; i < 4; ++i) f.words[i] |= ~masks[i];
    run(&f, 1000, OWNER_STAR_EXTERNAL_BITS_MATCHED);
    CHECK(f.report.raw[0] == UINT32_MAX);
    CHECK(f.report.raw[1] & 8u); /* Deliberately ignored PDWNC+94 bit3. */
    init(&f);
    for (i = 0; i < 4; ++i) f.words[i] = UINT32_MAX;
    run(&f, 1000, OWNER_STAR_EXTERNAL_PREREQUISITE_MISMATCH);
    CHECK(f.reads == 2 && f.report.mismatch_index == 1);
}

static void io_failures(void)
{
    struct fixture f;
    unsigned int i, output, sign, j;
    for (i = 0; i < 4; ++i) for (output = 0; output < 2; ++output)
        for (sign = 0; sign < 2; ++sign) {
            init(&f);
            f.read_rc[i] = sign ? 7 : -14;
            f.failed_read_writes = output;
            run(&f, 1000, OWNER_STAR_EXTERNAL_IO_ERROR);
            CHECK(f.reads == i + 1 && f.clocks == 2 * (i + 1));
            CHECK(f.report.read_completions == i);
            CHECK(f.report.valid_mask == (1u << i) - 1u);
            CHECK(f.report.io_error == f.read_rc[i] && !f.report.clock_error);
            CHECK(f.report.mismatch_index == 4);
            CHECK(f.report.stage == (enum owner_star_external_stage)i);
            CHECK(f.report.phase == OWNER_STAR_EXTERNAL_POST_CLOCK);
            for (j = 0; j < i; ++j) CHECK(f.report.raw[j] == f.words[j]);
            for (j = i; j < 4; ++j) CHECK(f.report.raw[j] == 0);
        }
}

static void clock_boundaries(void)
{
    struct fixture f;
    unsigned int k, sign, i;
    for (k = 0; k < 9; ++k) {
        for (sign = 0; sign < 2; ++sign) {
            init(&f);
            f.clock_rc[k] = sign ? 9 : -5;
            run(&f, 1000, OWNER_STAR_EXTERNAL_CLOCK_ERROR);
            CHECK(f.clocks == k + 1 && f.reads == (k + 1) / 2);
            CHECK(f.report.valid_mask == (1u << f.reads) - 1u);
            CHECK(f.report.read_completions == f.reads);
            CHECK(f.report.clock_error == f.clock_rc[k] && !f.report.io_error);
            CHECK(f.report.time_valid == (k != 0));
            CHECK(f.report.last_ns == (k ? f.times[k - 1] : 0));
            CHECK(f.report.stage == (enum owner_star_external_stage)(k / 2));
            CHECK(f.report.phase == (k == 8 ? OWNER_STAR_EXTERNAL_FINISH_CLOCK :
                  (k & 1u ? OWNER_STAR_EXTERNAL_POST_CLOCK : OWNER_STAR_EXTERNAL_PRE_CLOCK)));
            for (i = 0; i < f.reads; ++i) CHECK(f.report.raw[i] == f.words[i]);
        }
        init(&f);
        f.times[k] = 1000;
        run(&f, 1000, OWNER_STAR_EXTERNAL_DEADLINE);
        CHECK(f.clocks == k + 1 && f.reads == (k + 1) / 2);
        CHECK(f.report.valid_mask == (1u << f.reads) - 1u);
        CHECK(f.report.last_ns == 1000 && !f.report.clock_error);
        if (!k) CHECK(f.report.first_ns == 1000 && !f.report.elapsed_ns);
        if (k) {
            init(&f);
            f.times[k] = f.times[k - 1] - 1;
            run(&f, 1000, OWNER_STAR_EXTERNAL_TIME_BACKWARD);
            CHECK(f.clocks == k + 1 && f.reads == (k + 1) / 2);
            CHECK(f.report.last_ns == f.times[k - 1] && !f.report.clock_error);
            CHECK(f.report.valid_mask == (1u << f.reads) - 1u);
        }
    }
    init(&f);
    for (k = 0; k < 9; ++k) f.times[k] = 0;
    run(&f, 1, OWNER_STAR_EXTERNAL_BITS_MATCHED);
    CHECK(f.report.time_valid && !f.report.elapsed_ns && !f.report.first_ns);
    init(&f);
    for (k = 0; k < 9; ++k) f.times[k] = UINT64_MAX - 1;
    run(&f, UINT64_MAX, OWNER_STAR_EXTERNAL_BITS_MATCHED);
    CHECK(f.report.first_ns == UINT64_MAX - 1 && !f.report.elapsed_ns);
    init(&f);
    f.times[0] = UINT64_MAX - 1;
    f.times[1] = 0;
    run(&f, UINT64_MAX, OWNER_STAR_EXTERNAL_TIME_BACKWARD);
    CHECK(f.report.valid_mask == 1 && f.report.last_ns == UINT64_MAX - 1);
    init(&f);
    f.times[0] = UINT64_MAX;
    run(&f, UINT64_MAX, OWNER_STAR_EXTERNAL_DEADLINE);
    CHECK(!f.reads && f.report.time_valid);
    init(&f);
    run(&f, 99, OWNER_STAR_EXTERNAL_DEADLINE);
    CHECK(!f.reads && f.clocks == 1);
}

static void competing_failures(void)
{
    struct fixture f;
    unsigned int i, failure;
    for (i = 0; i < 4; ++i) for (failure = 0; failure < 3; ++failure) {
        unsigned int post = 2 * i + 1;
        enum owner_star_external_result expected;
        init(&f);
        f.read_rc[i] = -77;
        f.failed_read_writes = 1;
        if (!failure) { f.clock_rc[post] = 8; expected = OWNER_STAR_EXTERNAL_CLOCK_ERROR; }
        else if (failure == 1) { f.times[post] = 1000; expected = OWNER_STAR_EXTERNAL_DEADLINE; }
        else { f.times[post] = 0; expected = OWNER_STAR_EXTERNAL_TIME_BACKWARD; }
        run(&f, 1000, expected);
        CHECK(f.report.io_error == -77);
        CHECK(f.report.clock_error == (!failure ? 8 : 0));
        CHECK(f.report.valid_mask == (1u << i) - 1u);
        CHECK(f.reads == i + 1 && f.clocks == post + 1);
    }
    /* A successful mismatching read is still evidence when timing fails. */
    init(&f);
    f.words[0] = 0;
    f.times[1] = 1000;
    run(&f, 1000, OWNER_STAR_EXTERNAL_DEADLINE);
    CHECK(f.report.valid_mask == 1 && f.report.raw[0] == 0);
    CHECK(f.report.mismatch_index == 4);
}

static void invalid_and_spent(void)
{
    struct fixture f;
    unsigned int which;
    for (which = 0; which < 9; ++which) {
        struct owner_star_external_request *request;
        struct owner_star_external_ops *ops;
        struct owner_star_external_report *report;
        unsigned int initial;
        uint64_t deadline = 1000;
        enum owner_star_external_result expected = OWNER_STAR_EXTERNAL_INVALID;
        init(&f);
        request = &f.request; ops = &f.ops; report = &f.report;
        if (which == 0) request = NULL;
        if (which == 1) ops = NULL;
        if (which == 2) report = NULL;
        if (which == 3) f.ops.read32 = NULL;
        if (which == 4) f.ops.now_ns = NULL;
        if (which == 5) deadline = 0;
        if (which == 6 || which == 7) {
            f.request.consumed = which == 6 ? 1u : 0xffffffffu;
            expected = OWNER_STAR_EXTERNAL_SPENT;
        }
        if (which == 8) { f.request.consumed = 1; deadline = 0; }
        initial = f.request.consumed;
        ++cases;
        CHECK(owner_star_external_observe_once(request, ops, deadline, report) == expected);
        CHECK(f.request.consumed == initial && !f.events);
        CHECK(!memcmp(&f.report, &f.untouched, sizeof(f.report)));
    }
}

int main(void)
{
    successes_and_predicates();
    io_failures();
    clock_boundaries();
    competing_failures();
    invalid_and_spent();
    printf("PASS: %u scenarios, %u checks; fixed callback order, no hardware backend\n", cases, checks);
    return 0;
}
