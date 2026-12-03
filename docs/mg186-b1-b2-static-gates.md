# MG186 static gates B1 & B2 — results

Companion to [mg186-cold-boot-plan.md](mg186-cold-boot-plan.md) (the forward plan that defines
these two gates) and [mg186-cold-boot-handoff.md](mg186-cold-boot-handoff.md) (established
evidence). This document records the **outcome** of the two static-analysis gates. It asserts no
working bypass, contains no keys, credentials or secrets, and reports two *negative* results: both
doors the plan identified are closed.

**Target** · Retail Vizio V505-G9, board family MG186, stock firmware `2.600.596.0-10`.

**Analyzed artifacts** (owner's machine; not shipped in this repo by design):

| Artifact | Identity used | Role |
| --- | --- | --- |
| Decompressed ARM kernel | SHA-256 `5ff340ee…`, 6,178,944 bytes, load base `0xC0008000` | B2 — contains `nfsb_verify` |
| `dtv_driver.ko` (`mtk_mod`) | ELF 32-bit ARM relocatable | B1 — contains `CmdEfuseDump`, efuse controller access |
| U-Boot / first-stage loader | per handoff evidence | B1 — reads enforcement bit before signature check |

The kernel SHA-256 was recomputed and matches the value pinned in `tools/verify_nfsb.py`. The
analysis used the actual binaries (disassembly), not only the earlier Ghidra exports, which it
corroborates and extends.

> **Note on symbol location.** The plan names "the driver/platformorchestrator binary with
> `CmdEfuseDump`." In the extracted firmware the efuse symbols (`CmdEfuseDump`,
> `BIM_IsSecureBoot`, `CmdEfusePowerPinOn/Off`, `GET_EFUSE_CHIPID`) are in **`dtv_driver.ko` /
> `mtk_mod`**. The `platformorchestrator` binary is stripped and has no efuse code.

---

## B2 — Is the e=3 NFSB verifier forgeable? **No.**

`nfsb_verify` at `c0008f3c` (called by `dm_check_nonroot_nfsb` at `c0008d50`) consumes the
modular-exponentiation result as follows:

```
digest = SHA256(header[:0xB0])              # 32 bytes, over the first 0xB0 header bytes
sig    = mpuint(header[0xB0:0x1B0])         # 0x100 signature bytes
M      = rsa_encryptdecrypt(sig, e=3, N)    # sig^3 mod N, full modular reduction
M      = mpuint_trim(M)                      # strip leading zero bytes -> exact integer
D      = mpuint(digest)                      # bare 256-bit digest as an integer
verified  <=>  mpuint_equal(M, D) == 1       # FULL-WIDTH exact integer equality
```

The public key was read straight from the kernel image: exponent pointer `c0008eb4 -> c05cd590`
(value **3**), modulus pointer `c0008ebc -> c05cd610` (**1024-bit**).

**Compare polarity (verified, not assumed).** The equality primitive at `c01a2c50` calls the core
comparator and returns `clz(result) >> 5`, i.e. **1 if and only if the two integers are equal**.
At the call site, equal → `nfsb_verify` returns 0 → caller prints *"NFSB header found and
verified"*; not-equal → returns nonzero → *"nfsb: header verification failed"*. The check is
correctly oriented (not inverted).

**Why it is not forgeable.** The recovered value `M` must equal the bare digest `D` across its
**entire width** — the top 768 bits must be zero and the low 256 bits must equal the exact SHA-256
digest. There is:

- **no** PKCS#1 v1.5 padding block (`00 01 FF…FF 00` + ASN.1 DigestInfo);
- **no** scan/search for an ASN.1 or hash prefix;
- **no** right-aligned-offset comparison that ignores trailing (or leading) bytes.

The Bleichenbacher-'06 low-exponent forgery depends on the verifier *ignoring* part of the
recovered block, which lets an attacker choose those bytes to make a perfect integer cube and take
an integer cube root with no private key. This verifier ignores nothing, so forgery reduces to
computing a modular cube root of a digest the attacker does not freely control (it is `SHA256` of
header content) — the RSA problem. Grinding header content to land the digest on a perfect cube is
~2^171 work. Infeasible.

