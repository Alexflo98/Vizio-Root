#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Pure offline validation of the one-shot MG186 digital mute diagnostic logs.

The formats and report invariants come from owner_bootlog.c, usb_bootlog.h,
mute_diag_{probe,init}.c and aproc_mute{,_linux}.c. Complete supported failures
return digital_checks_passed=False. Incomplete, contradictory or unrecognized
evidence raises ValueError; loading the module alone is never a passing result.
These are unauthenticated observations, not an acoustic or audio-ready verdict.
"""
import hashlib
import re
import struct


RAM_BYTES = 65536
RAM_TEXT_BYTES = RAM_BYTES - 16
USB_BODY_LIMIT = 3 * 262144  # begin, explicit snapshot, end: separately bounded
MAGIC = 0x474f4c4f
TARGET = "owner-mute-diag"
PID = "owner-mute-diag-init: "
DIAG = "owner-mute-diag: "
U = r"(?:0|[1-9][0-9]{0,9})"
I = r"(?:0|-?[1-9][0-9]{0,9})"
X = r"(?:0|[1-9a-f][0-9a-f]{0,7})"
X8 = r"[0-9a-f]{8}"
ID = r"[0-9a-f]{32}"
CONSOLE_PREFIX = re.compile(r"^\[ *[0-9]+\.[0-9]{6}\] ")
KMSG = re.compile(r"(0|[1-9][0-9]{0,9}),(0|[1-9][0-9]{0,19}),"
                  r"(0|[1-9][0-9]{0,19}),([-c+]);(.*)")
PANIC = re.compile(r"kernel panic|\boops:|\bBUG:|unable to handle kernel|"
                   r"internal error:|\bsoft lockup\b|\bhard LOCKUP\b", re.I)


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _text(raw, label):
    # The archived vendor usb_init messages contain this exact ANSI reset.
    # Admit no other terminal controls. Keep the bytes in the returned text so
    # they cannot be stripped from, or conceal, a malformed target event.
    plain = raw.replace(b"\x1b[0m", b"")
    _require(all(b == 10 or b == 9 or 32 <= b <= 126 for b in plain),
             label + ": non-ASCII or control byte")
    _require(raw.endswith(b"\n"), label + ": incomplete final line")
    return raw.decode("ascii")


def _check_message(message):
    # Formatting must not split and hide a fault marker. Exact target matching
    # still uses the unchanged message, including the admitted reset sequence.
    _require(not PANIC.search(message.replace("\x1b[0m", "")),
             "kernel fault marker in logs")


def _contains_target(message):
    # Detect split/obscured target prefixes, then reject their original spelling
    # through exact event matching rather than ignoring an extra target line.
    return TARGET in message.replace("\x1b[0m", "")


def _ram(raw):
    _require(len(raw) == RAM_BYTES, "RAM log must be exactly 64 KiB")
    magic, stage, used, wraps = struct.unpack_from("<4I", raw)
    _require(magic == MAGIC and stage == 2 and wraps == 0,
             "RAM magic, completed logger stage or wrap count invalid")
    _require(0 < used < RAM_TEXT_BYTES, "RAM used count invalid")
    # The logger zeroes the entire allocation and only appends before a wrap.
    _require(not any(raw[16 + used:]), "RAM unused tail is not zero")
    events = []
    for line in _text(raw[16:16 + used], "RAM log").splitlines():
        message = CONSOLE_PREFIX.sub("", line, count=1)
        _check_message(message)
        if _contains_target(message):
            events.append(message)
    return events, used


def _unescape_kmsg(text):
    """Linux 3.18 devkmsg_read escapes controls, high bytes and backslashes."""
    out = bytearray()
    i = 0
    while i < len(text):
        c = text[i]
        if c != "\\":
            _require(32 <= ord(c) <= 126, "invalid raw kmsg message byte")
            out.append(ord(c)); i += 1
            continue
        escape = text[i:i + 4]
        _require(re.fullmatch(r"\\x[0-9a-f]{2}", escape) is not None,
                 "malformed kmsg escape")
        value = int(escape[2:], 16)
        _require(value < 32 or value >= 127 or value == 92,
                 "noncanonical kmsg escape")
        out.append(value); i += 4
    plain = out.replace(b"\x1b[0m", b"")
    _require(all(b in (9, 10) or 32 <= b <= 126 for b in plain),
             "unsupported control/non-ASCII kmsg payload")
    return out.decode("ascii")


def _usb(raw, run, trial):
    header = ("OWNER USB BOOT LOG\nrun=" + run + "\nusb_trial=" + trial + "\n").encode()
    _require(raw.startswith(header), "USB header or run/trial identity mismatch")
    body = raw[len(header):]
    _require(0 < len(body) <= USB_BODY_LIMIT, "USB body size invalid")
    events, last_seq, records = [], None, 0
    for line in _text(body, "USB log").splitlines():
        if line.startswith(" "):
            _require(last_seq is not None, "orphan kmsg dictionary continuation")
            message = _unescape_kmsg(line[1:])
            _check_message(message)
            _require(not _contains_target(message), "target event in kmsg dictionary")
            continue
        match = KMSG.fullmatch(line)
        _require(match is not None, "malformed USB kmsg record")
        priority, sequence, usec = map(int, match.group(1, 2, 3))
        _require(priority <= 0xffffffff and sequence <= 0xffffffffffffffff and
                 usec <= 0xffffffffffffffff, "kmsg integer overflow")
        _require(last_seq is None or sequence == last_seq + 1,
                 "kmsg records missing, duplicated or reordered")
        last_seq = sequence; records += 1
        message = _unescape_kmsg(match.group(5))
        _check_message(message)
        if _contains_target(message):
            # pr_info is facility 0/level 6; PID1's <6> write is LOG_USER/6.
            wanted = 14 if message.startswith(PID) else 6
            _require(priority == wanted, "target kmsg facility/priority mismatch")
            events.append(message)
    _require(records <= 3 * 4096, "USB snapshot record bound exceeded")
    return events, records


def _match(message, prefix, pattern, label, hex_fields=()):
    match = re.fullmatch(re.escape(prefix) + pattern, message)
    _require(match is not None, "malformed or out-of-order " + label + " event")
    result = {}
    for name, value in match.groupdict().items():
        if name == "run":
            result[name] = value
        else:
            number = int(value, 16 if name in hex_fields else 10)
            _require(-0x80000000 <= number <= 0xffffffff,
                     label + ": integer out of range")
            result[name] = number
    return result


def _pin(message, name, gpio, level):
    return _match(message, DIAG,
        name + " gpio=" + str(gpio) + " requested=" + str(level) +
        rf" phase=(?P<phase>{U}) drive_rc=(?P<drive_rc>{I}) valid=(?P<valid>{X})"
        rf" mismatched=(?P<mismatched>{X}) route=(?P<route>{U})"
        rf" direction=(?P<direction>{U}) output=(?P<output>{U}) input=(?P<input>{U})",
        name, ("valid", "mismatched"))


def _pin_check(pin, level):
    _require(pin["phase"] in range(4) and pin["drive_rc"] in (0, -2, -3),
             "invalid pin phase or drive result")
    _require((pin["phase"] == 3) == (pin["drive_rc"] == 0),
             "pin phase disagrees with drive result")
    _require(0 <= pin["valid"] <= 15 and 0 <= pin["mismatched"] <= 15,
             "unknown pin valid/mismatch bits")
    mismatch = 0
    for bit, key, expected, maximum in ((1, "route", 0, 7), (2, "direction", 1, 1),
                                       (4, "output", level, 1), (8, "input", level, 1)):
        value = pin[key]
        _require(0 <= value <= maximum, "pin readback out of range")
        if pin["valid"] & bit:
            if value != expected:
                mismatch |= bit
        else:
            _require(value == 0, "invalid pin readback must remain zero")
    _require(pin["mismatched"] == mismatch, "pin mismatch bits contradict valid readbacks")
    if pin["phase"] == 3:
        return 3, 3
    return pin["phase"] + (pin["drive_rc"] == -3), pin["phase"] + 1


def _diagnostic(events, run):
    """Require the complete 15-event PID1/diagnostic transaction."""
    _require(len(events) == 15, "missing, duplicated or extra target events")
    begin = _match(events[0], PID, rf"BEGIN run=(?P<run>{ID}); bounded digital mute register diagnostic; watchdog remains armed", "PID1 BEGIN")
    _require(begin["run"] == run, "PID1 BEGIN run mismatch")
    for index, label in ((1, "USB log setup"), (12, "USB snapshot"), (14, "USB log close")):
        value = _match(events[index], PID, re.escape(label) + rf" rc=(?P<rc>{I}) errno=(?P<errno>{I})", label)
        _require(value == {"rc": 0, "errno": 0}, label + " did not complete successfully")
    _match(events[2], DIAG, "BEGIN deadline_ns=5000000; digital observations only, valid bits required", "diagnostic BEGIN")
    claim = _match(events[3], DIAG, rf"CLAIM rc=(?P<rc>{I}) generation=(?P<generation>{U})", "CLAIM")
    _require(claim["rc"] == 0 and 0 < claim["generation"] <= 0xffffffff,
             "unsupported unsuccessful claim")
    assertion = _match(events[4], DIAG, rf"ASSERT rc=(?P<rc>{I}) core_ran=(?P<core_ran>{U}) writes=(?P<writes>{U}) deadline=(?P<deadline>{U}) core_rc=(?P<core_rc>{I})", "ASSERT")
    fields = ("output", "direction", "input", "mux205", "mux211")
    preflight = _match(events[5], DIAG, rf"PREFLIGHT valid=(?P<valid>{X})" +
                      "".join(rf" {key}=(?P<{key}>{X8})" for key in fields),
                      "PREFLIGHT", ("valid", *fields))
    amp, codec = _pin(events[6], "AMP", 205, 0), _pin(events[7], "CODEC", 211, 1)
    release = _match(events[8], DIAG, rf"RELEASE rc=(?P<rc>{I}) retained=(?P<retained>{U})", "RELEASE")
    end = _match(events[9], DIAG, rf"END assert_rc=(?P<assert_rc>{I}) release_rc=(?P<release_rc>{I}); digital checks only, electrical/acoustic mute and audio readiness unverified", "END")
    _require(end == {"assert_rc": assertion["rc"], "release_rc": release["rc"]},
             "END disagrees with assertion or release")
    _match(events[10], PID, "init_module attempted=1 rc=0 errno=0", "init_module")
    _match(events[11], PID, "RESULT module_loaded=1; register/pad checks do not prove electrical/acoustic mute", "RESULT")
    final = _match(events[13], PID, rf"FINAL run=(?P<run>{ID}) module_loaded=1", "FINAL")
    _require(final["run"] == run, "PID1 FINAL run mismatch")

    _require(assertion["core_ran"] in (0, 1) and assertion["deadline"] in (0, 1) and
             0 <= assertion["writes"] <= 6, "invalid assertion flags/write count")
    valid = preflight["valid"]
    _require(valid in (0, 1, 3, 7, 15, 31), "preflight valid bits are not a read prefix")
    gate = ((preflight["direction"] & 0x820) == 0x820 and
            not (preflight["mux205"] & (7 << 15)) and
            not (preflight["mux211"] & (7 << 6)))
    if not assertion["core_ran"]:
        _require(assertion["writes"] == 0 and assertion["core_rc"] == 0 and
                 not any(amp.values()) and not any(codec.values()),
                 "unexecuted core contains pin evidence or writes")
        if assertion["deadline"]:
            _require(assertion["rc"] == -110 and valid != 31,
                     "incoherent preflight deadline failure")
            # A post-read deadline can leave a value in the first invalid slot.
            # Later slots have never been touched and must still be zero.
            count = bin(valid).count("1")
            _require(not any(preflight[key] for key in fields[count + 1:]),
                     "preflight data exists after the failed read")
            outcome = "preflight_deadline"
        elif valid == 31:
            _require(assertion["rc"] == -1 and not gate, "incoherent preflight refusal")
            outcome = "preflight_refused"
        else:
            _require(valid == 0 and not any(preflight[key] for key in fields) and
                     assertion["rc"] in (-1, -11, -16, -114),
                     "unsupported incomplete assertion report")
            outcome = "admission_refused"
    else:
        _require(valid == 31 and gate, "executed core lacks admitted preflight")
        lo_a, hi_a = _pin_check(amp, 0); lo_c, hi_c = _pin_check(codec, 1)
        _require(lo_a + lo_c <= assertion["writes"] <= hi_a + hi_c,
                 "write count contradicts pin phases")
        pins = (amp, codec)
        core_rc = (-2 if any(p["drive_rc"] == -2 or p["valid"] != 15 for p in pins)
                   else -3 if any(p["drive_rc"] or p["mismatched"] for p in pins) else 0)
        _require(assertion["core_rc"] == core_rc, "core result contradicts pin reports")
        if assertion["deadline"]:
            _require(assertion["rc"] == -110 and core_rc == -2,
                     "incoherent core deadline failure")
            outcome = "core_deadline"
        else:
            _require(assertion["rc"] == (-5 if core_rc else 0),
                     "Linux assertion result contradicts core result")
            outcome = {0: "digital_checks_passed", -2: "core_io_failure", -3: "core_mismatch"}[core_rc]
    # Any attempted write permanently retains the lease. These are the complete
    # supported release outcomes; unexpected release failures fail closed.
    expected_release = {"rc": -16, "retained": 1} if assertion["writes"] else {"rc": 0, "retained": 0}
    _require(release == expected_release, "release does not match write retention")
    return {"outcome": outcome, "digital_checks_passed": outcome == "digital_checks_passed",
            "claim": claim, "assertion": assertion, "preflight": preflight,
            "pins": {"amplifier": amp, "codec": codec}, "release": release,
            "module_loaded": True}


def parse_logs(ram_cached: bytes, ram_uncached: bytes, usb_log: bytes, *,
               expected_run: str, expected_usb_trial: str) -> dict:
    """Validate exact cached/uncached retained RAM and raw USB devkmsg bytes."""
    for value, label in ((expected_run, "run"), (expected_usb_trial, "USB trial")):
        _require(isinstance(value, str) and re.fullmatch(ID, value) is not None,
                 "expected " + label + " must be 32 lowercase hexadecimal characters")
    _require(all(isinstance(value, bytes) for value in (ram_cached, ram_uncached, usb_log)),
             "all log inputs must be bytes")
    _require(len(ram_cached) == len(ram_uncached) == RAM_BYTES and ram_cached == ram_uncached,
             "cached/uncached RAM log lengths or contents disagree")
    ram_events, used = _ram(ram_cached)
    usb_events, records = _usb(usb_log, expected_run, expected_usb_trial)
    _require(len(ram_events) == 15 and len(usb_events) == 14 and ram_events[:-1] == usb_events,
             "RAM/USB target event sequence mismatch or incomplete transaction")
    result = _diagnostic(ram_events, expected_run)
    result.update(schema="mg186-mute-result-log-v1", run=expected_run, usb_trial=expected_usb_trial,
                  evidence_complete=True, electrical_mute_verified=False,
                  acoustic_mute_verified=False, audio_ready=False,
                  kernel_identity_cryptographically_verified=False,
                  ram_used=used, usb_records=records,
                  target_events={"ram": len(ram_events), "usb": len(usb_events)},
                  log_sha256={"ram_cached": hashlib.sha256(ram_cached).hexdigest(),
                              "ram_uncached": hashlib.sha256(ram_uncached).hexdigest(),
                              "usb": hashlib.sha256(usb_log).hexdigest()},
                  limits=["Digital register and input-sampler observations only",
                          "No electrical/acoustic mute, audio readiness, or settling-time proof",
                          "Logs alone do not prove kernel identity, exclusive ownership, or watchdog causality"])
    return result
