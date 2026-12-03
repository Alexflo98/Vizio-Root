# Bind capture reads to immutable executable copies

The November 30 offline continuation supplies reproducible RAM/register readers
and retains verified executable copies throughout held capture and preparation.
It closes the pathname-replacement gap identified in the preceding
[lifetime workflow](mg186-mute-capture-lifetime.md). All new work stays local.
No production reader, keeper acquisition or handoff ran on the TV.

## Complete the reader set

[`read_ram.c`](../tools/owner-trial/read_ram.c) builds in two explicitly selected
modes. Each accepts one strict hexadecimal, page-aligned address and reads
exactly 64 KiB wholly inside `[0x10000000,0x1f000000)`. Both open `/dev/mem`
read-only and map with `PROT_READ`; the second requests `O_SYNC`. The historical
names "cached" and "uncached" identify those contracts, not measured physical
cache behavior. In particular, the inspected vendor ARM mapping source can
select write-combining for a valid PFN with `O_SYNC`.

[`read_registers.c`](../tools/owner-trial/read_registers.c) validates all 1–32
aligned addresses before IO, retaining the existing windows `[0,0x27000000)`
and `[0xf0000000,0xf0080000)`. It reads one volatile 32-bit word per address
and emits the exact address/value text format after all reads and cleanup
succeed. It requests `O_SYNC` for the MMIO window only. The collector is still
responsible for selecting justified addresses; a readable register can have
side effects. These are sequential observations, not atomic snapshots.

