# Verified root-access sequence

This records the successful sequence for the model and versions in the README. It is not evidence of compatibility with every Vizio. UniFi was not the source of root access.

## 1. Identify and pair with the TV

Use the TV's normal pairing flow from a computer on its local network. Record the actual model, firmware and component versions. Keep the paired control credential private, and pin the control certificate for later identity checks. Use `TV_IP` as a configurable value rather than copying another owner's address.

The research obtained matching vendor application packages and inspected them offline. Package integrity and executable hashes mattered: findings from another model's updater were not assumed to apply.

## 2. Reach the application-session IPC interface

A temporary page running inside the TV's app environment could obtain its own app-session credential and call `/ipc/send`. The relevant request fields were `PROCESS`, `TOPIC`, `MESSAGE` and `TIMEOUT_FOR_RESPONSE`.

An ApplicationController `APIVersion` request returned a serialized version response. The service was located inside platformorchestrator, rather than a separate executable. This discovery did not itself grant an SSH login.

The temporary page and its session credential were on the TV. A computer was used during setup; an always-on router host is not an inherent requirement. A portable public pairing/page-bootstrap implementation remains to be packaged and verified.

## 3. Establish the file-write behavior

The ApplicationController `Install` handler parsed this binary message:

```
LE32(filename byte length) | filename bytes |
LE32(0) | LE32(data byte length) | data bytes
```

It checked the filename suffix, joined it to the package directory and opened the result for writing. The inspected code retained embedded NUL bytes in its C++ string, but its file-opening call used a NUL-terminated string. It did not contain a destination-containment check. The service ran as root and its `/tmp` was bound to the actual TV temporary directory.

An invalid suffix was rejected. A unique harmless marker under `/tmp` was successfully written before the SSH enable flag was attempted. Native status zero established successful writing, not package validation or activation.

## 4. Enable the stock SSH daemon

The stock SSH startup script watched for `/tmp/sshd.up`. The successful request used an empty payload and the following filename bytes:

```
../../../tmp/sshd.up + one NUL byte + .snap
```

The marker caused the existing stock daemon to listen. No real application package was installed by this marker request. Starting SSH was separate from authenticating to it.

## 5. Authenticate and establish root

The owner locally validated a factory credential against the corresponding extracted vendor account data and used that verified credential for the initial login. That credential and account hash are not included here. This is a real reproduction dependency; the guide does not pretend the marker alone provides an authenticated shell.

The kernel confirmed the shell identity with:

```sh
sed -n '/^Uid:/p;/^Gid:/p' /proc/self/status
```

All four UID fields were zero. A `#` prompt alone was not treated as proof.

## 6. Replace factory-password access with owner keys

Generate a new Ed25519 client key locally and install only its public key on the TV. Keep the private key off the TV. Configure public-key-only root login; disable password and keyboard-interactive login and unnecessary forwarding.

On this image, the parent `/apps` directory's group-writable permissions caused StrictModes failures. The working design recreated `/run/owner-ssh` with mode 0700 at startup, and put `authorized_keys` and the unique server host key there with mode 0600. StrictModes remained enabled.

A separate test listener verified the owner key before changing the primary SSH service. The primary listener was then tested again and the temporary listener closed. Never share a prebuilt package containing another owner's server private key or authorization key.

## 7. Make access persistent with an optional package

The successful implementation rebuilt a separate XZ-compressed SquashFS SSH package from the matching stock package, retaining the vendor SSH/SCP executable bytes. It changed the configuration and startup wrapper, added the owner's public authorization key, a fresh server key and a `devmode` marker, and used a higher package version.

The existing package loader selected that optional package from `/vendor/3rd_rw/snaps` on a full boot. The original root filesystem stayed read-only. Keep a backup and verify package selection and SSH authentication before relying on the modification.

The package contents are generated separately for each owner. This repository does not contain a universal ready-to-flash package. Installing this package through app-session IPC *before* initial SSH is a plausible alternative bootstrap, but was not the sequence that established the original result and remains unverified.

## 8. Verify a full reboot and playback

The TV's native reboot operation was used and `/proc/sys/kernel/random/boot_id` changed. Remote standby is not equivalent. After boot, a fresh pinned owner-key connection verified kernel UID 0, the intended SSH package and password-disabled authentication.

Later checks also confirmed custom Home, actual streaming playback and phone casting. An idle Cast status alone was never treated as proof that casting playback worked.

Factory reset, a different firmware build or a failed early boot can invalidate these results. Root SSH recovery only helps once SSH is able to start.
