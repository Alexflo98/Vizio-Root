/* SPDX-License-Identifier: MIT
 * Synthetic byte/register observations only. No device, IO or candidate code.
 * Link this file with usb_controller_snapshot.c; do not include implementation.
 */
#include "usb_controller_snapshot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct owner_usb_controller_snapshot s, saved_s;
static struct owner_usb_controller_decoded out, saved_out;
static unsigned int cases, checks;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "line %u: %s (case %u)\n", __LINE__, #x, cases); exit(1); \
} } while (0)

static void put(unsigned int offset, uint32_t value)
{
    unsigned int i;
    for (i = 0; i < 4; ++i)
        s.private_bytes[offset + i] = (uint8_t)(value >> (8 * i));
}

static unsigned int endpoint(unsigned int tx, unsigned int ep)
{
    return 0x19c + 0x264 * tx + 0x44 * ep;
}

static void fixture(unsigned int qmu)
{
    unsigned int i, tx, ep, off;
    memset(&s, 0, sizeof(s));
    memset(&out, 0xa5, sizeof(out));
    s.private_address = 0x81200000;
    s.device_address = 0x81400000;
    s.expected_profile = qmu ? OWNER_USB_SEQUENCE_QMU7 : OWNER_USB_SEQUENCE_DMA8;
    s.private_valid = 1;
    s.control_valid_mask = 0xff;
    s.private_bytes[0] = 1;
    put(0x188, s.private_address);
    s.private_bytes[0x18c] = qmu ? 7 : 8;
    put(0x190, OWNER_USB_SNAPSHOT_REGISTERS);
    s.private_bytes[0x672] = s.private_bytes[0x673] = 9;
    s.private_bytes[0x678] = (uint8_t)qmu;
    for (i = 0; i < 8; ++i) {
        /* Released rows and inactive controls can contain stale nonzero data. */
        memset(s.private_bytes + 0x88 + 0x20 * i, 0xa7, 0x20);
        s.control[i] = 0xfffffffeu;
    }
    for (tx = 0; tx < 2; ++tx)
        for (ep = 0; ep < 9; ++ep) {
            off = endpoint(tx, ep);
            s.private_bytes[off] = (uint8_t)ep;
            s.private_bytes[off + 1] = (uint8_t)tx;
            s.private_bytes[off + 0x38] = 0xff; /* Stale software QMU flags. */
            put(off + 8, 0xfedcba98); /* Record, never walk. */
        }
    if (!qmu)
        return;
    s.qmu_config_valid = s.qmu_enable_valid = 1;
    s.qmu_csr_valid_mask = 0x1f;
    s.qmu_config = 0x70;
    put(0x6f8, s.device_address);
    for (i = 0; i < 5; ++i) {
        off = 0x680 + 0x18 * i;
        put(off, 0x82000000 + 0x3000 * i);
        put(off + 4, 0x22000000 + 0x3000 * i);
        put(off + 8, 0x13f);
        put(off + 0xc, 0);
        put(off + 0x10, 0x20);
        put(off + 0x14, 0x140);
    }
}

static void occupy(unsigned int channel, unsigned int tx, unsigned int ep,
                   unsigned int status, unsigned int enabled)
{
    unsigned int off = 0x88 + 0x20 * channel;
    s.private_bytes[0x18d] |= (uint8_t)(1u << channel);
    put(off, s.private_address + 0x88);
    put(off + 4, 0xfedcba98);
    put(off + 8, 0xffffffffu); /* Not an inferred allocation bound. */
    put(off + 0xc, 0xffffffffu);
    put(off + 0x14, status);
    s.private_bytes[off + 0x19] = (uint8_t)channel;
    s.private_bytes[off + 0x1a] = (uint8_t)ep;
    s.private_bytes[off + 0x1c] = (uint8_t)tx;
    put(endpoint(tx, ep) + 0x24, s.private_address + off);
    s.control[channel] = enabled ? (1u | (tx << 1) | (ep << 4)) : 0xfffffffeu;
}