This explains why the owner's prior "flip one byte → rejected" tests behaved as observed, and why
the host-side model in `tools/verify_nfsb.py` (`pow(sig, e, N) == int(digest)`) matches the device
exactly. **The signature-forgery door is closed.**

---

## B1 — Is enforcement bit 20 of `0xf0008664` fuse-latched? **Yes.**

**The register bank.** `0xf0008000` is the **efuse / security controller**, confirmed by driver
strings (`Efuse IC: YES!`, `CmdEfusePowerPinOn/Off`, `GET_EFUSE_CHIPID`, `DMX_GetEfuseStatus`,
`SecureBoot = 0x%x`) and ~145 references to that base. The kernel maps the bank via
`mt53xx_io_desc` as `MT_DEVICE`. `0xf0008664` = efuse_base + `0x664`.

**The gate.** The first-stage loader / U-Boot signature wrapper reads the bit at **cold boot** and
branches on it:

```
ldr r3, [enforcement_reg]     ; read 0xf0008664
lsls r1, r3, #0xb             ; bit 20 -> sign bit
bpl  bypass                   ; bit 20 clear -> skip signature/digest checks
                             ; bit 20 set   -> enforce, halt on failure
```

(Equivalently `FUN_0103615c` tests mask `0x00100000`.) The bit is read as a **plain volatile load
with no efuse read-command sequence and no power-pin toggle** — the behavior of a hardware-latched
shadow, not a scratch value. By contrast the fuse *array* read (`CmdEfuseDump`) requires
`CmdEfusePowerPinOn`, a trigger write (`0x883`/`0x1404` to `+0x688`) and data reads at
`+0x678…0x6a0`; `0x664` lies *outside* that manual-read window.

**`BIM_IsSecureBoot` is a separate signal — do not conflate.** It writes `0xff00` to `0xf000d010`
then reads **bit 11 of `0xf000d000`** (a different peripheral). It is not the U-Boot enforcement
bit.

**Why a runtime clear cannot persist.** The value the loader samples at cold boot is established at
reset from the burned efuse — whether exposed as a pure hardware shadow or re-derived by the loader
from the fuse array each boot, the persistent source is the fuse. A runtime `/dev/mem` write
(`DEVMEM=y`, `STRICT_DEVMEM` unset) targets a volatile latch; it does not program the one-time fuse
(programming needs the efuse power-pin + program protocol and is irreversible) and is lost at
power-off. At the next cold boot the loader re-reads the fuse-backed value. The bit is **observed
set** on this unit, and an efuse cannot be un-burned. **The enforcement-clear bypass branch is not
reachable. Stop chasing it.**

**Honest limit.** This pins the register to the efuse controller and establishes the
latched-at-reset behavior — conclusive for the decision. It does **not** pin the exact fuse row/bit
that drives the `0x664[20]` shadow; that would need the MTK efuse map or a read-only live
`CmdEfuseDump` correlation (deliberately not performed). It does not change the verdict.

---

## Decision-tree outcome

```
B1: bit 20 fuse-latched?  -> YES  -> enforcement-clear bypass branch CLOSED
B2: e=3 NFSB forgeable?   -> NO   -> forged-signed-kernel branch CLOSED
```

Both doors the plan identified for **persistent** custom firmware are closed: there is no signing
key, no verifier flaw (B2), and no runtime-clearable enforcement (B1). Persistence (the plan's
Problem 2) is not reachable by these vectors.

What remains unaffected and is unchanged by these results: **Path A (warm handoff)** — launching
the owner kernel from the already-running, rooted, signed kernel, recoverable by power cycle — and
the userspace / package / TV-local-Home customization layer. Those are the recommended places for
changes. Nothing here establishes that a modified full-firmware image would be accepted or boot;
these results establish the opposite for the two bypass routes examined.