Both implementations use 64-bit offsets, reject malformed/overflowing inputs,
close only their own descriptors, preserve the inherited keeper FD and handle
partial/interrupted output. Errors before output produce no partial readback.
The previous [8 KiB metadata reader](mg186-mute-capture-lifetime.md#fix-the-earlier-metadata-readers-size-limit)
completes the four-reader set. Old binaries and trial archives are unchanged.

| Reader | Static ARM binary SHA-256 |
| --- | --- |
| RAM, ordinary open | `93a9d1214c862aa62e62909f2cd9b758f396cd0f937e795d0ff14f4e6f355a24` |
| RAM, `O_SYNC` | `988bcd85ae39833e4977aadd2c8ec34bc714baad8d0824abb3b34946f9d4d084` |
| Metadata, reused from previous checkpoint | `3d951a36b99e35b942660c00295279ca76b8e872d68a8ca67c07e47655e5117b` |
| Registers | `757caae3283f78b72e8e97c7e342e453045877a06f8509278921f038b8f550d1` |

The new RAM/register syscall models pass 44 + 44 + 56 cases per build: sanitized
host, optimized host, and actual ARM harnesses under QEMU. Device operations
are explicit substitutes. The production binaries were built and inspected,
never executed. The private build report records GCC 12.2, soft-float ARMv7,
static linking, libc package, exact commands and ELF inspection.

## Seal the bytes before trusting or executing them

[`sealed_readers.c`](../tools/owner-trial/sealed_readers.c) acquires each source
through an `O_PATH|O_NOFOLLOW` probe, checks a bounded regular file, and reopens
that descriptor through `/proc/self/fd`. It copies at most 4 MiB into a new
private memfd, sets mode 0700 and requires all four seals: write, shrink, grow
and further sealing. Only then does it reread and hash the sealed bytes against
the independent expected digest. The original source descriptor is closed.

The static ELF validator rejects dynamic loaders, dynamic segments, unsupported
architecture/type, invalid entry/segment bounds and excess mapped memory.
There is no unsealed fallback. The worker retains the four memfds and executes
the selected copy explicitly through `/proc/self/fd/N`; it does not depend on
the newer `execveat` syscall. Renaming, removing or rewriting an original source
path cannot replace a retained copy. Seals cover normal filesystem mutation,
not arbitrary kernel or physical-memory corruption.

An archive review confirms this particular stock kernel's memfd syscall 385,
fcntl seal dispatch and seal-enforcement instructions. It checks 15 code
ranges, 32 instruction words, eight branches and four syscall-table entries,
alongside pinned vendor source. This is static evidence, not a stock-kernel
runtime test. Procfs availability, executable mappings, runtime security policy
and allocation success still require a later authorized device check.

The review rejected a generic `deny_write_access` keeper extension: this stock
anonymous-shmem allocation path can create a writable file without acquiring
the ordinary inode writer count. Keeping a read-only reference would therefore
miss an existing writer. A freshly created, fully sealed copy supplies the
required content exclusion without changing the keeper module ABI.

## Bind the copies to the held session

Build [`held_read_worker.c`](../tools/owner-trial/held_read_worker.c) with
`HELD_READ_SEALED` and link the component. It accepts a run ID followed by four
path/digest pairs, ordered cached, uncached, metadata, registers. The canonical
bundle is SHA-256 of this UTF-8 text, with a final newline:

```text
profile=mg186-sealed-readers-v1
cached=PATH SHA256
uncached=PATH SHA256
metadata=PATH SHA256
registers=PATH SHA256
```

After keeper acquisition and all four seals/hash checks, production sends
`MG186-HELD-READ-SEALED-2 RUN BUNDLE`. Rehearsal uses the distinct
`MG186-HELD-READ-SEALED-REHEARSAL-2` prefix. The host requires the exact expected
bundle and refuses downgrade. Legacy builds remain separately supported.

Pass `reader_bindings={role: {"path": path, "digest": sha256}}` to `HeldReader`
or its SSH constructor. Capture options must match those same four bindings.
Known helper commands execute the memfd; known `sha256sum PATH` requests return
the verified **copy** digest with its source label. Unlisted helper/hash paths
fail. The existing 54-command and single 60-second budgets are unchanged.

`session.json` records `reader_digest_scope=sealed-executable-copy`, the bundle
and four copies. Legacy mode says `source-path-at-query`. Preparation checks
that the binding stays unchanged and carries it into `prepared.json`.
`reader_files_pinned` remains false: the original pathnames are not pinned.
The new `sealed_reader_copies_acknowledged` field describes the worker's
acknowledgement, not physical readiness or an independently observed TV result.

The worker executable and BusyBox remain independently reviewed bootstrap
premises. A worker pathname hash before SSH execution is not an execution lease.
Module references still do not freeze driver state, stop DMA or complete the
protected-memory inventory. No launcher is introduced here.

## Reproduce the checks offline

From the repository root:

```sh
python3 tools/owner-trial/test_memory_readers.py --mode sanitize
python3 tools/owner-trial/test_memory_readers.py --mode optimized
python3 tools/owner-trial/test_capture_mute.py
python3 -O tools/owner-trial/test_capture_mute.py
python3 tools/owner-trial/test_held_reader.py
python3 -O tools/owner-trial/test_held_reader.py
python3 tools/owner-trial/test_prepare_held.py
python3 -O tools/owner-trial/test_prepare_held.py
# Linux: real memfd/seal/exec checks with generated benign fixtures only.
python3 tools/owner-trial/test_sealed_readers.py --mode sanitize
python3 tools/owner-trial/test_sealed_readers.py --mode optimized
python3 tools/owner-trial/test_sealed_worker.py --mode sanitize
python3 tools/owner-trial/test_sealed_worker.py --mode optimized
```

On macOS, `test_sealed_readers.py --hash-only` exercises only the hash/bundle
logic. The worker process suite requires Linux and explicitly refuses to call
an unsupported platform a pass. No production memory reader is executed by
these tests. The Linux component reports 39 hash vectors, five bundle cases
and 46 process cases per mode. The Linux worker reports 11 groups per mode,
including source replacement and blocked mutation of all four retained copies.
Host capture/adapter/preparation suites pass 17/16/19 groups respectively in
normal and optimized Python, with synthetic capture data.

The private ARM check also sealed and dumped each complete real reader binary;
all bytes and digests matched, all seals were present and mutation failed.
Six ARM rehearsal-worker groups queried those copies, including after source
overwrite and at the command limit. They never requested execution of a real
memory reader. Linux-user QEMU uses the VM kernel's services, not stock 3.18.

The production sealed worker SHA-256 is
`4b1f2345bace357943073af560daef33effe9ba02478b1cf0af1e937e2ac9433`;
the distinct rehearsal binary is
`a605020ce566b5849313bc9f5634018bbe48269d7b3cd5558005e85e94ac0a01`.
Build commands and source bindings are retained with the evidence. Compiler
or libc changes require their own independent binary review and digest.

| Frozen local archive | Manifest SHA-256 |
| --- | --- |
| `private/audio-memory-readers-2026-11-30/` | `8786701cc9aed08687d9567128d3a5df56411000f5fd0bca2057f0f1b549072f` |
| `private/audio-sealed-reader-stock-2026-11-30/` | `060cdaafa7957c4575d7107c443ee24166d048c31b1ff37bc21c804bc7e98209` |
| `private/audio-sealed-readers-2026-11-30/` | `41b4eb51234a297077db42e751e05d7e6566e309ed3fca586126c1511454a7a8` |

The [sanitized summary](evidence/mg186-sealed-readers-2026-11-30.json) binds
current source and results. Complete protected-memory inventory, fresh recovery
evidence, final board/package/staging binding and physical observation remain
required before a mute trial. Audio playback and independent startup remain
unproved; test counts do not supply an overall completion percentage.