static void decode(enum owner_usb_snapshot_result expected, unsigned int polls)
{
    ++cases;
    saved_s = s;
    CHECK(owner_usb_controller_snapshot_decode(&s, polls, &out) == expected);
    CHECK(out.result == expected);
    CHECK(!memcmp(&s, &saved_s, sizeof(s)));
    if (expected < 0) {
        CHECK(!out.complete && !out.plan_valid && !out.operation_count);
    } else {
        CHECK(out.complete == 1);
        CHECK(out.channels_valid_mask == 0xff);
        CHECK(out.endpoints_valid_mask[0] == 0x1ff);
        CHECK(out.endpoints_valid_mask[1] == 0x1ff);
        CHECK(out.controller.slot == 1);
        CHECK(out.controller.profile == s.expected_profile);
        CHECK(out.operation_count <= OWNER_USB_SNAPSHOT_MAX_OPERATIONS);
        CHECK(out.plan_valid == (expected == OWNER_USB_SNAPSHOT_READY));
        CHECK(!!out.operation_count == out.plan_valid);
        if (s.expected_profile == OWNER_USB_SEQUENCE_QMU7) {
            CHECK(out.queues_valid_mask == 0x1f && out.rings_valid_mask == 0x1f);
            CHECK(out.qmu_selector == 7);
        } else {
            CHECK(!out.queues_valid_mask && !out.rings_valid_mask);
        }
    }
}

static void successes(void)
{
    unsigned int i, tx, ep, status, enabled, bits, op;
    fixture(0);
    /* Non-QMU data values are not observed or interpreted when validity is0. */
    s.qmu_enable = 0xffffffffu;
    s.qmu_config = 0xffff;
    put(0x6f8, 0);
    decode(OWNER_USB_SNAPSHOT_EMPTY, 1);
    fixture(1);
    /* Reserved channel7 is never assigned ordinary endpoint/enable semantics. */
    s.control[7] = 1;
    decode(OWNER_USB_SNAPSHOT_EMPTY, 128);
    for (i = 0; i < 8; ++i)
        for (tx = 0; tx < 2; ++tx)
            for (enabled = 0; enabled < 2; ++enabled) {
                fixture(0);
                occupy(i, tx, i + 1, i % 6, enabled);
                decode(OWNER_USB_SNAPSHOT_READY, 17);
                CHECK(out.operation_count == 1);
                CHECK(out.operations[0].kind == OWNER_USB_SEQUENCE_DMA_ABORT);
                CHECK(out.operations[0].channel == i && out.operations[0].endpoint == i + 1);
                CHECK((unsigned int)out.operations[0].direction == tx);
                CHECK(out.operations[0].tx_debug_scan == 1 && !out.operations[0].max_polls);
                CHECK(out.channels[i].status == i % 6 && out.channels[i].enabled == enabled);
            }
    for (status = 0; status < 6; ++status) {
        fixture(0);
        occupy(0, 0, 1, status, 0);
        decode(OWNER_USB_SNAPSHOT_READY, 1);
    }
    fixture(0);
    for (i = 0; i < 8; ++i)
        occupy(i, 0, i + 1, 0, 1);
    decode(OWNER_USB_SNAPSHOT_READY, 128);
    CHECK(out.operation_count == 8);
    for (i = 0; i < 8; ++i)
        CHECK(out.operations[i].channel == i);
    fixture(0);
    occupy(0, 0, 8, 0, 1);
    occupy(1, 1, 8, 0, 1);
    decode(OWNER_USB_SNAPSHOT_READY, 1); /* Opposite directions are distinct. */
    fixture(0);
    s.private_bytes[0x672] = s.private_bytes[0x673] = 1;
    memset(s.private_bytes + endpoint(0, 8), 0, 2);
    decode(OWNER_USB_SNAPSHOT_EMPTY, 1); /* Unreferenced row identity can stale. */
    for (bits = 0; bits < 32; ++bits) {
        fixture(1);
        s.qmu_enable = ((bits & 15) << 16) | ((bits >> 4) & 1);
        for (i = 0; i < 5; ++i)
            s.qmu_csr[i] = (bits & (1u << i)) ? 0x8000 : 0;
        decode(bits ? OWNER_USB_SNAPSHOT_READY : OWNER_USB_SNAPSHOT_EMPTY, 11);
        op = 0;
        for (i = 0; i < 5; ++i)
            if (bits & (1u << i)) {
                CHECK(out.operations[op].kind == OWNER_USB_SEQUENCE_QMU_STOP);
                CHECK(out.operations[op].endpoint == (i == 4 ? 1u : i + 1));
                CHECK((unsigned int)out.operations[op].direction == (i == 4));
                CHECK(out.operations[op].max_polls == 11);
                CHECK(!out.operations[op].channel && !out.operations[op].tx_debug_scan);
                ++op;
            }
        CHECK(out.operation_count == op);
    }
    fixture(1);
    s.qmu_enable = 0x000f0001; /* Enabled yet inactive must still be selected. */
    s.private_bytes[0x678] = 255;
    s.qmu_config = 0xff7f; /* Only the selected channel nibble is bound. */
    for (i = 0; i < 7; ++i)
        occupy(i, i >= 4, i < 4 ? i + 5 : i - 2, 0, 0);
    decode(OWNER_USB_SNAPSHOT_READY, 128);
    CHECK(out.operation_count == 12);
    for (i = 0; i < 5; ++i)
        CHECK(!out.queues[i].active && out.queues[i].enabled);
    for (i = 0; i < 7; ++i)
        CHECK(out.operations[i + 5].channel == i);
    fixture(1);
    s.qmu_enable = 1; /* Ordinary RX1 and QMU TX1 are disjoint. */
    occupy(2, 0, 1, 0, 1);
    decode(OWNER_USB_SNAPSHOT_READY, 1);
    for (ep = 1; ep < 9; ++ep) {
        fixture(0);
        s.private_bytes[0x672] = (uint8_t)(ep + 1);
        occupy(0, 1, ep, 0, 1);
        decode(OWNER_USB_SNAPSHOT_READY, 1);
    }
    fixture(1);
    for (i = 0; i < 5; ++i) {
        put(0x680 + i * 0x18, 0x82000000 + i * 0x2800);
        put(0x684 + i * 0x18, 0x82000000 + i * 0x2800);
    }
    decode(OWNER_USB_SNAPSHOT_EMPTY, 1); /* Adjacent ranges; domains not translated. */
    fixture(0);
    s.private_address = 0xfffff8fc;
    put(0x188, s.private_address);
    occupy(7, 1, 8, 0, 1);
    decode(OWNER_USB_SNAPSHOT_READY, 1);
}

