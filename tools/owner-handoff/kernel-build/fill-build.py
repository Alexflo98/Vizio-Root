#!/usr/bin/env python3
"""Build the kernel, streaming compile output live, and on each 'file missing'
error fill the file from the public Hisense MediaTek Linux 3.18 tree (which has
the vendor files Panasonic's GPL drop omits), then retry. Run from inside the
linux-3.18 source dir.

Produces the *faithful* owner kernel (eMMC and all drivers enabled). The Hisense
tree is MT5886 and the target is MT5597 (same mt53xx family), so most missing
headers/sources match; a genuine compile error stops the loop for inspection.
"""
import os
import re
import subprocess
import sys
import urllib.request

HISENSE = ("https://raw.githubusercontent.com/opensource-hisense/SmartTV-Series9/"
           "edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/")
CC = os.environ.get("CROSS_COMPILE", "")
NCPU = os.cpu_count() or 2
MAKE = ["make", "-j%d" % NCPU, "ARCH=arm", "CROSS_COMPILE=%s" % CC,
        "HOSTCFLAGS=-fcommon -w", "KCFLAGS=-Wno-error", "zImage"]


def fetch(relpath):
    relpath = relpath.lstrip("./")
    if not relpath or ".." in relpath.split("/"):
        return False
    try:
        with urllib.request.urlopen(HISENSE + relpath, timeout=40) as r:
            if r.status != 200:
                return False
            data = r.read()
    except Exception:
        return False
    os.makedirs(os.path.dirname(relpath) or ".", exist_ok=True)
    with open(relpath, "wb") as f:
        f.write(data)
    return True


def run_make(attempt):
    """Run make, streaming each line live; return (rc, tail_text)."""
    print("\n========== make attempt %d ==========" % attempt, flush=True)
    tail = []
    p = subprocess.Popen(MAKE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, bufsize=1)
    for line in p.stdout:
        sys.stdout.write(line)
        tail.append(line)
        if len(tail) > 3000:
            del tail[:1000]
    p.wait()
    sys.stdout.flush()
    return p.returncode, "".join(tail)


def main():
    filled = 0
    for attempt in range(1, 201):
        rc, out = run_make(attempt)
        if rc == 0:
            print("=== BUILD OK after %d Hisense fills ===" % filled, flush=True)
            return 0

        hm = re.search(r"fatal error:\s*(\S+):\s*No such file", out)
        om = re.search(r"\*\*\* \[[^\]]*?:\s*(\S+\.o)\]", out)
        if hm:
            hdr = hm.group(1)
            d = os.path.dirname(om.group(1)) if om else ""
            cands = []
            for c in (os.path.join(d, hdr), hdr, os.path.join(d, os.path.basename(hdr))):
                if c not in cands:
                    cands.append(c)
            for c in cands:
                if fetch(c):
                    print(">> filled header %s" % c, flush=True)
                    filled += 1
                    break
            else:
                print("!! could not fetch header %r (obj %s)" % (hdr, om and om.group(1)), flush=True)
                return 1
            continue

        sm = re.search(r"No rule to make target '(\S+\.o)'", out)
        if sm:
            src = sm.group(1)[:-2] + ".c"
            if fetch(src):
                print(">> filled source %s" % src, flush=True)
                filled += 1
                continue
            print("!! could not fetch source %s" % src, flush=True)
            return 1

        print("!! stopped on a real build error (not a missing file) after %d fills" % filled, flush=True)
        return 2
    print("!! too many fills", flush=True)
    return 3


if __name__ == "__main__":
    sys.exit(main())
