#!/usr/bin/env python3
"""Shows a data object of the game in forms useful for writing C initializers.

  dataobj.py <work dir> <module> <symbol>
  dataobj.py <work dir> <module> <symbol>+0x6B0   the object holding base+offset (a function addresses a whole
                                       .rodata pool through one base symbol), then that object
  dataobj.py <work dir> --selftest    decode every data object of every module and compare it with the
                                       bytes and relocations of the dtk .o files (run after a dtk upgrade)

Prints, per 4-byte word: offset, hex, relocation target (pointer to another symbol) or the word as
signed int / float (plus the double value where dtk wrote a .double), then every
NUL-terminated string (ASCII or Shift-JIS) with a C-escaped literal.
Reads the dtk asm data files (<work>/dtk/out/<module>/asm, DOL: <work>/dtk/out/asm).

dtk details handled (verified byte for byte against the dtk .o files, see docs/DECOMP.md):
  - `.4byte 0xFFFF0000 # NaN` / `.8byte 0x... # NaN`: dtk's comment says the word read as a float is a
    NaN. These are plain constants (colours {FF,FF,00,00}, masks, s16 pairs...), never pointers.
  - `.8byte` (8 bytes), `.rel sym, .L_label` (4-byte pointer), `.string16` (UTF-16BE + NUL),
    `.L_label:` lines inside an object (no data), `.float inf/-inf`.
"""
import re
import struct
import sys
from pathlib import Path

WIDTH = {".byte": 1, ".2byte": 2, ".4byte": 4, ".8byte": 8}


def asm_dir(work, module):
    return work / "dtk" / "out" / ("asm" if module == "main" else f"{module}/asm")


def object_lines(work, module, symbol):
    for f in sorted(asm_dir(work, module).glob("auto_*.s")):
        if f.name.endswith("_text.s"):
            continue
        lines, inside = [], False
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            if re.match(r'^\.obj "?' + re.escape(symbol.strip('"')) + r'"?,', line):
                inside = True
                continue
            if inside and line.startswith(".endobj"):
                return f.name, lines
            if inside:
                lines.append(line)
    return None, None


def resolve_offset(work, module, symbol, offset):
    """The object that contains symbol+offset (functions address a .rodata pool through one base symbol, so
    offsets often run past the base object): (object name, offset inside it) or (None, None)."""
    for f in sorted(asm_dir(work, module).glob("auto_*.s")):
        if f.name.endswith("_text.s"):
            continue
        objs, start = [], None
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            m = re.match(r"^# \.\w+:(0x[0-9A-Fa-f]+) \| \S+ \| size: (0x[0-9A-Fa-f]+)", line)
            if m:
                start = (int(m.group(1), 16), int(m.group(2), 16))
            m = re.match(r"^\.obj (\S+),", line)
            if m and start:
                objs.append((m.group(1).strip('"'), start[0], start[1]))
        base = next((o for o in objs if o[0] == symbol.strip('"')), None)
        if base:
            a = base[1] + offset
            for name, st, size in objs:
                if st <= a < st + size:
                    return name, a - st
    return None, None


def strip_comment(s):
    """The directive without a trailing `# comment` (a '#' inside a string literal is kept)."""
    quoted = escaped = False
    for i, ch in enumerate(s):
        if quoted:
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                quoted = False
        elif ch == '"':
            quoted = True
        elif ch == "#":
            return s[:i].rstrip()
    return s


def unquote(arg):
    body = arg.strip()[1:-1]
    return body.encode("latin-1", "replace").decode("unicode_escape")