static void invalid_arguments(void)
{
    unsigned int i;
    fixture(0);
    saved_out = out;
    saved_s = s;
    ++cases;
    CHECK(owner_usb_controller_snapshot_decode(NULL, 1, &out) == OWNER_USB_SNAPSHOT_INVALID);
    CHECK(!memcmp(&out, &saved_out, sizeof(out)));
    CHECK(owner_usb_controller_snapshot_decode(&s, 1, NULL) == OWNER_USB_SNAPSHOT_INVALID);
    for (i = 0; i < 2; ++i) {
        ++cases;
        CHECK(owner_usb_controller_snapshot_decode(&s, i ? 129 : 0, &out) == OWNER_USB_SNAPSHOT_INVALID);
        CHECK(!memcmp(&out, &saved_out, sizeof(out)));
    }
    ++cases;
    CHECK(owner_usb_controller_snapshot_decode(&s, 1, (void *)&s) == OWNER_USB_SNAPSHOT_INVALID);
    CHECK(!memcmp(&s, &saved_s, sizeof(s)));
    ++cases;
    CHECK(owner_usb_controller_snapshot_decode(&s, 1, (void *)((char *)&s + 4)) == OWNER_USB_SNAPSHOT_INVALID);
    CHECK(!memcmp(&s, &saved_s, sizeof(s)));
    ++cases;
    CHECK(owner_usb_controller_snapshot_decode((void *)&out, 1, &out) == OWNER_USB_SNAPSHOT_INVALID);
    CHECK(!memcmp(&out, &saved_out, sizeof(out)));
    /* Wrapping storage intervals reject without dereferencing synthetic pointers. */
    ++cases;
    CHECK(owner_usb_controller_snapshot_decode((void *)(~0ul - 3), 1, &out) == OWNER_USB_SNAPSHOT_INVALID);
    CHECK(!memcmp(&out, &saved_out, sizeof(out)));
}

