# xHCI register access before terminal halt

The built-in controller's mapping and references are necessary, but they do not
prove it is currently safe to access its registers. The archived stock code and
configuration now have a focused power/access review. This was entirely offline.

## What the actual build does

`CONFIG_PM_RUNTIME` is disabled. Calls such as `pm_runtime_get_sync()` in the
source compile to stubs; they do not acquire a usage-count reference in this
build. The exact 23-slot PM callback table contains only the six system-sleep
callbacks. Adding runtime-PM reference bookkeeping would misrepresent ownership.

System suspend, resume and normal driver removal still matter. Driver-core
device locking covers their callbacks and PM-state bookkeeping. The binder
therefore must retain the real device mutex as well as both HCD references,
under the caller's actual system PM ownership. References alone do not prevent
removal from powering down the controller.

The compiled MT5886 suspend callback powers down the host without clearing
`HCD_FLAG_HW_ACCESSIBLE`. The resume callback calls the port-enable helper but
discards its timeout error. Consequently an accessible flag, or an apparently
completed resume, is not a physical clock-readiness certificate.

## Conditions for the backend

Before preparing and again after genuine terminal CPU exclusion, require:

- Device `is_suspended`, `is_prepared` and `direct_complete` clear.
- Both HCD states exactly `HC_STATE_RUNNING`, not merely the active-state bit.
- Both HCDs hardware-accessible and neither marked dead.
- Retained binding, mapping, code and clock lifetimes throughout the operation.

The integration caller must actually complete the reviewed CPU-offline path,
mask preemption/IRQ/FIQ and arm the watchdog. Numeric CPU/mask observations help
detect misuse but cannot prove the history of an API call or mutex ownership.
The backend does not replace those operations with a caller-supplied boolean.

These checks establish a scoped software contract under normal stock-driver
and functioning-hardware assumptions. They cannot catch every MMIO fault or
prove that ignored clock errors never occurred. The halt core rejects all-ones
and transition values and bounds its polling; it cannot interrupt a stalled
bus access. Every terminal outcome retains resources.

The [evidence record](evidence/mg186-xhci-access-2026-11-30.json) binds the exact
configuration, archived instructions, callback table, source and existing DWARF
review. It establishes no physical halt, full DMA drain or owner audio result.