def decode(lines):
    """bytes, {offset: relocation target}, {offset: (directive, size)} for one object's asm lines."""
    data, relocs, items = bytearray(), {}, {}
    for line in lines:
        s = strip_comment(line.strip())
        if not s or s.startswith(("/*", ".hidden", ".global", ".local", ".weak", ".type", ".size")):
            continue
        if re.match(r"^[.\w$@]+:$", s):  # local label (target of a .rel), no data
            continue
        parts = s.split(None, 1)
        d, arg = parts[0], (parts[1] if len(parts) > 1 else "")
        start = len(data)
        if d in (".string", ".asciz"):
            data += unquote(arg).encode("latin-1", "replace") + b"\0"
        elif d == ".ascii":
            data += unquote(arg).encode("latin-1", "replace")
        elif d == ".string16":
            data += unquote(arg).encode("utf-16-be") + b"\0\0"
        elif d in (".skip", ".zero", ".space"):
            n, *fill = [int(x, 0) for x in arg.split(",")]
            data += bytes([fill[0] & 0xFF if fill else 0]) * n
        elif d == ".balign":
            n = int(arg.split(",")[0], 0)
            data += bytes(-len(data) % n)  # object starts are aligned at least as much in dtk output
        elif d == ".float":
            for x in arg.split(","):
                data += struct.pack(">f", float(x))
        elif d == ".double":
            for x in arg.split(","):
                data += struct.pack(">d", float(x))
        elif d == ".rel":  # .rel sym, .L_label = pointer to the label inside sym
            sym, label = [x.strip() for x in arg.split(",")]
            relocs[len(data)] = f"{label} (inside {sym})"
            data += bytes(4)
        elif d in WIDTH:
            width = WIDTH[d]
            for item in arg.split(","):
                item = item.strip()
                try:
                    data += (int(item, 0) & ((1 << (8 * width)) - 1)).to_bytes(width, "big")
                except ValueError:
                    relocs[len(data)] = item
                    data += bytes(width)
        else:
            raise ValueError(f"dataobj.py: unknown directive in data object: {line.strip()}")
        items[start] = (d, len(data) - start)
    return bytes(data), relocs, items


def to_bytes(lines):
    """bytes + {offset: relocation symbol}"""
    data, relocs, _ = decode(lines)
    return data, relocs


def c_escape(b):
    out = ""
    for ch in b:
        if ch == 0x22:
            out += '\\"'
        elif ch == 0x5C:
            out += "\\\\"
        elif 0x20 <= ch < 0x7F:
            out += chr(ch)
        elif ch == 0x0A:
            out += "\\n"
        else:
            out += f"\\x{ch:02X}"
    return out


