/* SPDX-License-Identifier: MIT */
#include "usb_binding_prepare.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long cases, checks;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum event_kind { PIN, VERIFY, LOOKUP, LOCK, BIND, RESOURCE, MAP,
                  UNMAP, PUT_HCD, UNLOCK, PUT_DEVICE, UNPIN };
struct event { enum event_kind kind; unsigned int id; };
enum malformed {
    GOOD, NO_MODULE, NO_DEVICE, DUP_DEVICE, NO_HCD, DUP_HCD,
    NO_CONTROLLER, DUP_CONTROLLER, NO_REGS, DUP_REGS, WRONG_ID,
    WRONG_CHANNELS, WRONG_TX, WRONG_RX, WRONG_QMU, NO_MAP,
    SHORT_RESOURCE, LONG_RESOURCE, UNALIGNED_RESOURCE, WRAPPED_RESOURCE
};
static struct owner_usb_binding state;
static struct owner_usb_binding_ops ops;
static unsigned char module_token, map_token, device_tokens[2], hcd_tokens[2];
static unsigned char controller_tokens[2], register_tokens[2];
static struct {
    struct event events[64], undo[16];
    unsigned int event_count, undo_count, calls, fail_at, transfer_on_error;
    unsigned int module_refs, mapping_refs, device_refs[2], hcd_refs[2], locks[2];
    unsigned int verified, resource_validated, channels8, bad_id;
    enum malformed bad;
    int error;
} m;

