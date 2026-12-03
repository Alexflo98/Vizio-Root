#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify selected archived watchdog code identities; never execute device code.

Requires an owner-supplied matching extracted module. This static identity check
is not a feeder suspension method, runtime thread inventory or reset guarantee.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path

MODULE_SHA = "6b957cdc00c1830879b99fbafc554e2cd4b91bf756759d0d7f9b3532fff12047"
MODULE_BYTES = 13476669
FUNCTIONS = [('_HWatchDogBody', 2875996, 116, '0c59fefe1f39fb6bb66f46db5986341e54ba617d6731b6a09c59d3ef1c7d1c17'), ('_WatchDogBody', 2876148, 416, '1abf97b05389671493d656bae3c42c4d79634e195ef09567f52b6c4f1c872e59'), ('_WatchDogSimIsr', 2876564, 84, '432a7c5b4b160536bc661bc0a2294166d74f1f19b09315baaedb3ca2e0974724'), ('PDWNC_WatchDogEnDis', 4004692, 116, 'e2ab0be0d8dc592b8f724b13b1c39e717d68e0c988f05426ebec43b92dd100e8'), ('PDWNC_CreateWatchDogThread', 4005112, 44, '793d99099992b768eb05ee7e0ce54983cf7f9eb027e4772454f85dbabc751e9a'), ('PDWNC_MTK_WatchDogInit', 2878176, 168, 'b9b15b319b9ae4feb0b773972e8dcdd7218394b70ce8c96f129b8d9f285fb087'), ('WDT_pm_suspend', 4005492, 80, '926b0a74b0791aa57b70fab28bb82ae1faa7fd2825cad428c0e22da32fab36da'), ('WDT_pm_resume', 4005572, 44, 'c9292521ec918cfa2eb6fba95560e62c0d8a640ae027682c85f3011abaaa4e77')]


def verify(path):
    with Path(path).open("rb") as stream:
        raw = stream.read(MODULE_BYTES + 1)
    if len(raw) != MODULE_BYTES or hashlib.sha256(raw).hexdigest() != MODULE_SHA:
        raise ValueError("Unsupported module identity")
    helper = Path(__file__).resolve().parents[1] / "owner-modules/arm_veneers.py"
    spec = importlib.util.spec_from_file_location("watchdog_profile_elf", helper)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    payload, _ = module.unsigned_payload(raw, explicitly_strip=True)
    elf = module.Elf(payload)
    rows = []
    for name, offset, length, digest in FUNCTIONS:
        matches = [s for i, s in enumerate(elf.symbols) if elf.symbol_name(i) == name]
        if len(matches) != 1:
            raise ValueError("Ambiguous/missing function: " + name)
        symbol = matches[0]
        if symbol[1:3] != (offset, length) or symbol[5] != elf.byname[".text"]:
            raise ValueError("Changed function layout: " + name)
        data = bytes(elf.parts[symbol[5]][offset:offset + length])
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError("Changed function bytes: " + name)
        relocations = []
        for index, header in enumerate(elf.headers):
            if header[1] != 9 or header[7] != symbol[5]:
                continue
            for at, info in module.REL.iter_unpack(elf.parts[index]):
                if offset <= at < offset + length:
                    relocations.append({"offset": at, "type": info & 255,
                                        "symbol": elf.symbol_name(info >> 8)})
        rows.append({"name": name, "offset": offset, "bytes": length,
                     "sha256": digest, "relocations": relocations})
    return {"schema": "mg186-watchdog-static-profile-v1",
            "status": "PASS_EXACT_ARCHIVED_FUNCTION_IDENTITIES",
            "module_sha256": MODULE_SHA, "functions": rows,
            "checker_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
            "elf_helper_sha256": hashlib.sha256(helper.read_bytes()).hexdigest(),
            "factory_code_executed": False, "device_access": False,
            "feeder_exclusion_established": False, "launch_ready": False,
            "limits": ["Static selected function identity and relocations only",
                       "Current running module, thread handles and scheduling state are not observed",
                       "Does not stop feeders, arm a watchdog or prove expiry while stock remains scheduled"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--module", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        report = verify(args.module)
        with args.output.open("x") as stream:
            stream.write(json.dumps(report, indent=2, sort_keys=True) + "\n")
    except (ValueError, OSError) as error:
        parser.exit(2, "Watchdog profile refused: " + str(error) + "\n")
    print(report["status"])


if __name__ == "__main__":
    main()
