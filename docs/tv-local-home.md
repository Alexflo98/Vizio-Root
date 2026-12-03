# TV-local Home

The final implementation uses a custom native Loki bundle and assets stored in writable TV storage. An existing TV startup hook starts it after control services are ready. Its native Home handling launches the dashboard; app tiles retain the corresponding vendor app launch descriptors.

The earlier UniFi-assisted redirect was superseded. UniFi is not required for this architecture. The local computer can be off after setup.

A supported startup preference was changed to VIZIO Home. The native splash uses the matching complete stock template tree with narrowly changed artwork, plus a native ASTC texture. Omitting nested stock templates originally caused missing-template errors; the final overlay includes the unchanged nested tree.

## Lessons from the reboot repair

The startup readiness check requires a control address assigned to the TV. A stale DHCP address caused it to fail and disable custom Home. Reserving the current address and correcting its local configuration fixed that issue. The input-status API did not work equivalently through loopback on this tested image, so substituting 127.0.0.1 was not a valid fix.

A second transient timeout after restarting Loki exposed a too-short health check. The final script retries read-only post-start checks up to twelve times, three seconds apart, and retains rollback on sustained failure. It still checks identity and waits for an idle TV before changing the UI.

The final dashboard and splash survived full reboots. The owner confirmed streaming, casting and Home-button return with the separate firmware guard active.

## Packaging work still needed

The installed bundle and historical builders contain device-specific configuration and private console/session material. They are not included wholesale. A public installer must generate fresh credentials, validate the exact target versions, preserve existing files, and provide a tested rollback. This draft documents the architecture; it does not claim that installer is already available.