static void input_failures(void)
{
    unsigned int i, qmu;
    const uint32_t badbase[] = {0, 1, 0x81200002, 0xfffff900, 0xfffffffc};
    for (qmu = 0; qmu < 2; ++qmu) {
        for (i = 0; i < 8; ++i) {
            fixture(qmu);
            s.control_valid_mask &= ~(1u << i);
            decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
        }
        fixture(qmu); s.control_valid_mask = 0x1ff; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
        fixture(qmu); s.private_valid = 0; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
        fixture(qmu); s.private_valid = 2; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
        fixture(qmu); s.expected_profile = (enum owner_usb_sequence_profile)~0u;
        decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        for (i = 0; i < sizeof(badbase) / sizeof(badbase[0]); ++i) {
            fixture(qmu); s.private_address = badbase[i]; decode(OWNER_USB_SNAPSHOT_POINTER, 1);
        }
        fixture(qmu); s.device_address = 0; decode(OWNER_USB_SNAPSHOT_POINTER, 1);
        fixture(qmu); s.device_address |= 1; decode(OWNER_USB_SNAPSHOT_POINTER, 1);
        fixture(qmu); s.private_bytes[0] = 0; decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        fixture(qmu); put(0x188, s.private_address + 4); decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        fixture(qmu); put(0x190, OWNER_USB_SNAPSHOT_REGISTERS + 0x1000); decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        fixture(qmu); put(0x66c, 0x10); decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        for (i = 0; i < 2; ++i) {
            fixture(qmu); s.private_bytes[0x672 + i] = 0; decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
            fixture(qmu); s.private_bytes[0x672 + i] = 10; decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        }
        fixture(qmu); s.private_bytes[0x678] = !qmu; decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        for (i = 0; i < 10; ++i) {
            if (i == (qmu ? 7u : 8u)) continue;
            fixture(qmu); s.private_bytes[0x18c] = (uint8_t)i;
            decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
        }
    }
    for (i = 0; i < 5; ++i) {
        fixture(1); s.qmu_csr_valid_mask &= ~(1u << i); decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
    }
    fixture(1); s.qmu_csr_valid_mask = 0x3f; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
    for (i = 0; i < 3; i += 2) {
        fixture(1); s.qmu_config_valid = i; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
        fixture(1); s.qmu_enable_valid = i; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
    }
    fixture(0); s.qmu_csr_valid_mask = 1; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
    fixture(0); s.qmu_config_valid = 1; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
    fixture(0); s.qmu_enable_valid = 1; decode(OWNER_USB_SNAPSHOT_INCOMPLETE, 1);
    fixture(1); s.private_bytes[0x18d] = 0x80; decode(OWNER_USB_SNAPSHOT_PROFILE, 1);
    fixture(1); put(0x6f8, s.device_address + 4); decode(OWNER_USB_SNAPSHOT_POINTER, 1);
}

static void channel_failures(void)
{
    unsigned int i, off, k, tx;
    const unsigned int fields[] = {0x19, 0x1a, 0x1a, 0x1c};
    const unsigned int values[] = {255, 0, 9, 2};
    for (i = 0; i < 8; ++i) {
        off = 0x88 + 0x20 * i;
        fixture(0); s.control[i] = 0x11; decode(OWNER_USB_SNAPSHOT_ORPHAN, 1);
        CHECK(out.index == i && out.channels_valid_mask == ((1u << (i + 1)) - 1));
        fixture(0); s.control[i] = 0xffffffffu; decode(OWNER_USB_SNAPSHOT_CHANNEL, 1);
        for (k = 0; k < 4; ++k) {
            fixture(0); occupy(i, 0, 1, 0, 1);
            s.private_bytes[off + fields[k]] = (uint8_t)values[k];
            decode(OWNER_USB_SNAPSHOT_CHANNEL, 1);
        }
        fixture(0); occupy(i, 0, 1, 0, 1); put(off, s.private_address);
        decode(OWNER_USB_SNAPSHOT_CHANNEL, 1);
        fixture(0); occupy(i, 0, 1, 0, 1); put(off + 0x14, 6);
        decode(OWNER_USB_SNAPSHOT_CHANNEL, 1);
        fixture(0); occupy(i, 0, 1, 0, 1); s.control[i] = 0x21;
        decode(OWNER_USB_SNAPSHOT_CHANNEL, 1);
        fixture(0); occupy(i, 0, 1, 0, 1); s.control[i] = 0x13;
        decode(OWNER_USB_SNAPSHOT_CHANNEL, 1);
        for (tx = 0; tx < 2; ++tx) {
            fixture(0); occupy(i, tx, 8, 0, 1); s.private_bytes[tx ? 0x672 : 0x673] = 8;
            decode(OWNER_USB_SNAPSHOT_CHANNEL, 1);
        }
    }
    fixture(0); occupy(0, 0, 1, 0, 1); occupy(1, 0, 1, 0, 1);
    decode(OWNER_USB_SNAPSHOT_CONFLICT, 1);
    fixture(0); occupy(0, 1, 1, 0, 0); occupy(7, 1, 1, 0, 0);
    decode(OWNER_USB_SNAPSHOT_CONFLICT, 1);
}

