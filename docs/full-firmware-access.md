# Full firmware access investigation

For subsequent kernel, USB, and recovery tests on the V505-G9, see the [MG186 cold-boot handoff](mg186-cold-boot-handoff.md).

## Established

Root SSH and persistent optional-package customization work on the tested TV. The matching downloaded firmware was decrypted offline; its inner package yielded 31 partition payloads. Multiple filesystems and nested application packages were extracted for inspection.

The native update blocker loads a modified library through a version-checked, read-only bind overlay before the native TV service starts. It does not overwrite the original firmware partition. The tested block covers traced native update paths, not every independent installer or factory/recovery mechanism.

## Not established

- Acceptance and booting of an owner-modified complete firmware image.
- Every verification stage from the initial loader through kernel/root filesystems.
- Whether the observed enforcement bit is immutable, and the complete ROM/fuse policy.
- A tested network/USB-only recovery path after an early boot failure.
- Access to a private vendor firmware-signing key.

Decrypting an image and reproducing its internal checksums do not establish signing authority.

## Verified boot and filesystem checks

The saved U-Boot signature wrapper checks bit 20 of `0xf0008664` before signature verification. With the bit clear it returns through a bypass branch; with the bit set it verifies the image and halts on invalid padding or digest. Four offline ARM emulation cases confirmed those branches, using synthetic register values and stubbed cryptographic results. This is control-flow validation, not a signature forgery.

A subsequent bounded, read-only observation on the tested TV found **bit 20 set**. A temporary fixed-address diagnostic opened `/dev/mem` read-only, mapped one page without write permission, performed one aligned 32-bit volatile read and reported only that bit. The matching kernel's I/O mapping was checked beforehand. The executable was removed afterward; the boot ID did not change and the monitored services remained active. This establishes the bit's observed runtime state, not its immutability, reset behavior, or every earlier ROM check. No hardware register was written.

The earlier loader's layout is now resolved: a 16-byte header precedes code loaded at `0x00d00000`. Correcting that offset aligns the reset vector and multiple independent string pointers. Its U-Boot/TrustZone loading routine checks the same enforcement bit before invoking a signature verifier for each image. That verifier compares 224 padding bytes and a 32-byte digest after a 256-byte RSA operation with exponent 65537. Three offline Thumb tests, with synthetic cryptographic outcomes, confirmed that either mismatch halts and matching results return. These are separate checks from the kernel's NFSB validation below.

Separately, the current kernel was matched byte for byte against the saved kernel partition and decompressed offline. Its `nfsb_verify`, `dm_check_nonroot_nfsb` and `dm_mount_nfsb` paths validate signed NFSB filesystem headers. Current boot logs show NFSB verification and dm-verity setup. These are additional checks beyond the outer update container and U-Boot.

The matching kernel contains a public RSA verification key with a 1024-bit modulus and exponent 3. For the inspected NFSB v3 header, the signature occupies bytes `0xb0..0x1af`; its modular-exponentiation result is compared with the SHA-256 digest of bytes `0..0xaf`. This description applies to this kernel's NFSB format, not every signature in the firmware.

Independent Python verification passed for all three extracted `root`, `3rdp` and `lrfs` headers. Changing one authenticated header byte or one signature byte was rejected for each image. No signing private key was obtained. Header verification alone does not check the full verity tree or establish that an image will boot.

### Reproduce header verification offline

Supply your own matching decompressed kernel and extracted NFSB partition payloads:

```sh
python3 tools/verify_nfsb.py --kernel kernel-uncompressed.bin root.bin 3rdp.bin lrfs.bin
```

The utility uses Python's standard library and refuses kernels other than SHA-256 `5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883`. It reads files only. It does not run the firmware, obtain secrets, modify an image, sign an update or communicate with a TV.

## Remaining leads

The running kernel enables modules without configured module-signature enforcement; module loading is not globally disabled. `CONFIG_MODVERSIONS` is disabled, `/dev/mem` is configured, and `kexec` is disabled.

**A one-time owner-written kernel module test succeeded on October 31, 2026.** The 2,576-byte diagnostic matched the saved stock modules' metadata layout and version magic. Its only external symbol is `printk`; init logs one line and returns zero, and exit logs one line. Before the live test, offline checks covered the metadata, eight relocated ARM entrypoint executions, the matching kernel's architecture/relocation routines, and deliberately invalid inputs.

Normal load and unload both returned zero without force options. The module reported `live`, and the kernel recorded `owner_diag: init reached; diagnostic only` followed by `owner_diag: exit reached; diagnostic only`. The module and temporary file were removed. The boot ID, Home configuration hash, Home/update-guard state and seven active services were unchanged; root remained available. No new kernel warning/oops lines or new taint bits appeared. The tested module's SHA-256 is `7e91877d4dc84234998a319da36819a6bdbe6918542def5083e6e2496275f7ae`.

This establishes owner-written code execution in the running kernel on this TV. It does not establish arbitrary module compatibility, a bootloader unlock, or modified firmware bootability. Reversible image loading remains a separate investigation; the working signed boot path is retained. No persistent module or autoload hook was installed.

The matching driver has a user-facing handler whose log says `SecureBoot`, but its successful path copies a constant zero to the caller. This does not establish that hardware enforcement is off. A separate `BIM_IsSecureBoot` helper accesses hardware registers and includes a register write; it is not called by that handler. The routine named `CmdEfuseDump` also writes registers. Neither routine was invoked on the TV. Function names and a zero status response are insufficient evidence of an unlocked boot chain.

The saved U-Boot also contains A/B partition selection and USB upgrade/recovery-related paths. A generic recovery branch refers to a `misc` partition absent from the saved partition table. Its presence is not a tested recovery method.

The corrected earlier-loader trace shows a USB check **before** U-Boot/TrustZone verification and a forced-USB fallback after some load failures. The verifier's infinite-loop failures do not return to that later fallback. Offline evaluation of selected configuration branches found the filename `upgrade.pkg` and enabled USB-related configuration values, with hardware/persistent-state conditions still involved.

When enforcement is set, the USB installer requires a verified `usig` component yielding command `1`. Its callback performs RSA verification before accepting that command. Neither that callback nor any USB installation was invoked. The downloaded update's parsed 31-component directory contains no `usig` entry; this bounded observation does not establish that a recovery package is available or that renaming the downloaded update would work. Recovery remains untested.

The A/B layout includes separate kernel, rootfs and additional system partitions. Updating just one partition without understanding slot selection and dependencies is not a validated modification procedure.

No boot partition, environment, hardware security setting or firmware image was written during this offline investigation. A public full-firmware flashing guide is not yet justified by the evidence.
