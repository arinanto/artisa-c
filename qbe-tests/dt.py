#!/usr/bin/env python3
"""Differential test ladder for the QBE `artisa` backend.

Every test is one QBE IL file defining `f`. It is compiled twice: for the host
(amd64_sysv, linked against hostmain.c) and for ArtISA (run on artvm), and the
two results are compared. The host is the reference implementation, so this
catches codegen bugs that a hand-computed expected value would not.

A `w` test is compared as int32 -- that is what the IL's `w` return means -- and
an `l` test as the full int64. The ArtISA result is read from the state dump's
R0 because there is no exit status on ArtVM.

    ./dt.py                 # every test
    ./dt.py t_div.ssa       # just these

Paths default to the trees this was written against; override with QBE and
ARTVM.
"""
import glob
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
QBE = os.environ.get("QBE", os.path.join(HERE, "../qbe/qbe"))
ARTVM = os.environ.get(
    "ARTVM", os.path.join(HERE, "../../artvm/target/release/artvm"))
STUB = open(os.path.join(HERE, "stub.asm")).read()


def wide(path):
    for line in open(path):
        if line.strip().startswith("export function l"):
            return True
    return False


def host(path):
    subprocess.run([QBE, "-t", "amd64_sysv", path, "-o", "/tmp/dt.s"],
                   check=True, capture_output=True)
    subprocess.run(["cc", "-o", "/tmp/dt", "/tmp/dt.s",
                    os.path.join(HERE, "hostmain.c")], check=True)
    out = subprocess.run(["/tmp/dt"], check=True, capture_output=True,
                         text=True).stdout
    return out.strip()


def artisa(path, w):
    subprocess.run([QBE, "-t", "artisa", path, "-o", "/tmp/dt_a.asm"],
                   check=True, capture_output=True)
    asm = open("/tmp/dt_a.asm").read()
    body = "\n".join(l for l in asm.splitlines() if not l.startswith("#include"))
    full = os.path.join("/tmp", "dt_a_full.asm")
    with open(full, "w") as f:
        # the compiler emits its own #include; concatenating a second one is
        # what the future "linker" step has to strip, so strip it here
        f.write('#include "artisa.ruleset.asm"\n' + STUB + body + "\n")
    p = subprocess.run([ARTVM, "asm", full, "--run"],
                       capture_output=True, text=True)
    if p.returncode != 0:
        return "VM FAIL rc=%d %s" % (p.returncode, p.stderr.strip()[:200])
    for line in p.stdout.splitlines():
        if line.strip().startswith("R0 :"):
            v = int(line.split()[2], 16)
            if w:
                v &= 0xFFFFFFFF
                return str(v - (1 << 32) if v & 0x80000000 else v)
            return str(v - (1 << 64) if v & (1 << 63) else v)
    return "no R0"


def i32(s):
    v = int(s) & 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def main(argv):
    names = [os.path.join(HERE, a) if os.sep not in a else a
             for a in (argv or sorted(glob.glob(os.path.join(HERE, "*.ssa"))))]
    bad = 0
    for path in names:
        n = os.path.basename(path)
        h = host(path)
        w = not wide(path)
        a = artisa(path, w)
        if a.startswith("VM FAIL") or a == "no R0":
            print("%-24s ARTISA %s" % (n, a))
            bad += 1
            continue
        ok = (i32(h) == i32(a)) if w else (int(h) == int(a))
        bad += not ok
        print("%-24s host=%-22s artisa=%-22s %s"
              % (n, h, a, "ok" if ok else "MISMATCH"))
    print("\n%d/%d passed" % (len(names) - bad, len(names)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
