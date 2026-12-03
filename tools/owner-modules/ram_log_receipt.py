"""Validate captured ram_log_probe fields; this module performs no device IO.

The collector must read every field twice, including the boot ID and module
presence, around its cached/uncached tag readback. Exclusive ownership must
prevent unloading/reloading the helper between those reads. These consistency
checks do not establish that ownership, memory-layout compatibility, retention,
or permission to launch a kernel. A saved receipt is never a fresh live check.
"""
import re

PROFILE = "mg186-stock-low-log-v1"
WINDOW_START = 0x10000000
WINDOW_END = 0x1F000000
LENGTH = 65536
MAX_ATTEMPTS = 32
FIELDS = frozenset(("boot_id", "module_loaded", "profile", "tag", "physical",
                    "length", "retained", "attempts"))


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _line(value):
    _require(isinstance(value, str) and len(value) <= 128, "Invalid captured text")
    return value[:-1] if value.endswith("\n") else value


def _decimal(value):
    value = _line(value)
    _require(re.fullmatch(r"0|[1-9][0-9]{0,9}", value) is not None,
             "Expected a bounded decimal sysfs value")
    result = int(value)
    _require(result <= 0xFFFFFFFF, "Value exceeds ARM32")
    return result


def _snapshot(snapshot, expected_boot_id, expected_tag):
    _require(type(snapshot) is dict and set(snapshot) == FIELDS,
             "Missing or unexpected capture fields")
    _require(snapshot["module_loaded"] is True, "Helper is not loaded")
    _require(_line(snapshot["boot_id"]) == expected_boot_id, "Boot changed")
    _require(_line(snapshot["profile"]) == PROFILE, "Unsupported logger profile")
    _require(_line(snapshot["tag"]) == expected_tag, "Allocation tag changed")
    _require(_line(snapshot["retained"]) == "Y", "No initialized retained block")
    physical = _decimal(snapshot["physical"])
    length = _decimal(snapshot["length"])
    attempts = _decimal(snapshot["attempts"])
    _require(length == LENGTH, "Unexpected allocation size")
    _require(physical % LENGTH == 0, "Unaligned allocation")
    _require(WINDOW_START <= physical and physical + LENGTH <= WINDOW_END,
             "Whole allocation must fit the versioned logger window")
    _require(1 <= attempts <= MAX_ATTEMPTS, "Invalid allocation attempt count")
    return physical, length, attempts


def validate_capture(before, after, *, expected_boot_id, expected_tag,
                     cached_bytes, uncached_bytes):
    """Return a consistency receipt after two snapshots and exact tag readbacks.

    Text fields are unmodified sysfs/proc lines; module_loaded is a boolean
    collected separately. `physical`, `length` and `attempts` must be decimal,
    as exposed by the module parameter getters. No shell commands are built.
    `cached_bytes` and `uncached_bytes` must each contain the complete block.
    """
    _require(isinstance(expected_boot_id, str) and re.fullmatch(
        r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}", expected_boot_id)
        is not None, "Invalid expected boot ID")
    _require(isinstance(expected_tag, str) and
             re.fullmatch(r"[0-9a-f]{32}", expected_tag) is not None,
             "Invalid expected tag")
    first = _snapshot(before, expected_boot_id, expected_tag)
    second = _snapshot(after, expected_boot_id, expected_tag)
    _require(first == second, "Allocation changed between snapshots")
    pattern = expected_tag.encode("ascii") * (LENGTH // 32)
    _require(type(cached_bytes) is bytes and cached_bytes == pattern,
             "Cached full-block tag readback differs")
    _require(type(uncached_bytes) is bytes and uncached_bytes == pattern,
             "Uncached full-block tag readback differs")
    physical, length, attempts = first
    return dict(profile=PROFILE, physical=hex(physical), length=length,
                attempts=attempts, boot_id=expected_boot_id, tag=expected_tag,
                captured_fields_stable=True, cached_uncached_tag_match=True,
                physical_retention_verified=False,
                layout_and_exclusive_lifetime_verified=False,
                launch_ready=False)
