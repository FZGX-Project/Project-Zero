#!/usr/bin/env python3
"""Checks a play folder made by tools/package/make_play_folder.sh, and the licence table it is made from.

Read only: it opens files and never changes or runs anything, so it can be used by hand on any folder (a release
folder, an updated player folder, an unzipped release zip). Used by ctest package_licenses_table, package_play_folder
and package_play_folder_update (tests/cmake/v090_package.cmake).

  python -I tools/package/check_play_folder.py --table-only [--source REPO]
      The licence table src/app/ui/licenses_table.h (the About page's rows, one licence file each in the play folder's
      licenses\\): every folder of third_party/ is the source of a row, every row's third_party source exists, the
      other sources are the known ones outside the repository or a text file of tools/package (a notice kept in the
      repository: its licence file is that file byte for byte), the file names are unique and plain (no spaces).

  python -I tools/package/check_play_folder.py FOLDER [--source REPO] [--build BUILD] [--sdl3 FILE] [--symbols DIR]
                                                      [--zip FILE] [--player-folder]
      The folder in the release layout: at the top exactly ProjectZero.exe, SDL3.dll, HOW_TO_PLAY.txt, "Restore a save
      backup.bat" and licenses\\ (--player-folder: an updated player's folder, which may also have data\\, save\\ and
      symbols\\); licenses\\ holds exactly the table's files and the program's own licence (a byte copy of LICENSE),
      each with its copyright notice; HOW_TO_PLAY.txt is the repository's text with CRLF line ends; the batch file
      starts the program with --restore-saves --console; ProjectZero.exe has its application manifest (Common
      Controls 6: the message boxes' buttons fit their texts); ProjectZero.exe and SDL3.dll import only DLLs that every
      Windows 10 / 11 has, nothing delay-loaded; the program has no debug information but its symbol table; no file
      with a game data extension (scripts/check-no-game-data.sh's list) and nothing over 1 MiB but the two programs.
      --build: the build the folder was made from (its CMakeCache.txt): the program has the build program's
      subsystem, the MinGW-w64 runtime licence is the toolchain's file byte for byte, SDL3.dll is the build's (or
      --sdl3 FILE). --symbols DIR: the archive of full programs by build id (make_play_folder.sh --symbols DIR, or the
      folder's own symbols\\): DIR/<build id>/ProjectZero.exe is the full program of the folder's program.
      --zip FILE: the release zip holds the folder as its top folder ProjectZero\\, file for file.
      No file of the folder may name the build PC's folders: absolute source file paths, the repository's and the
      build's folders, the user's profile folder (the top CMakeLists.txt makes __FILE__ relative; a hit fails).
"""

import argparse
import hashlib
import os
import re
import struct
import sys
import zipfile

EXE = "ProjectZero.exe"
DLL = "SDL3.dll"
BAT = "Restore a save backup.bat"
HOW_TO_PLAY = "HOW_TO_PLAY.txt"
TABLE = os.path.join("src", "app", "ui", "licenses_table.h")
# the sources of table rows that are not folders of this repository (licenses_table.h's comment)
OUTSIDE_SOURCES = {"SDL 3 package", "toolchain", "Vulkan SDK"}
# a row whose source is a text file of this folder of the repository: its licence file is that file byte for byte
NOTICE_SOURCE_DIR = "tools/package/"
# DLLs the programs may import: they come with every Windows 10 / 11 (the UCRT's api sets are part of Windows since
# Windows 10); SDL3.dll ships in the folder. A new import fails the check: add it here only if every Windows has it.
EXE_IMPORTS = {"kernel32.dll", "user32.dll", "shell32.dll", "dbghelp.dll", "sdl3.dll"}
EXE_IMPORT_RE = re.compile(r"^api-ms-win-crt-[a-z]+-l1-1-0\.dll$")
SDL_IMPORTS = {"advapi32.dll", "gdi32.dll", "imm32.dll", "kernel32.dll", "oleaut32.dll", "setupapi.dll",
               "shell32.dll", "user32.dll", "version.dll", "winmm.dll", "msvcrt.dll", "ole32.dll"}