def _elf_objects(path):
    """{symbol: (bytes or None for .bss, set of relocated offsets)} of a dtk ELF32 big-endian object."""
    b = path.read_bytes()
    shoff = struct.unpack_from(">I", b, 0x20)[0]
    shentsize, shnum = struct.unpack_from(">HH", b, 0x2E)
    secs = [struct.unpack_from(">10I", b, shoff + i * shentsize) for i in range(shnum)]

    def name(tab, off):
        o = secs[tab][4] + off
        return b[o:b.index(b"\0", o)].decode("latin-1")

    relocs = {}
    for s in secs:
        if s[1] == 4:  # SHT_RELA: r_offset, r_info, r_addend
            relocs.setdefault(s[7], set()).update(struct.unpack_from(">I", b, s[4] + j * 12)[0] for j in range(s[5] // 12))
    out = {}
    for s in secs:
        if s[1] != 2:  # SHT_SYMTAB
            continue
        for j in range(s[5] // 16):
            nm, val, size, _info, _other, shndx = struct.unpack_from(">IIIBBH", b, s[4] + j * 16)
            if shndx == 0 or shndx >= len(secs):
                continue
            sec = secs[shndx]
            data = None if sec[1] == 8 else b[sec[4] + val:sec[4] + val + size]  # SHT_NOBITS
            rel = {o - val for o in relocs.get(shndx, ()) if val <= o < val + size}
            out.setdefault(name(s[6], nm), (data, size, rel))
    return out


def selftest(work):
    """Decodes every data object and compares it with the dtk .o file (bytes outside relocations, relocation
    offsets, sizes). Returns the number of mismatching objects."""
    out = work / "dtk" / "out"
    dirs = [out / "asm"] + sorted(d / "asm" for d in out.iterdir() if (d / "asm").is_dir())
    total = bad = 0
    for asm in dirs:
        for f in sorted(asm.glob("auto_*.s")):
            if f.name.endswith(("_text.s", "_init.s")):
                continue
            elf = _elf_objects(asm.parent / "obj" / (f.stem + ".o"))
            cur, lines = None, []
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                m = re.match(r"^\.obj (\S+),", line)
                if m:
                    cur, lines = m.group(1).strip('"'), []
                elif cur and line.startswith(".endobj"):
                    total += 1
                    data, rel, _ = decode(lines)
                    orig, size, erel = elf[cur]
                    problem = None
                    if len(data) != size:
                        problem = f"size 0x{len(data):X} != 0x{size:X}"
                    elif orig is not None:
                        a, o = bytearray(data), bytearray(orig)
                        for k in erel | set(rel):
                            a[k:k + 4] = o[k:k + 4] = bytes(len(a[k:k + 4]))
                        if erel != set(rel):
                            problem = f"relocations differ at {sorted(erel ^ set(rel))[:4]}"
                        elif a != o:
                            problem = f"bytes differ from +0x{next(i for i in range(len(a)) if a[i] != o[i]):X}"
                    if problem:
                        bad += 1
                        print(f"{asm.parent.name}/{f.name} {cur}: {problem}")
                    cur = None
                elif cur:
                    lines.append(line)
    print(f"{total} data objects checked, {bad} mismatches")
    return bad


def main():
    if len(sys.argv) == 3 and sys.argv[2] == "--selftest":
        return 1 if selftest(Path(sys.argv[1])) else 0
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    work, module, symbol = Path(sys.argv[1]), sys.argv[2], sys.argv[3]
    m = re.match(r"^(.+)\+(0x[0-9A-Fa-f]+|\d+)$", symbol)
    if m:  # base+offset as in `lfs f1, 0x6b0(r31)` with r31 = base: show the object that holds it
        name, off = resolve_offset(work, module, m.group(1), int(m.group(2), 0))
        if name is None:
            print(f"{symbol}: not inside any data object of {module}")
            return 1
        print(f"{symbol} = {name}+0x{off:X}")
        symbol = name
    fname, lines = object_lines(work, module, symbol)
    if lines is None:
        print(f"{symbol} not found in {asm_dir(work, module)}")
        return 1
    data, relocs, items = decode(lines)
    print(f"{symbol} ({module}, {fname}): {len(data)} bytes, {len(relocs)} pointers")
    for off in range(0, len(data) - len(data) % 4, 4):
        w = data[off:off + 4]
        if off in relocs:
            print(f"  +0x{off:04X}  -> {relocs[off]}")
            continue
        u = int.from_bytes(w, "big")
        s = u - (1 << 32) if u & 0x80000000 else u
        f = struct.unpack(">f", w)[0]
        fs = f"{f:.9g}" if f != f or abs(f) == float("inf") or (abs(f) < 1e12 and (f == 0 or abs(f) > 1e-12)) else "-"
        extra = ""
        d, size = items.get(off, (None, 0))
        if d == ".double" and size == 8 and off + 8 <= len(data):
            extra = f"  double {struct.unpack('>d', data[off:off + 8])[0]:.17g}"
        print(f"  +0x{off:04X}  {w.hex()}  int {s:<11d} float {fs}{extra}")
    if len(data) % 4:
        print(f"  tail: {data[len(data) - len(data) % 4:].hex()}")
    print("strings:")
    for m in re.finditer(rb"(?:[\x20-\x7e\x0a]|[\x81-\x9f\xe0-\xef][\x40-\xfc])+\x00", data):
        raw = m.group()[:-1]
        if len(raw) < 2:
            continue
        try:
            text = raw.decode("shift_jis")
        except UnicodeDecodeError:
            text = raw.decode("latin-1")
        print(f"  +0x{m.start():04X}  \"{c_escape(raw)}\"   ({text})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