static void endpoint_failures(void)
{
    unsigned int tx, ep, off, k;
    uint32_t bad[5];
    for (tx = 0; tx < 2; ++tx)
        for (ep = 1; ep < 9; ++ep) {
            off = endpoint(tx, ep);
            fixture(0); occupy(0, tx, ep, 0, 1); put(off + 0x24, 0);
            decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
            fixture(0); occupy(0, tx, ep, 0, 1); s.private_bytes[off] = 0;
            decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
            fixture(0); occupy(0, tx, ep, 0, 1); s.private_bytes[off + 1] = 2;
            decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
        }
    fixture(0);
    bad[0] = s.private_address + 0x84;
    bad[1] = s.private_address + 0x89;
    bad[2] = s.private_address + 0x188;
    bad[3] = s.private_address + 0xa8; /* In-range unused row. */
    bad[4] = 0xffffffffu;
    for (k = 0; k < 5; ++k) {
        fixture(0); occupy(0, 0, 1, 0, 1); put(endpoint(0, 1) + 0x24, bad[k]);
        decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
    }
    fixture(0); occupy(0, 0, 1, 0, 1); put(endpoint(1, 1) + 0x24, s.private_address + 0x88);
    decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1); /* Duplicate reverse direction. */
    fixture(0); occupy(0, 0, 1, 0, 1); put(endpoint(0, 2) + 0x24, s.private_address + 0x88);
    decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1); /* Duplicate reverse endpoint. */
    fixture(0); put(endpoint(0, 0) + 0x24, s.private_address + 0x88);
    decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
    fixture(0); s.private_bytes[0x673] = 2; put(endpoint(0, 8) + 0x24, s.private_address + 0x88);
    decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1); /* Out-of-config rows still scanned. */
    fixture(1); put(endpoint(0, 1) + 0x24, s.private_address + 0x168);
    decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1); /* Reserved channel backlink. */
}

static void qmu_failures(void)
{
    unsigned int i, tx, ep, bit;
    for (i = 0; i < 16; ++i) {
        if (i == 7) continue;
        fixture(1); s.qmu_config = (uint16_t)(i << 4); decode(OWNER_USB_SNAPSHOT_QMU, 1);
    }
    for (bit = 0; bit < 32; ++bit) {
        if ((1u << bit) & 0x000f0001) continue;
        fixture(1); s.qmu_enable = 1u << bit; decode(OWNER_USB_SNAPSHOT_QMU, 1);
    }
    for (i = 0; i < 5; ++i) {
        tx = i == 4; ep = tx ? 1 : i + 1;
        bit = tx ? 0 : 16 + i;
        fixture(1); s.qmu_csr[i] = 0x8000; decode(OWNER_USB_SNAPSHOT_QMU, 1);
        CHECK(out.index == i && out.queues_valid_mask == ((1u << (i + 1)) - 1));
        fixture(1); s.qmu_enable = 1u << bit; s.qmu_csr[i] = 0xffffffffu;
        decode(OWNER_USB_SNAPSHOT_QMU, 1);
        fixture(1); s.qmu_enable = 1u << bit; occupy(0, tx, ep, 0, 0);
        decode(OWNER_USB_SNAPSHOT_CONFLICT, 1);
        fixture(1); s.qmu_enable = 1u << bit; s.private_bytes[tx ? 0x672 : 0x673] = (uint8_t)ep;
        decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
        fixture(1); s.qmu_enable = 1u << bit; s.private_bytes[endpoint(tx, ep)] = 0;
        decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
        fixture(1); s.qmu_enable = 1u << bit; s.private_bytes[endpoint(tx, ep) + 1] = 2;
        decode(OWNER_USB_SNAPSHOT_ENDPOINT, 1);
    }
}

static void ring_failures(void)
{
    unsigned int i, j, k, off, domain;
    const unsigned int fields[] = {0, 0, 0, 4, 4, 4, 8, 0xc, 0x10, 0x14, 0x14};
    const uint32_t values[] = {0, 0x82000001, 0xffffd800, 0, 0x22000004, 0xffffffe0,
                              0x140, 0x140, 0x10, 0, 0x141};
    for (i = 0; i < 5; ++i) {
        off = 0x680 + 0x18 * i;
        for (k = 0; k < sizeof(fields) / sizeof(fields[0]); ++k) {
            fixture(1); put(off + fields[k], values[k]); decode(OWNER_USB_SNAPSHOT_RING, 1);
            CHECK(out.index == i && out.rings_valid_mask == ((1u << (i + 1)) - 1));
        }
        for (j = 0; j < i; ++j)
            for (domain = 0; domain < 2; ++domain) {
                fixture(1);
                put(off + domain * 4, (domain ? 0x22000000u : 0x82000000u) + 0x3000 * j);
                decode(OWNER_USB_SNAPSHOT_RING, 1);
                fixture(1);
                put(off + domain * 4, (domain ? 0x22000000u : 0x82000000u) + 0x3000 * j + 0x27e0);
                decode(OWNER_USB_SNAPSHOT_RING, 1);
            }
    }
}

int main(void)
{
    successes();
    invalid_arguments();
    input_failures();
    channel_failures();
    endpoint_failures();
    qmu_failures();
    ring_failures();
    printf("PASS %u cases / %u checks; fixed synthetic observations, no IO\n", cases, checks);
    return 0;
}