BAT_LINE = '"%~dp0ProjectZero.exe" --restore-saves --console'
MAX_EXE_BYTES = 20 * 1024 * 1024
MAX_OTHER_BYTES = 1024 * 1024
# strings that name the build PC's folders: absolute paths of source files (as __FILE__ leaves them in a program
# without -fmacro-prefix-map); with the repository's and the build's own folders and the user's profile folder each
# one is a failure
SOURCE_PATH_RE = re.compile(rb"[A-Za-z]:[\\/][\x21-\x7e]*?\.(?:c|cc|cpp|cxx|h|hpp|inc)(?![A-Za-z0-9])")


class Problems:
    def __init__(self):
        self.items = []

    def add(self, text):
        self.items.append(text)
        print(f"check_play_folder: FAILED: {text}")


# ---- the licence table ----------------------------------------------------------------------------------------------

def c_literals(text):
    return [s.replace('\\"', '"').replace("\\\\", "\\") for s in re.findall(r'"((?:[^"\\]|\\.)*)"', text)]


def read_table(source, problems):
    """The rows of licenses_table.h as tuples (part, used_for, license, file, source) and the program's licence file."""
    path = os.path.join(source, TABLE)
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except OSError as e:
        problems.add(f"no licence table {path} ({e.strerror})")
        return [], None
    text = re.sub(r"//[^\n]*", "", text)  # (comments)
    m = re.search(r"kProgramLicenseFile\s*=\s*\"([^\"]+)\"", text)
    program = m.group(1) if m else None
    if not program:
        problems.add(f"{path}: no kProgramLicenseFile = \"...\"")
    m = re.search(r"kLicenses\[\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if not m:
        problems.add(f"{path}: no table kLicenses[] = {{ ... }};")
        return [], program
    rows = []
    for body in re.findall(r"\{([^{}]*)\}", m.group(1)):
        literals = c_literals(body)
        rest = re.sub(r'"((?:[^"\\]|\\.)*)"', "", body)
        if len(literals) != 5 or rest.replace(",", "").strip():
            problems.add(f"{path}: a row is not five plain string literals: {{{body.strip()}}}")
            continue
        rows.append(tuple(literals))
    if not rows:
        problems.add(f"{path}: the table has no rows")
    return rows, program


def check_table(source, problems):
    rows, program = read_table(source, problems)
    files = [r[3] for r in rows]
    for part, used_for, license_, file, src in rows:
        if not part or not used_for or not license_:
            problems.add(f"licence table: the row of {file!r} has an empty part, use or licence")
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*\.txt", file):
            problems.add(f"licence table: the file name {file!r} of {part!r} is not a plain name ending in .txt "
                         "(letters, digits, '.', '_', '-'; no spaces)")
        if src.startswith("third_party/"):
            if not os.path.isdir(os.path.join(source, src)):
                problems.add(f"licence table: the source {src} of {part!r} is not a folder of the repository")
        elif src.startswith(NOTICE_SOURCE_DIR):
            if not re.fullmatch(r"tools/package/[A-Za-z0-9][A-Za-z0-9._-]*\.txt", src) or \
                    not os.path.isfile(os.path.join(source, src)):
                problems.add(f"licence table: the source {src} of {part!r} is not a text file of tools/package")
        elif src not in OUTSIDE_SOURCES:
            problems.add(f"licence table: the source {src!r} of {part!r} is neither third_party/<folder>, a text file "
                         f"of tools/package nor one of {sorted(OUTSIDE_SOURCES)}")
    for f in sorted(set(files)):
        if files.count(f) > 1:
            problems.add(f"licence table: the file {f} is named by {files.count(f)} rows")
    if program in files:
        problems.add(f"licence table: the program's own licence {program} is also a row's file")
    tp = os.path.join(source, "third_party")
    sources = {r[4] for r in rows}
    for name in sorted(os.listdir(tp)) if os.path.isdir(tp) else []:
        if os.path.isdir(os.path.join(tp, name)) and f"third_party/{name}" not in sources:
            problems.add(f"licence table: third_party/{name} is the source of no row: the play folder would not "
                         "carry its licence (add a row to src/app/ui/licenses_table.h and its file to "
                         "tools/package/make_play_folder.sh)")
    return rows, program


# ---- Windows programs (PE files) ------------------------------------------------------------------------------------

class PeFile:
    """What the checks need from a PE file: machine, subsystem, sections, imports, delay imports, the COFF symbol
    count and the CodeView build id (the GUID and age that crash reports and make_play_folder.sh name a build by)."""

    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = d = f.read()
        if d[:2] != b"MZ":
            raise ValueError("not a Windows program (no MZ header)")
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        if d[pe:pe + 4] != b"PE\0\0":
            raise ValueError("not a PE file")
        coff = pe + 4
        self.machine, nsec, _, self.symbol_table, self.symbol_count, opt_size, _ = struct.unpack_from(
            "<HHIIIHH", d, coff)
        opt = coff + 20
        magic = struct.unpack_from("<H", d, opt)[0]
        self.subsystem = struct.unpack_from("<H", d, opt + 68)[0]
        dirs_at = opt + (112 if magic == 0x20B else 96)
        ndirs = struct.unpack_from("<I", d, dirs_at - 4)[0]
        self.dirs = [struct.unpack_from("<II", d, dirs_at + 8 * i) for i in range(ndirs)]
        strtab = self.symbol_table + 18 * self.symbol_count if self.symbol_table else 0
        self.sections = []
        at = opt + opt_size
        for i in range(nsec):
            raw_name, vsize, va, raw_size, raw_ptr = struct.unpack_from("<8sIIII", d, at + 40 * i)
            name = raw_name.rstrip(b"\0").decode("latin-1")
            if name.startswith("/") and strtab:  # a long name: its offset in the COFF string table
                off = strtab + int(name[1:])
                name = d[off:d.index(b"\0", off)].decode("latin-1")
            self.sections.append((name, va, max(vsize, raw_size), raw_ptr, raw_size))

    def offset(self, rva):
        for _, va, size, raw_ptr, raw_size in self.sections:
            if va <= rva < va + size and rva - va < raw_size:
                return raw_ptr + rva - va
        raise ValueError(f"address 0x{rva:x} is in no section")

    def cstring(self, rva):
        off = self.offset(rva)
        return self.data[off:self.data.index(b"\0", off)].decode("latin-1")

    def directory(self, i):
        return self.dirs[i] if i < len(self.dirs) else (0, 0)

    def imports(self):
        rva, size = self.directory(1)
        names = []
        if rva and size:
            at = self.offset(rva)
            while True:
                desc = struct.unpack_from("<IIIII", self.data, at)
                if not any(desc):
                    break
                names.append(self.cstring(desc[3]))
                at += 20
        return names

    def delay_imports(self):
        rva, size = self.directory(13)
        names = []
        if rva and size:
            at = self.offset(rva)
            while True:
                desc = struct.unpack_from("<8I", self.data, at)
                if not any(desc):
                    break
                names.append(self.cstring(desc[1]))
                at += 32
        return names

    def build_id(self):
        rva, size = self.directory(6)
        if not rva or not size:
            return None
        at = self.offset(rva)
        for i in range(size // 28):
            _, _, _, _, kind, data_size, _, data_ptr = struct.unpack_from("<IIHHIIII", self.data, at + 28 * i)
            if kind == 2 and self.data[data_ptr:data_ptr + 4] == b"RSDS":
                d1, d2, d3 = struct.unpack_from("<IHH", self.data, data_ptr + 4)
                d4 = self.data[data_ptr + 12:data_ptr + 20]
                age = struct.unpack_from("<I", self.data, data_ptr + 20)[0]
                return f"{d1:08X}{d2:04X}{d3:04X}{d4.hex().upper()}{age:X}"
        return None

    def debug_sections(self):
        return [s[0] for s in self.sections if s[0].startswith(".debug")]

    def manifests(self):
        """The application manifests (resource type 24): a list of (id or name, bytes of its first language)."""
        rva, size = self.directory(2)
        if not rva or not size:
            return []
        base = self.offset(rva)

        def entries(at):  # (id or name offset, high bit set = a subdirectory, offset) of one resource directory
            named, ids = struct.unpack_from("<HH", self.data, base + at + 12)
            return [struct.unpack_from("<II", self.data, base + at + 16 + 8 * i) for i in range(named + ids)]

        found = []
        for type_id, type_at in entries(0):
            if type_id != 24 or not type_at & 0x80000000:
                continue
            for name, name_at in entries(type_at & 0x7FFFFFFF):
                langs = entries(name_at & 0x7FFFFFFF) if name_at & 0x80000000 else []
                if langs and not langs[0][1] & 0x80000000:
                    data_rva, data_size = struct.unpack_from("<II", self.data, base + langs[0][1])
                    at = self.offset(data_rva)
                    found.append((name if not name & 0x80000000 else "named", self.data[at:at + data_size]))
        return found


SUBSYSTEMS = {2: "window (GUI)", 3: "console"}


def open_pe(path, problems):
    try:
        return PeFile(path)
    except (OSError, ValueError, struct.error) as e:
        problems.add(f"{path}: cannot be read as a Windows program ({e})")
        return None


# ---- the build ------------------------------------------------------------------------------------------------------

def cache_value(build, key):
    try:
        with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
            for line in f:
                m = re.match(rf"^{re.escape(key)}:[A-Z]*=(.*)$", line.rstrip("\r\n"))
                if m:
                    return m.group(1)
    except OSError:
        pass
    return ""


def compiler_dir(build):
    cxx = cache_value(build, "CMAKE_CXX_COMPILER")
    if "/" not in cxx and "\\" not in cxx:  # (a preset build keeps the name only: CMake's compiler file has the path)
        files = os.path.join(build, "CMakeFiles")
        for sub in sorted(os.listdir(files)) if os.path.isdir(files) else []:
            p = os.path.join(files, sub, "CMakeCXXCompiler.cmake")
            if os.path.isfile(p):
                with open(p, encoding="utf-8", errors="replace") as f:
                    m = re.search(r'^set\(CMAKE_CXX_COMPILER "(.*)"\)$', f.read(), re.M)
                if m:
                    cxx = m.group(1)
                    break
    return os.path.dirname(cxx) if cxx else ""


# ---- the folder -----------------------------------------------------------------------------------------------------

def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def sha256(path):
    return hashlib.sha256(read_bytes(path)).hexdigest()


def all_files(folder, skip_top=()):
    out = []
    for root, dirs, files in os.walk(folder):
        rel_root = os.path.relpath(root, folder)
        if rel_root == ".":
            dirs[:] = [d for d in dirs if d not in skip_top]
        for f in files:
            out.append(os.path.normpath(os.path.join(rel_root, f)).replace("\\", "/"))
    return sorted(out)


def banned_extensions(source, problems):
    path = os.path.join(source, "scripts", "check-no-game-data.sh")
    try:
        with open(path, encoding="utf-8") as f:
            m = re.search(r"^banned='(.*)'$", f.read(), re.M)
    except OSError:
        m = None
    if not m:
        problems.add(f"{path}: no banned='...' list of game data extensions")
        return None
    return re.compile(m.group(1))


def check_licences(folder, source, build, rows, program, problems):
    lic = os.path.join(folder, "licenses")
    if not os.path.isdir(lic):
        problems.add(f"{folder} has no folder licenses")
        return
    have = set(os.listdir(lic))
    want = {r[3] for r in rows} | ({program} if program else set())
    for name in sorted(want - have):
        problems.add(f"licenses\\{name} is missing (a row of {TABLE} or the program's own licence)")
    for name in sorted(have - want):
        problems.add(f"licenses\\{name} is in the folder but no row of {TABLE} names it")
    for name in sorted(have & want):
        path = os.path.join(lic, name)
        if not os.path.isfile(path):
            problems.add(f"licenses\\{name} is not a file")
            continue
        text = read_bytes(path).decode("utf-8", errors="replace")
        if not text.strip():
            problems.add(f"licenses\\{name} is empty")
        elif name == program:
            if "GNU GENERAL PUBLIC LICENSE" not in text:
                problems.add(f"licenses\\{name} is not the GPL text")
            if read_bytes(path) != read_bytes(os.path.join(source, "LICENSE")):
                problems.add(f"licenses\\{name} is not a byte copy of the repository's LICENSE")
        elif "Copyright" not in text:
            problems.add(f"licenses\\{name} has no copyright notice (no \"Copyright\")")
    for r in rows:
        if r[4].startswith(NOTICE_SOURCE_DIR) and r[3] in have:
            original = os.path.join(source, r[4])
            if os.path.isfile(original) and read_bytes(os.path.join(lic, r[3])) != read_bytes(original):
                problems.add(f"licenses\\{r[3]} is not a byte copy of the repository's {r[4]}")
    gl = os.path.join(lic, "OpenGL-header-glcorearb-Khronos-MIT.txt")
    if os.path.isfile(gl):
        text = read_bytes(gl).decode("utf-8", errors="replace")
        notices = re.findall(r"^Copyright \(c\) [0-9-]+ The Khronos Group Inc\.$", text, re.M)
        if len(notices) < 2 or "khrplatform.h" not in text:
            problems.add("licenses\\OpenGL-header-glcorearb-Khronos-MIT.txt does not hold both notices "
                         "(glcorearb.h's and khrplatform.h's)")
    vk = os.path.join(lic, "Vulkan-Headers-Khronos-MIT.txt")
    if os.path.isfile(vk):
        text = read_bytes(vk).decode("utf-8", errors="replace")
        for needle in ("The Khronos Group Inc.", "SPDX-License-Identifier: Apache-2.0 OR MIT",
                       "Permission is hereby granted"):
            if needle not in text:
                problems.add(f"licenses\\Vulkan-Headers-Khronos-MIT.txt has no \"{needle}\"")
    mingw = os.path.join(lic, "MinGW-w64-runtime.txt")
    if build and os.path.isfile(mingw):
        tools = compiler_dir(build)
        original = os.path.join(tools, "..", "x86_64-w64-mingw32", "share", "mingw32",
                                "COPYING.MinGW-w64-runtime.txt")
        if not os.path.isfile(original):
            problems.add(f"the toolchain's MinGW-w64 runtime licence {original} was not found (the build's compiler)")
        elif read_bytes(mingw) != read_bytes(original):
            problems.add("licenses\\MinGW-w64-runtime.txt is not a byte copy of the toolchain's "
                         "COPYING.MinGW-w64-runtime.txt")


def check_imports(pe, name, allowed, allowed_re, problems):
    for dll in pe.imports():
        low = dll.lower()
        if low not in allowed and not (allowed_re and allowed_re.match(low)):
            problems.add(f"{name} imports {dll}: add it to the allowed list (check_play_folder.py) only if it ships "
                         "with every Windows 10 / 11")
    delayed = pe.delay_imports()
    if delayed:
        problems.add(f"{name} delay-loads {', '.join(delayed)}")


def check_folder(args, rows, program, problems):
    folder = args.folder
    source = args.source
    build = args.build
    if not os.path.isdir(folder):
        problems.add(f"{folder} is not a folder")
        return
    top = set(os.listdir(folder))
    want_files = {EXE, DLL, HOW_TO_PLAY, BAT}
    extras = {"data", "save", "symbols"} if args.player_folder else set()
    for name in sorted(want_files - top):
        problems.add(f"{name} is missing in {folder}")
    if "licenses" not in top:
        problems.add(f"licenses is missing in {folder}")
    for name in sorted(top - want_files - {"licenses"}):
        if name in extras and os.path.isdir(os.path.join(folder, name)):
            continue
        problems.add(f"{folder} has {name}, which a play folder does not have"
                     + ("" if args.player_folder else " (a release folder has no data, save or symbols folder)"))
    for name in sorted(want_files & top):
        if not os.path.isfile(os.path.join(folder, name)):
            problems.add(f"{name} in {folder} is not a file")
    check_licences(folder, source, build, rows, program, problems)

    # the player's text and the batch file (CRLF: Notepad and cmd)
    how = os.path.join(folder, HOW_TO_PLAY)
    if os.path.isfile(how):
        data = read_bytes(how)
        if re.search(rb"(?<!\r)\n", data):
            problems.add(f"{HOW_TO_PLAY} has a line end without CR (the folder's copy has CRLF line ends)")
        original = read_bytes(os.path.join(source, "tools", "package", HOW_TO_PLAY)).replace(b"\r\n", b"\n")
        if data.replace(b"\r\n", b"\n") != original:
            problems.add(f"{HOW_TO_PLAY} is not tools/package/{HOW_TO_PLAY} (apart from the line ends)")
    bat = os.path.join(folder, BAT)
    if os.path.isfile(bat):
        data = read_bytes(bat)
        if re.search(rb"(?<!\r)\n", data):
            problems.add(f"\"{BAT}\" has a line end without CR")
        if BAT_LINE.encode() + b"\r\n" not in data:
            problems.add(f"\"{BAT}\" does not start the program with: {BAT_LINE}")

    # the programs
    exe_path = os.path.join(folder, EXE)
    folder_id = None
    if os.path.isfile(exe_path):
        pe = open_pe(exe_path, problems)
        if pe:
            if pe.machine != 0x8664:
                problems.add(f"{EXE} is not an x86-64 program (machine 0x{pe.machine:04x})")
            check_imports(pe, EXE, EXE_IMPORTS, EXE_IMPORT_RE, problems)
            if pe.debug_sections():
                problems.add(f"{EXE} still has debug information ({', '.join(pe.debug_sections())})")
            if pe.symbol_count <= 1000:
                problems.add(f"{EXE} has {pe.symbol_count} symbols: crash reports need its symbol table (> 1000)")
            size = os.path.getsize(exe_path)
            if size >= MAX_EXE_BYTES:
                problems.add(f"{EXE} has {size} bytes (at most {MAX_EXE_BYTES}: debug information left in it?)")
            # the application manifest (src/app/ProjectZero.manifest): Common Controls 6 for the message boxes
            manifests = pe.manifests()
            if len(manifests) != 1 or manifests[0][0] != 1:
                problems.add(f"{EXE} has {len(manifests)} application manifests (expected one, id 1)")
            elif not all(want in manifests[0][1]
                         for want in (b'name="Microsoft.Windows.Common-Controls"', b'version="6.0.0.0"')):
                problems.add(f"{EXE}: its application manifest does not ask for Common Controls 6")
            folder_id = pe.build_id()
            if not folder_id:
                problems.add(f"{EXE} has no build id (CodeView entry of its debug directory)")
            print(f"check_play_folder: {EXE}: {size} bytes, {pe.symbol_count} symbols, subsystem "
                  f"{SUBSYSTEMS.get(pe.subsystem, pe.subsystem)}, build id {folder_id}")
            if build:
                built = open_pe(os.path.join(build, "src", "app", EXE), problems)
                if built and built.subsystem != pe.subsystem:
                    problems.add(f"{EXE} has the subsystem {pe.subsystem}, the build's program {built.subsystem}")
                if built and built.build_id() != folder_id:
                    problems.add(f"{EXE} has the build id {folder_id}, the build's program {built.build_id()}")
    dll_path = os.path.join(folder, DLL)
    if os.path.isfile(dll_path):
        pe = open_pe(dll_path, problems)
        if pe:
            check_imports(pe, DLL, SDL_IMPORTS, None, problems)
        original = args.sdl3 or (os.path.join(build, "src", "app", DLL) if build else None)
        if original and sha256(dll_path) != sha256(original):
            problems.add(f"{DLL} is not {original} (SHA-256)")

    # the archive of full programs by build id
    if args.symbols and folder_id:
        full = os.path.join(args.symbols, folder_id, EXE)
        if not os.path.isfile(full):
            problems.add(f"the full program {full} of build id {folder_id} is missing")
        else:
            pe = open_pe(full, problems)
            if pe and pe.build_id() != folder_id:
                problems.add(f"{full} has the build id {pe.build_id()}, not {folder_id}")
            if pe and not pe.debug_sections():
                problems.add(f"{full} has no debug information (it should be the full program)")
            if build and read_bytes(full) != read_bytes(os.path.join(build, "src", "app", EXE)):
                problems.add(f"{full} is not the build's program byte for byte")
            info = os.path.join(args.symbols, folder_id, "version.txt")
            text = read_bytes(info).decode("utf-8", errors="replace") if os.path.isfile(info) else ""
            if f"build id {folder_id}" not in text:
                problems.add(f"{info} does not name the build id {folder_id}")
            if not re.search(r"^[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)? \S+ [0-9]{4}-[0-9]{2}-[0-9]{2}$", text, re.M):
                problems.add(f"{info} has no version line (x.y.z[-rcN] <commit> <date>)")

    # no game data, nothing big (data, save and the symbols folders of a player's folder are theirs)
    skip = ("data", "save", "symbols") if args.player_folder else ()
    files = all_files(folder, skip)
    banned = banned_extensions(source, problems)
    for rel in files:
        if banned and banned.search(rel.lower()):
            problems.add(f"{rel} has a game data extension (scripts/check-no-game-data.sh)")
        if rel not in (EXE, DLL) and os.path.getsize(os.path.join(folder, rel)) > MAX_OTHER_BYTES:
            problems.add(f"{rel} is larger than 1 MiB")

    # the release zip: the folder as its top folder ProjectZero\, file for file
    if args.zip:
        try:
            with zipfile.ZipFile(args.zip) as z:
                entries = {n: z for n in z.namelist() if not n.endswith("/")}
                listed = sorted(n for n in entries)
                expected = sorted("ProjectZero/" + rel for rel in files)
                if listed != expected:
                    missing = sorted(set(expected) - set(listed))
                    extra = sorted(set(listed) - set(expected))
                    problems.add(f"{args.zip} does not hold exactly the folder under ProjectZero/ (missing {missing}, "
                                 f"extra {extra})")
                for rel in files:
                    name = "ProjectZero/" + rel
                    if name in entries and z.read(name) != read_bytes(os.path.join(folder, rel)):
                        problems.add(f"{args.zip}: {name} differs from the folder's file")
                print(f"check_play_folder: {args.zip}: {len(listed)} files under ProjectZero/")
        except (OSError, zipfile.BadZipFile) as e:
            problems.add(f"{args.zip} cannot be read as a zip ({e})")

    # this PC's folders named in the files (a failure): absolute source file paths, the repository's and the build's
    # folders, the user's profile folder
    patterns = [SOURCE_PATH_RE]
    for path in (source, build):
        if path:
            parts = [re.escape(p.encode("utf-8")) for p in re.split(r"[\\/]+", os.path.abspath(path)) if p]
            if len(parts) > 1:
                patterns.append(re.compile(rb"[\\/]+".join(parts) + rb"[\x21-\x7e]*", re.IGNORECASE))
    user = os.environ.get("USERNAME") or os.environ.get("USER")
    if user:
        patterns.append(re.compile(rb"[\\/]Users[\\/]" + re.escape(user.encode()) + rb"[\\/][\x21-\x7e]*",
                                   re.IGNORECASE))
    found = {}
    for rel in all_files(folder, ("data", "save", "symbols")):
        data = read_bytes(os.path.join(folder, rel))
        for pattern in patterns:
            for m in pattern.finditer(data):
                found.setdefault(rel, set()).add(m.group(0).decode("latin-1")[:160])
    count = sum(len(v) for v in found.values())
    print(f"check_play_folder: strings naming this PC's folders: {count}")
    for rel in sorted(found):
        for s in sorted(found[rel]):
            problems.add(f"{rel} names a folder of this PC: {s}")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("folder", nargs="?", help="the play folder")
    parser.add_argument("--table-only", action="store_true", help="check only the licence table")
    parser.add_argument("--source", default=os.path.normpath(os.path.join(here, "..", "..")),
                        help="the repository (default: the one of this script)")
    parser.add_argument("--build", help="the build the folder was made from")
    parser.add_argument("--sdl3", help="the SDL3.dll the folder's copy must equal")
    parser.add_argument("--symbols", help="the archive of full programs by build id")
    parser.add_argument("--zip", help="the release zip of the folder")
    parser.add_argument("--player-folder", action="store_true",
                        help="an updated player's folder (may have data, save and symbols)")
    args = parser.parse_args()
    if not args.table_only and not args.folder:
        parser.error("give the play folder, or --table-only")
    problems = Problems()
    rows, program = check_table(args.source, problems)
    print(f"check_play_folder: licence table: {len(rows)} rows + the program's own licence {program}")
    if not args.table_only:
        check_folder(args, rows, program, problems)
    if problems.items:
        print(f"check_play_folder: {len(problems.items)} problems")
        return 1
    print("check_play_folder: ok" + ("" if args.table_only else f": {args.folder}"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
