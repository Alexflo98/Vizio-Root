/* SPDX-License-Identifier: MIT */
#include "usb_binding_prepare.h"

static void release_owned(struct owner_usb_binding *s)
{
    int id;
    void *c = s->ops.context;
    if (s->mapping) { s->ops.unmap(c, s->mapping); s->mapping = 0; }
    for (id = 1; id >= 0; --id) {
        struct owner_usb_binding_device *d = &s->devices[id];
        if (d->hcd) { s->ops.put_hcd(c, d->hcd); d->hcd = 0; }
        if (d->locked) { s->ops.unlock_device(c, d->device); d->locked = 0; }
        if (d->device) { s->ops.put_device(c, d->device); d->device = 0; }
    }
    if (s->module) { s->ops.unpin_module(c, s->module); s->module = 0; }
}

static enum owner_usb_binding_result failed(struct owner_usb_binding *s, int rc)
{
    s->callback_error = rc;
    s->result = rc ? OWNER_USB_BINDING_CALLBACK_ERROR : OWNER_USB_BINDING_BAD_OBSERVATION;
    release_owned(s);
    s->phase = OWNER_USB_BINDING_FAILED;
    return s->result;
}

static int valid_ops(const struct owner_usb_binding_ops *o)
{
    return o && o->pin_module && o->verify_module && o->lookup_device &&
        o->trylock_device && o->bind_hcd && o->validate_resource && o->map_resource &&
        o->unmap && o->put_hcd && o->unlock_device && o->put_device && o->unpin_module;
}

enum owner_usb_binding_result owner_usb_binding_prepare(struct owner_usb_binding *s,
    const struct owner_usb_binding_ops *ops, unsigned int expected_mask)
{
    unsigned int id;
    int rc;
    void *c;
    if (!s || !valid_ops(ops) || !expected_mask || (expected_mask & ~OWNER_USB_BINDING_ID_MASK))
        return OWNER_USB_BINDING_INVALID;
    if (s->phase != OWNER_USB_BINDING_FRESH) return OWNER_USB_BINDING_SPENT;
    s->phase = OWNER_USB_BINDING_PREPARING;
    s->ops = *ops; s->expected_mask = expected_mask; s->current_id = 2;
    c = s->ops.context;
    s->stage = OWNER_USB_BINDING_MODULE_PIN;
    rc = s->ops.pin_module(c, &s->module);
    if (rc || !s->module) return failed(s, rc);
    s->stage = OWNER_USB_BINDING_MODULE_PROFILE;
    rc = s->ops.verify_module(c, s->module);
    if (rc) return failed(s, rc);
    for (id = 0; id < 2; ++id) {
        struct owner_usb_binding_device *d = &s->devices[id];
        struct owner_usb_binding_observation *o = &d->observed;
        if (!(expected_mask & (1u << id))) continue;
        s->current_id = id;
        s->stage = OWNER_USB_BINDING_DEVICE_LOOKUP;
        rc = s->ops.lookup_device(c, id, &d->device);
        if (rc || !d->device || (id && d->device == s->devices[0].device))
            return failed(s, rc);
        s->stage = OWNER_USB_BINDING_DEVICE_LOCK;
        rc = s->ops.trylock_device(c, d->device);
        if (rc) return failed(s, rc);
        d->locked = 1;
        s->stage = OWNER_USB_BINDING_HCD_PROFILE;
        rc = s->ops.bind_hcd(c, s->module, d->device, id, &d->hcd, o);
        if (rc || !d->hcd || !o->controller || !o->stock_regs || o->id != id ||
            o->qmu_supported > 1 || o->ordinary_channels != (o->qmu_supported ? 7u : 8u) ||
            o->tx_endpoints != 9 || o->rx_endpoints != 9 ||
            (id && s->devices[0].hcd &&
             (d->hcd == s->devices[0].hcd || o->controller == s->devices[0].observed.controller ||
              o->stock_regs == s->devices[0].observed.stock_regs))) return failed(s, rc);
    }
    s->current_id = 2;
    s->stage = OWNER_USB_BINDING_RESOURCE;
    rc = s->ops.validate_resource(c, s->module, &s->resource);
    if (rc || s->resource.bytes != OWNER_USB_BINDING_MAC_BYTES ||
        (s->resource.start & 0xfffull) ||
        s->resource.start > ~0ull - (OWNER_USB_BINDING_MAC_BYTES - 1)) return failed(s, rc);
    s->stage = OWNER_USB_BINDING_MAP;
    rc = s->ops.map_resource(c, &s->resource, &s->mapping);
    if (rc || !s->mapping) return failed(s, rc);
    s->phase = OWNER_USB_BINDING_HELD;
    return OWNER_USB_BINDING_OK;
}

enum owner_usb_binding_result owner_usb_binding_release_preterminal(struct owner_usb_binding *s)
{
    if (!s) return OWNER_USB_BINDING_INVALID;
    if (s->phase == OWNER_USB_BINDING_TERMINAL) return OWNER_USB_BINDING_TERMINAL_REFUSED;
    if (s->phase != OWNER_USB_BINDING_HELD) return OWNER_USB_BINDING_SPENT;
    release_owned(s);
    s->phase = OWNER_USB_BINDING_RELEASED;
    return OWNER_USB_BINDING_OK;
}

enum owner_usb_binding_result owner_usb_binding_retain_for_terminal(struct owner_usb_binding *s)
{
    if (!s) return OWNER_USB_BINDING_INVALID;
    if (s->phase != OWNER_USB_BINDING_HELD) return OWNER_USB_BINDING_SPENT;
    s->phase = OWNER_USB_BINDING_TERMINAL;
    return OWNER_USB_BINDING_OK;
}
