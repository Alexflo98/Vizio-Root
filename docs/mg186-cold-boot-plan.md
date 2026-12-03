# MG186 cold-boot forward plan

Companion to the evidence record in [mg186-cold-boot-handoff.md](mg186-cold-boot-handoff.md).
That document states what is *established*. This one states what to *do next*, in what
order, and why. It asserts no new capability and contains no credentials, keys or secrets.

## Reframe: three problems, not one

The stated goal — "from power-off, select the owner kernel, reach `/init`, with a way back
to stock" — bundles three separable problems. Attacking them in the wrong order is what
creates brick risk.

1. **Does the owner kernel execute on real silicon and reach userspace?** (Currently only
   confirmed in emulation.)
2. **Can an unsigned image pass the cold boot chain?** (Gated by secure-boot enforcement.)
3. **Is there a validated recovery path if an attempt fails before userspace?**

Problem 3 must be answered **before** any attempt at problem 2. Problem 1 can be answered
independently of both, at near-zero risk, and should be done first.

## Safety rule (learned the hard way)

**Do not flash or overwrite a boot slot until recovery is proven on the physical TV.**

The archived loader, in offline emulation, does **not** retry a failed read and does **not**
auto-fall-back to the other slot — it drops to interactive console input. On a retail board
with no exposed serial header that is an unrecoverable hang. Two intact kernel copies are
**not** a recovery path until a deliberate slot-B failure has been physically observed to
fall back to a stock boot.

A real cold-boot scare confirmed the box can recover on its own after some failures, but that
is luck, not a validated procedure. Treat every boot-chain write as potentially terminal
until recovery is demonstrated.

## Path A — warm handoff (do this first)

**Goal:** prove the owner kernel runs on the real SoC and reaches userspace, without touching
U-Boot, the enforcement bit, or any boot slot.

**Why it works:** owner code already executes inside the running, signed kernel (the verified
Oct 31 module test). Launching the owner kernel *from* that running kernel bypasses U-Boot and
the signature check entirely. Recovery is a power cycle, because nothing on persistent storage
is modified.

**Prerequisite:** a live, rooted boot. (Not available during a brick — this path needs the TV
up.)

**Method, in order of preference:**

- If kexec machinery is compiled in (`CONFIG_KEXEC=y`) — a blocked syscall does not mean the
  in-kernel machinery is gone — invoke it from an owner module.
- If kexec is fully compiled out, an owner module can perform the relocate-and-jump itself
  (stage image + DTB, quiesce devices, MMU/cache teardown, jump). More involved; still
  recoverable by power cycle.

**First test must be minimal blast radius:** boot the owner kernel with `init=/bin/sh`, rootfs
**read-only, zero writes**, purely to confirm CPU-executes-owner-kernel → userspace prompt,
then reboot to stock. Only after that is proven should the init path do anything that writes.

**What Path A proves:** owner kernel runs on hardware (closes Problem 1). **What it does not
prove:** cold-boot of an unsigned image, or persistence across a power cycle.

## Path B — the two static gates (answer before pursuing persistence)

Persistent custom firmware (Problem 2) is impossible without defeating the signature chain.
There is no signing key. The only remaining doors are a verifier flaw or a fuse-state
question. Two static-analysis tasks determine whether persistence is even reachable:

### B1 — Is enforcement bit 20 fuse-latched?

Bit 20 of `0xf0008664` was observed **set at runtime**. U-Boot checks it before signature
verification (clear = bypass branch, set = enforce). But U-Boot samples it at the *next cold
boot*. If the bit is an efuse shadow — the normal design for a secure-boot-enable fuse — a
runtime `/dev/mem` write will not persist across the power cycle, and the bypass branch is
closed without the key.

**Task:** trace `BIM_IsSecureBoot` and `CmdEfuseDump` (both touch efuse registers) to
determine which fuse row/bit 20 derives from, and whether its runtime value is fuse-latched or
a resettable scratch register. **If fuse-latched, stop chasing the bypass branch.**

### B2 — Is the e=3 NFSB verifier forgeable?

The kernel's NFSB key is **RSA-1024, exponent 3** — a classic Bleichenbacher-'06 setup. With
e=3 and a lax padding check, a valid signature can be *forged with no private key*.

**Critical:** the existing "flip one byte → rejected" tests do **not** rule this out. Forgery
does not flip bytes in a real signature; it constructs a *different* signature that still
verifies. Passing-valid and rejecting-flipped is fully consistent with a forgeable verifier.

**Task:** audit exactly how `nfsb_verify` consumes the modexp result. Does it require the
SHA-256 digest at a **fixed right-aligned offset with every padding byte checked**, or does it
**scan** for the ASN.1/hash prefix and ignore trailing bytes? If it scans, forgery is on the
table — and that yields a signature-valid kernel with no key and no fuse write.

Note: the U-Boot RSA verifier (e=65537, full 224-byte padding compare) looks materially
stronger than the kernel's e=3 NFSB path. B2 targets the weaker link.

## Decision tree

```
Path A (warm handoff) ─ proves owner kernel runs on silicon ─ low risk, do now
        │
        ▼
Persistence wanted? ── no ──► stop here; package/userspace customization is the safe layer
        │ yes
        ▼
B1: bit 20 fuse-latched? ── yes ──► bypass branch closed; persistence needs B2 or nothing
        │ no (resettable + writable path exists)                     │
        ▼                                                            ▼
   investigate persistent clear of enforcement          B2: e=3 NFSB verifier forgeable?
                                                          │ yes ──► forge signed kernel
                                                          │ no  ──► no key, no flaw: closed
```

## Current blockers

- **B1 and B2 require the extracted binaries** (decompressed kernel `5ff340ee…`, U-Boot image,
  the driver/platformorchestrator binary containing `CmdEfuseDump` / `BIM_IsSecureBoot`). The
  repository ships none of these by design. They must be connected from the owner's analysis
  machine for the audit.
- **Path A requires a live rooted boot** and the owner kernel build environment.

## Scope and honesty

This plan asserts no working secure-boot bypass. B1 may close the bypass branch outright; B2
may find the verifier sound. Both are legitimate outcomes. Nothing here establishes that a
modified full-firmware image will be accepted or will boot. The safe, already-working
customization layer (owner SSH, optional packages, TV-local Home) remains the recommended
place for day-to-day changes.
