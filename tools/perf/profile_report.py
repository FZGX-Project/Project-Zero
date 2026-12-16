#!/usr/bin/env python3
"""Report of a sampling profile written by `ProjectZero --profile FILE` (src/app/profiler.h).

usage: python -I tools/perf/profile_report.py PROFILE EXE [--top N] [--thread busy|all|TID] [--symbolizer PATH]
                                              [--frames A-B] [--perf-csv CSV --slower-than MS]

Every sample line is "s TID FRAME addr0 addr1 ..." (leaf first, addresses as module+0xoffset; FRAME = the
presented frame being produced, as numbered by --perf-csv). --frames limits the report to a range of frames,
--perf-csv with --slower-than to the frames whose game CPU time (cpu_ms) exceeded MS. Addresses in EXE
are resolved to function names with llvm-symbolizer (the exe carries DWARF debug information in
RelWithDebInfo builds); other modules are reported by module name. Samples whose leaf is in a system
wait (ntdll/kernel waits, sleeps) count as idle and are left out, so the report shows where the busy
threads spend their time:
  - flat: functions at the top of the stack (exclusive time)
  - inclusive: functions anywhere on the stack (each counted once per sample)
"""
import argparse
import collections
import os
import shutil
import struct
import subprocess
import sys

IDLE_MODULES = ("ntdll.dll", "win32u.dll", "KERNELBASE.dll", "kernel32.dll", "KERNEL32.DLL")


def image_base(exe):
    with open(exe, "rb") as f:
        data = f.read(4096)
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    magic = struct.unpack_from("<H", data, pe + 24)[0]
    if magic == 0x20B:  # PE32+
        return struct.unpack_from("<Q", data, pe + 24 + 24)[0]
    return struct.unpack_from("<I", data, pe + 24 + 28)[0]


def symbolize(exe, offsets, symbolizer):
    base = image_base(exe)
    names = {}
    offs = sorted(offsets)
    inp = "".join("0x%x\n" % (base + o - 1 if o else base) for o in offs)  # return addresses: look up the call
    out = subprocess.run([symbolizer, "--obj=" + exe, "--functions=linkage", "--demangle", "--no-inlines"], input=inp,
                         capture_output=True, text=True).stdout.split("\n")
    # output: function line, file:line line, blank line per address
    i = 0
    for o in offs:
        while i < len(out) and out[i] == "":
            i += 1
        fn = out[i] if i < len(out) else "?"
        i += 2
        names[o] = fn
    return names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("profile")
    ap.add_argument("exe")
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--thread", default="busy", help="busy (default), all, or a thread id")
    ap.add_argument("--symbolizer", default=shutil.which("llvm-symbolizer") or "llvm-symbolizer")
    ap.add_argument("--frames", help="A-B: only samples of frames A..B")
    ap.add_argument("--perf-csv", help="ProjectZero --perf-csv file of the same run (for --slower-than)")
    ap.add_argument("--slower-than", type=float, help="only frames whose cpu_ms exceeded this")
    a = ap.parse_args()
    keep = None
    if a.frames:
        lo, _, hi = a.frames.partition("-")
        keep = set(range(int(lo), int(hi or lo) + 1))
    if a.perf_csv and a.slower_than is not None:
        slow = set()
        with open(a.perf_csv) as f:
            next(f)
            for line in f:
                c = line.split(",")
                if float(c[2]) > a.slower_than:
                    slow.add(int(c[0]))
        keep = slow if keep is None else keep & slow
        print("frames slower than %.1f ms: %d" % (a.slower_than, len(keep)))
    exe_name = os.path.basename(a.exe).lower()

    samples = []
    with open(a.profile) as f:
        for line in f:
            p = line.split()
            if not p or p[0] != "s":
                continue
            if keep is not None and int(p[2]) not in keep:
                continue
            samples.append((p[1], p[3:]))
    offsets = set()
    for _, st in samples:
        for x in st:
            m, _, o = x.rpartition("+0x")
            if m.lower() == exe_name:
                offsets.add(int(o, 16))
    names = symbolize(a.exe, offsets, a.symbolizer)

    def name(x):
        m, _, o = x.rpartition("+0x")
        if m.lower() == exe_name:
            return names.get(int(o, 16), x)
        return m

    flat = collections.Counter()
    incl = collections.Counter()
    per_thread = collections.Counter()
    busy = 0
    total = 0
    for tid, st in samples:
        if a.thread not in ("busy", "all") and tid != a.thread:
            continue
        total += 1
        if not st:
            continue
        leaf_mod = st[0].rpartition("+0x")[0]
        if a.thread == "busy" and leaf_mod in IDLE_MODULES:
            continue
        busy += 1
        per_thread[tid] += 1
        flat[name(st[0])] += 1
        seen = set()
        for x in st:
            n = name(x)
            if n not in seen:
                seen.add(n)
                incl[n] += 1
    print("samples %d, counted %d" % (total, busy))
    print("threads:", ", ".join("%s: %d" % kv for kv in per_thread.most_common(8)))
    print("\n-- flat (exclusive)")
    for n, c in flat.most_common(a.top):
        print("%6.2f%% %6d  %s" % (100.0 * c / max(1, busy), c, n))
    print("\n-- inclusive")
    for n, c in incl.most_common(a.top):
        print("%6.2f%% %6d  %s" % (100.0 * c / max(1, busy), c, n))


if __name__ == "__main__":
    sys.exit(main())