static unsigned int device_id(void *p)
{
    CHECK(p == &device_tokens[0] || p == &device_tokens[1]);
    return p == &device_tokens[1];
}
static unsigned int hcd_id(void *p)
{
    CHECK(p == &hcd_tokens[0] || p == &hcd_tokens[1]);
    return p == &hcd_tokens[1];
}
static void event(enum event_kind kind, unsigned int id)
{
    CHECK(m.event_count < 64);
    m.events[m.event_count].kind = kind;
    m.events[m.event_count++].id = id;
}
static int acquire(enum event_kind kind, unsigned int id)
{
    CHECK(state.phase == OWNER_USB_BINDING_PREPARING);
    CHECK(state.current_id == id);
    event(kind, id); ++m.calls;
    return m.calls == m.fail_at ? m.error : 0;
}
static void expect_release(enum event_kind kind, unsigned int id)
{
    CHECK(m.undo_count < 16);
    m.undo[m.undo_count].kind = kind;
    m.undo[m.undo_count++].id = id;
}
static void release_event(enum event_kind kind, unsigned int id)
{
    CHECK(state.phase == OWNER_USB_BINDING_PREPARING || state.phase == OWNER_USB_BINDING_HELD);
    CHECK(m.module_refs == 1 && m.undo_count);
    --m.undo_count;
    CHECK(m.undo[m.undo_count].kind == kind && m.undo[m.undo_count].id == id);
    event(kind, id);
}
static int pin(void *c, void **out)
{
    int rc;
    CHECK(c == &m && !*out && state.stage == OWNER_USB_BINDING_MODULE_PIN);
    rc = acquire(PIN, 2);
    if ((!rc || m.transfer_on_error) && m.bad != NO_MODULE) {
        *out = &module_token; ++m.module_refs; expect_release(UNPIN, 2);
    }
    return rc;
}
static int verify(void *c, void *module)
{
    int rc;
    CHECK(c == &m && module == &module_token && m.module_refs == 1);
    CHECK(state.stage == OWNER_USB_BINDING_MODULE_PROFILE);
    rc = acquire(VERIFY, 2); if (!rc) m.verified = 1;
    return rc;
}
static int lookup(void *c, unsigned int id, void **out)
{
    unsigned int actual = m.bad == DUP_DEVICE && id == 1 ? 0 : id;
    int rc;
    CHECK(c == &m && id < 2 && !*out && m.module_refs == 1 && m.verified);
    CHECK(state.expected_mask & (1u << id));
    CHECK(state.stage == OWNER_USB_BINDING_DEVICE_LOOKUP);
    rc = acquire(LOOKUP, id);
    if ((!rc || m.transfer_on_error) && !(m.bad == NO_DEVICE && id == m.bad_id)) {
        *out = &device_tokens[actual]; ++m.device_refs[actual];
        expect_release(PUT_DEVICE, actual);
    }
    return rc;
}
static int lock_device(void *c, void *device)
{
    unsigned int id = device_id(device);
    int rc;
    CHECK(c == &m && m.device_refs[id] == 1 && !m.locks[id] && m.verified);
    CHECK(state.stage == OWNER_USB_BINDING_DEVICE_LOCK);
    rc = acquire(LOCK, id);
    if (!rc) { m.locks[id] = 1; expect_release(UNLOCK, id); }
    return rc;
}
static int bind(void *c, void *module, void *device, unsigned int id, void **out,
                struct owner_usb_binding_observation *o)
{
    unsigned int actual = m.bad == DUP_HCD && id == 1 ? 0 : id;
    int rc;
    CHECK(c == &m && module == &module_token && m.module_refs == 1 && m.verified);
    CHECK(device_id(device) == id && m.locks[id] && !*out);
    CHECK(state.stage == OWNER_USB_BINDING_HCD_PROFILE);
    rc = acquire(BIND, id);
    o->id = id; o->ordinary_channels = m.channels8 ? 8 : 7;
    o->qmu_supported = !m.channels8; o->tx_endpoints = o->rx_endpoints = 9;
    o->controller = &controller_tokens[id]; o->stock_regs = &register_tokens[id];
    if (id == m.bad_id) switch (m.bad) {
    case NO_CONTROLLER: o->controller = NULL; break;
    case DUP_CONTROLLER: o->controller = &controller_tokens[0]; break;
    case NO_REGS: o->stock_regs = NULL; break;
    case DUP_REGS: o->stock_regs = &register_tokens[0]; break;
    case WRONG_ID: o->id = id ^ 1u; break;
    case WRONG_CHANNELS: o->ordinary_channels = m.channels8 ? 7 : 8; break;
    case WRONG_TX: o->tx_endpoints = 8; break;
    case WRONG_RX: o->rx_endpoints = 10; break;
    case WRONG_QMU: o->qmu_supported = ~0u; break;
    default: break;
    }
    if ((!rc || m.transfer_on_error) && !(m.bad == NO_HCD && id == m.bad_id)) {
        *out = &hcd_tokens[actual]; ++m.hcd_refs[actual]; expect_release(PUT_HCD, actual);
    }
    return rc;
}
static int resource(void *c, void *module, struct owner_usb_binding_resource *r)
{
    int rc;
    unsigned int i;
    CHECK(c == &m && module == &module_token && m.verified && m.module_refs == 1);
    CHECK(state.stage == OWNER_USB_BINDING_RESOURCE);
    for (i = 0; i < 2; ++i) if (state.expected_mask & (1u << i))
        CHECK(m.locks[i] && m.device_refs[i] && m.hcd_refs[i]);
    rc = acquire(RESOURCE, 2);
    r->start = 0xf0050000ull; r->bytes = OWNER_USB_BINDING_MAC_BYTES;
    if (m.bad == SHORT_RESOURCE) --r->bytes;
    if (m.bad == LONG_RESOURCE) ++r->bytes;
    if (m.bad == UNALIGNED_RESOURCE) ++r->start;
    if (m.bad == WRAPPED_RESOURCE) r->start = ~0ull - 0x1fffull;
    if (!rc) m.resource_validated = 1;
    return rc;
}
static int map(void *c, const struct owner_usb_binding_resource *r, void **out)
{
    int rc;
    CHECK(c == &m && m.module_refs == 1 && m.resource_validated && !*out);
    CHECK(r == &state.resource && r->start == 0xf0050000ull && r->bytes == 0x4000);
    CHECK(state.stage == OWNER_USB_BINDING_MAP);
    rc = acquire(MAP, 2);
    if ((!rc || m.transfer_on_error) && m.bad != NO_MAP) {
        *out = &map_token; ++m.mapping_refs; expect_release(UNMAP, 2);
    }
    return rc;
}
static void unmap(void *c, void *mapping)
{
    CHECK(c == &m && mapping == &map_token && m.mapping_refs == 1);
    release_event(UNMAP, 2); --m.mapping_refs;
}
static void put_hcd(void *c, void *hcd)
{
    unsigned int id = hcd_id(hcd);
    CHECK(c == &m && m.hcd_refs[id] > 0);
    CHECK(m.undo_count >= 2 && m.undo[m.undo_count-2].kind == UNLOCK);
    CHECK(m.locks[m.undo[m.undo_count-2].id] == 1);
    release_event(PUT_HCD, id); --m.hcd_refs[id];
}
static void unlock_device(void *c, void *device)
{
    unsigned int id = device_id(device);
    CHECK(c == &m && m.locks[id] == 1 && m.device_refs[id] > 0);
    release_event(UNLOCK, id); m.locks[id] = 0;
}
static void put_device(void *c, void *device)
{
    unsigned int id = device_id(device);
    CHECK(c == &m && m.device_refs[id] > 0);
    release_event(PUT_DEVICE, id); --m.device_refs[id];
}
static void unpin(void *c, void *module)
{
    CHECK(c == &m && module == &module_token && m.module_refs == 1);
    CHECK(!m.mapping_refs && !m.device_refs[0] && !m.device_refs[1]);
    CHECK(!m.hcd_refs[0] && !m.hcd_refs[1] && !m.locks[0] && !m.locks[1]);
    release_event(UNPIN, 2); --m.module_refs;
}
static void init(void)
{
    struct owner_usb_binding_ops initial = {
        &m, pin, verify, lookup, lock_device, bind, resource, map,
        unmap, put_hcd, unlock_device, put_device, unpin
    };
    memset(&m, 0, sizeof(m)); memset(&state, 0, sizeof(state));
    ops = initial; m.error = -123; m.bad_id = 1;
}
static void empty(void)
{
    CHECK(!m.undo_count && !m.module_refs && !m.mapping_refs);
    CHECK(!m.device_refs[0] && !m.device_refs[1] && !m.hcd_refs[0] && !m.hcd_refs[1]);
    CHECK(!m.locks[0] && !m.locks[1]);
    CHECK(!state.module && !state.mapping && !state.devices[0].device && !state.devices[1].device);
    CHECK(!state.devices[0].hcd && !state.devices[1].hcd);
    CHECK(!state.devices[0].locked && !state.devices[1].locked);
}
static void spent(unsigned int mask)
{
    struct owner_usb_binding before = state;
    unsigned int n = m.event_count;
    CHECK(owner_usb_binding_prepare(&state, &ops, mask) == OWNER_USB_BINDING_SPENT);
    CHECK(m.event_count == n && !memcmp(&before, &state, sizeof(state)));
}
static void refused_end_calls(int release_result)
{
    struct owner_usb_binding before = state;
    unsigned int n = m.event_count;
    CHECK(owner_usb_binding_release_preterminal(&state) == release_result);
    CHECK(owner_usb_binding_retain_for_terminal(&state) == OWNER_USB_BINDING_SPENT);
    CHECK(m.event_count == n && !memcmp(&before, &state, sizeof(state)));
}
static void successful_lifetimes(void)
{
    unsigned int mask, channels8;
    for (mask = 1; mask <= 3; ++mask) for (channels8 = 0; channels8 < 2; ++channels8) {
        unsigned int n;
        init(); m.channels8 = channels8;
        CHECK(owner_usb_binding_prepare(&state, &ops, mask) == 0);
        CHECK(state.phase == OWNER_USB_BINDING_HELD && state.result == 0 && !state.callback_error);
        CHECK(state.expected_mask == mask && state.current_id == 2 && state.stage == OWNER_USB_BINDING_MAP);
        CHECK(m.calls == (mask == 3 ? 10u : 7u) && m.module_refs == 1 && m.mapping_refs == 1);
        CHECK(m.locks[0] == !!(mask & 1) && m.locks[1] == !!(mask & 2));
        CHECK(m.events[0].kind == PIN && m.events[1].kind == VERIFY);
        CHECK(m.events[2].kind == LOOKUP && m.events[2].id == (mask & 1 ? 0u : 1u));
        if (mask == 3) CHECK(m.events[5].kind == LOOKUP && m.events[5].id == 1);
        spent(mask); n = m.event_count;
        /* Retained cleanup uses the admitted operations, not a mutable table. */
        memset(&ops, 0, sizeof(ops));
        CHECK(owner_usb_binding_release_preterminal(&state) == 0);
        CHECK(state.phase == OWNER_USB_BINDING_RELEASED && m.event_count > n);
        CHECK(m.events[n].kind == UNMAP && m.events[m.event_count-1].kind == UNPIN);
        CHECK(state.resource.start == 0xf0050000ull && state.resource.bytes == 0x4000);
        CHECK(state.devices[mask & 1 ? 0 : 1].observed.ordinary_channels == (channels8 ? 8u : 7u));
        empty(); refused_end_calls(OWNER_USB_BINDING_SPENT); ++cases;
    }
    init(); CHECK(owner_usb_binding_prepare(&state, &ops, 3) == 0);
    {
        struct owner_usb_binding before = state;
        unsigned int n = m.event_count;
        CHECK(owner_usb_binding_retain_for_terminal(&state) == 0);
        CHECK(state.phase == OWNER_USB_BINDING_TERMINAL && m.event_count == n);
        before.phase = OWNER_USB_BINDING_TERMINAL;
        CHECK(!memcmp(&before, &state, sizeof(state)));
        refused_end_calls(OWNER_USB_BINDING_TERMINAL_REFUSED); spent(3);
        CHECK(m.module_refs == 1 && m.mapping_refs == 1 && m.undo_count == 8);
        CHECK(m.hcd_refs[0] && m.hcd_refs[1] && m.locks[0] && m.locks[1]);
    }
    ++cases; /* Intentionally retained model resources; no cleanup callback. */
}
static void acquisition_errors(void)
{
    unsigned int mask, position, partial, positive;
    for (mask = 1; mask <= 3; ++mask)
        for (position = 1; position <= (mask == 3 ? 10u : 7u); ++position)
            for (partial = 0; partial < 2; ++partial)
                for (positive = 0; positive < 2; ++positive) {
                    enum event_kind stage;
                    init(); m.fail_at = position; m.transfer_on_error = partial;
                    m.error = positive ? 71 : -123;
                    CHECK(owner_usb_binding_prepare(&state, &ops, mask) == OWNER_USB_BINDING_CALLBACK_ERROR);
                    CHECK(state.phase == OWNER_USB_BINDING_FAILED && state.callback_error == m.error);
                    CHECK(m.calls == position && m.event_count >= position);
                    stage = m.events[position-1].kind;
                    CHECK(state.stage == (enum owner_usb_binding_stage)(stage + 1));
                    CHECK(state.current_id == m.events[position-1].id);
                    if (stage == VERIFY) CHECK(!m.verified);
                    if (position <= 2) CHECK(m.events[0].kind == PIN);
                    empty(); spent(mask); refused_end_calls(OWNER_USB_BINDING_SPENT);
                    ++cases;
                }
}
static void malformed_outputs(void)
{
    unsigned int bad, id, variants;
    for (bad = NO_MODULE; bad <= WRAPPED_RESOURCE; ++bad) {
        variants = (bad == NO_DEVICE || bad == NO_HCD ||
            (bad >= NO_CONTROLLER && bad <= WRONG_QMU &&
             bad != DUP_CONTROLLER && bad != DUP_REGS)) ? 2 : 1;
        for (id = 0; id < variants; ++id) {
            init(); m.bad = (enum malformed)bad;
            m.bad_id = variants == 2 ? id : 1;
            CHECK(owner_usb_binding_prepare(&state, &ops, 3) == OWNER_USB_BINDING_BAD_OBSERVATION);
            CHECK(state.phase == OWNER_USB_BINDING_FAILED && state.callback_error == 0);
            CHECK(state.result == OWNER_USB_BINDING_BAD_OBSERVATION);
            if (bad == DUP_DEVICE) {
                CHECK(m.calls == 6 && state.stage == OWNER_USB_BINDING_DEVICE_LOOKUP);
                CHECK(m.events[6].kind == PUT_DEVICE && m.events[6].id == 0);
            }
            if (bad == DUP_HCD) {
                CHECK(m.calls == 8 && state.stage == OWNER_USB_BINDING_HCD_PROFILE);
                CHECK(m.events[8].kind == PUT_HCD && m.events[8].id == 0);
            }
            empty(); spent(3); refused_end_calls(OWNER_USB_BINDING_SPENT); ++cases;
        }
    }
}
static void invalid_arguments(void)
{
    unsigned int i;
    for (i = 0; i < 18; ++i) {
        struct owner_usb_binding before, *s;
        struct owner_usb_binding_ops *o;
        unsigned int mask = 3;
        init(); s = &state; o = &ops;
        memset(&state, 0xa5, sizeof(state)); state.phase = OWNER_USB_BINDING_FRESH;
        before = state;
        switch (i) {
        case 0: s = NULL; break;
        case 1: o = NULL; break;
        case 2: mask = 0; break;
        case 3: mask = 4; break;
        case 4: mask = ~0u; break;
        case 5: o->pin_module = NULL; break;
        case 6: o->verify_module = NULL; break;
        case 7: o->lookup_device = NULL; break;
        case 8: o->trylock_device = NULL; break;
        case 9: o->bind_hcd = NULL; break;
        case 10: o->validate_resource = NULL; break;
        case 11: o->map_resource = NULL; break;
        case 12: o->unmap = NULL; break;
        case 13: o->put_hcd = NULL; break;
        case 14: o->unlock_device = NULL; break;
        case 15: o->put_device = NULL; break;
        case 16: o->unpin_module = NULL; break;
        case 17: mask = 0x80000001u; break;
        }
        CHECK(owner_usb_binding_prepare(s, o, mask) == OWNER_USB_BINDING_INVALID);
        CHECK(!m.event_count && !memcmp(&before, &state, sizeof(state)));
        ++cases;
    }
    init(); refused_end_calls(OWNER_USB_BINDING_SPENT);
    CHECK(owner_usb_binding_release_preterminal(NULL) == OWNER_USB_BINDING_INVALID);
    CHECK(owner_usb_binding_retain_for_terminal(NULL) == OWNER_USB_BINDING_INVALID);
    CHECK(!m.event_count); ++cases;
}
int main(void)
{
    invalid_arguments(); successful_lifetimes(); acquisition_errors(); malformed_outputs();
    printf("PASS %lu cases / %lu checks\n", cases, checks);
    return 0;
}
