# USB coverage after the first live binding check

The successful PM-held preparation of `MtkUsbHcd.1` covers one selected USB
controller. A subsequent read-only sysfs inventory found another bound host
controller implemented in the stock kernel itself. A module list alone cannot
establish complete USB DMA coverage.

## Observed on November 30

| Bound platform driver | Root hubs | Reported root-hub speeds | Status of owner preparation |
| --- | --- | --- | --- |
| `MtkUsbHcd` | `usb3` | 480 Mbit/s | Slot-1 prepare/release passed under the stock PM mutex |
| `xhci-mtk` | `usb1`, `usb2` | 480 and 5000 Mbit/s | Identified through ordinary sysfs; no owner binding or halt test yet |

The two xHCI root hubs belong to the same platform device and must not be
counted as two independent xHC DMA engines. These speeds describe the root hubs,
not observed traffic or attached-device throughput. No inactivity follows from
this inventory.

Current device-tree properties for the `mediatek,mt53xx-xhci` node match the
source-family register, IPPC and PDWNC resource descriptions. This older kernel
does not expose a platform-device `of_node` sysfs link. The read-only property
inspection therefore does not replace a future adapter checking the actual
device-to-node relationship and calling the OF resource API while holding the
required lifetimes. A second `Mediatek, TVSSUSB` node describes overlapping
windows; node presence alone is not evidence of an additional bound controller.

The snapshot was bracketed by an unchanged boot identity. It involved only
ordinary sysfs/device-tree reads, with no controller-register access, transfers,
unbind, module loading, power operation or reboot. Private evidence is sealed
under manifest SHA-256
`b5a72d0a0ba01ac124bd0c173f4e11dbe04df7b69fc91e166b99920b7f832cf4`.

## Consequence for the next step

The archived kernel enables the vendor `CONFIG_USB_XHCI_MTK_UPS` path even
though the generic xHCI configuration is off. Its retained driver and probe
instructions confirm a built-in owner and primary/shared HCD setup. The
platform driver's data points to its MediaTek wrapper, not directly to an HCD;
the MUSB binder's private-layout assumptions cannot be reused.

Complete USB coverage needs a separate xHCI preparation path and a reviewed
terminal halt contract, alongside the existing MUSB work. A missing MUSB
platform device must not be treated as an idle physical controller. The owner
must retain the correct driver/device/HCD relationships before interpreting
private state, then establish terminal inactivity using the appropriate hardware
contract rather than host-hub presence or a module reference count.

The archived xHCI halt sequence passes a **16,000 microsecond** allowance to its
halted-bit handshake. The existing MUSB aggregate's maximum 5 ms budget cannot
represent that full allowance. A future terminal implementation needs its own
reviewed deadline and minimal register operations; calling the stock halt
function directly would also bring logging, software-state changes and stock
delay helpers into the terminal context. No such halt was attempted here.

The source associates logical port 2 with the alternate xHCI path. MUSB MAC0
remains only policy-disabled, without a terminal idle observation. A fourth
generic controller-table row is not proof of another implemented physical MAC.
The [evidence summary](evidence/mg186-usb-controller-coverage-2026-11-30.json)
separates archived-code findings from the current read-only inventory.

The [offline xHCI lifetime/resource adapter](mg186-xhci-binding.md) now passes
its compiled ARM checks; its subsequent reversible diagnostic remains separate
from the terminal halt design. The current
[live binding result](mg186-usb-linux-binding.md) remains valid for selected
MUSB slot 1; it is not complete USB coverage or owner-kernel audio readiness.
