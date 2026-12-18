"""Compares two Windows builds of the project made the same way (tools/ci/check_windows_unchanged.sh).

    python -I tools/ci/compare_windows_builds.py [--objcopy <llvm-objcopy>] <build A> <build B>
    python -I tools/ci/compare_windows_builds.py --preset-args <source folder>

Every object file, static library, program and DLL (.obj, .o, .a, .lib, .exe, .dll) of the two build folders is
compared byte for byte, except the time stamps the compiler and the linker write into them (they differ between any
two builds): the COFF header's TimeDateStamp of an object file (also in the big-object format), the date, user id and
mode of each member of a library (and the time stamp of each COFF object in it), and in a program or DLL the PE
header's TimeDateStamp and CheckSum, the TimeDateStamp of every debug directory entry and the build id (the GUID of
the CodeView entry, a hash of the whole file that the crash reports name). CMake's own probe programs
(CMakeFiles/<version>/CompilerId*, CMakeScratch) are left out. A file that exists in only one build is a difference.
With --objcopy, a file that differs is compared again without its debug information (llvm-objcopy --strip-debug of
both copies): when only the debug information differs (the line numbers of the code below a line added for another
system, in a file that Windows builds too), the code and data are the same, which is no difference; such files are
listed apart.
Prints every difference, the program's files (everything outside tests/) apart from the tests' own, then one line:
"compare_windows_builds: identical (N files)" or "compare_windows_builds: the same code and data (N files, M of them
with other debug information)" (exit code 0) or "compare_windows_builds: N files differ" (exit code 1); exit code 2
when a folder is missing or llvm-objcopy fails.

--preset-args prints the cache variables of the windows-clang configure preset of <source folder>'s
CMakePresets.json as -D arguments, one per line, without the compilers (the cross build's toolchain file names them),
so that a cross build on Linux configures the tree as the preset of that very tree would.
"""
import json
import os
import re
import struct
import subprocess
import sys
import tempfile

KINDS = (".obj", ".o", ".a", ".lib", ".exe", ".dll")
SKIP = re.compile(r"(^|/)CMakeFiles/(\d[^/]*/CompilerId|CMakeScratch)")


def files_of(root):
    found = set()
    for folder, _, names in os.walk(root):
        for name in names:
            if not name.lower().endswith(KINDS):
                continue
            rel = os.path.relpath(os.path.join(folder, name), root).replace(os.sep, "/")
            if not SKIP.search(rel):
                found.add(rel)
    return found


def zero(data, offset, size):
    if 0 <= offset and offset + size <= len(data):
        data[offset:offset + size] = bytes(size)


def normalize_coff(data):
    """A COFF object: its TimeDateStamp (regular header at 4, big-object header at 8)."""
    if len(data) >= 20 and data[0:2] == b"\x64\x86":  # IMAGE_FILE_MACHINE_AMD64
        zero(data, 4, 4)
    elif len(data) >= 12 and data[0:4] == b"\x00\x00\xff\xff":  # ANON_OBJECT_HEADER_BIGOBJ
        zero(data, 8, 4)


def normalize_pe(data):
    """A program or DLL: the PE header's TimeDateStamp and CheckSum, every debug directory entry's TimeDateStamp."""
    if len(data) < 0x40 or data[0:2] != b"MZ":
        return
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        return
    zero(data, pe + 8, 4)
    opt = pe + 24
    if opt + 2 > len(data):
        return
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic == 0x20B:  # PE32+
        zero(data, opt + 64, 4)
        dirs = opt + 112
        count = struct.unpack_from("<I", data, opt + 108)[0]
    elif magic == 0x10B:  # PE32
        zero(data, opt + 64, 4)
        dirs = opt + 96
        count = struct.unpack_from("<I", data, opt + 92)[0]
    else:
        return
    if count <= 6 or dirs + 8 * 7 > len(data):
        return
    debug_rva, debug_size = struct.unpack_from("<II", data, dirs + 8 * 6)
    sections = opt + struct.unpack_from("<H", data, pe + 20)[0]
    n_sections = struct.unpack_from("<H", data, pe + 6)[0]
    for i in range(n_sections):
        at = sections + 40 * i
        if at + 40 > len(data):
            return
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, at + 8)
        if va <= debug_rva < va + max(vsize, rsize):
            start = raw + debug_rva - va
            for entry in range(debug_size // 28):
                at = start + 28 * entry
                zero(data, at + 4, 4)
                if at + 28 <= len(data) and struct.unpack_from("<I", data, at + 12)[0] == 2:  # CODEVIEW
                    record = struct.unpack_from("<I", data, at + 24)[0]
                    if data[record:record + 4] == b"RSDS":
                        zero(data, record + 4, 16)
            return


def normalize_archive(data):
    """A static library (ar): each member's date, user and group ids and mode, and the time stamp of a COFF member."""
    if data[0:8] != b"!<arch>\n":
        return
    at = 8
    while at + 60 <= len(data):
        header = at
        try:
            size = int(data[header + 48:header + 58].decode("ascii").strip() or "0")
        except ValueError:
            return
        data[header + 16:header + 48] = b"0".ljust(12) + b"0".ljust(6) + b"0".ljust(6) + b"644".ljust(8)
        name = data[header:header + 16].decode("ascii", "replace")
        body = header + 60
        extra = 0
        if name.startswith("#1/"):  # BSD long name: the name's bytes come first in the body
            try:
                extra = int(name[3:].strip())
            except ValueError:
                extra = 0
        member = bytearray(data[body + extra:body + size])
        normalize_coff(member)
        data[body + extra:body + size] = member
        at = body + size + (size & 1)


def normalized(path):
    with open(path, "rb") as f:
        data = bytearray(f.read())
    lower = path.lower()
    if lower.endswith((".obj", ".o")):
        normalize_coff(data)
    elif lower.endswith((".a", ".lib")):
        normalize_archive(data)
    elif lower.endswith((".exe", ".dll")):
        normalize_pe(data)
    return bytes(data)


def without_debug(objcopy, path, scratch):
    """The normalized bytes of a copy of the file without its debug information."""
    out = os.path.join(scratch, "copy" + os.path.splitext(path)[1].lower())
    subprocess.run([objcopy, "--strip-debug", path, out], check=True, capture_output=True)
    return normalized(out)


def compare(a, b, objcopy=None):
    for folder in (a, b):
        if not os.path.isdir(folder):
            print(f"compare_windows_builds: {folder} is not a folder")
            return 2
    files_a, files_b = files_of(a), files_of(b)
    program, tests, debug_only = [], [], []
    with tempfile.TemporaryDirectory() as scratch:
        for rel in sorted(files_a | files_b):
            if rel not in files_a:
                why = "only in the second build"
            elif rel not in files_b:
                why = "only in the first build"
            elif normalized(os.path.join(a, rel)) != normalized(os.path.join(b, rel)):
                why = "differs"
                if objcopy:
                    try:
                        same = (without_debug(objcopy, os.path.join(a, rel), scratch) ==
                                without_debug(objcopy, os.path.join(b, rel), scratch))
                    except (OSError, subprocess.CalledProcessError) as e:
                        print(f"compare_windows_builds: {objcopy} --strip-debug {rel}: {e}")
                        return 2
                    if same:
                        debug_only.append(rel)
                        continue
            else:
                continue
            (tests if rel.startswith("tests/") else program).append(f"{rel}: {why}")
    if debug_only:
        print("compare_windows_builds: other debug information only (the same code and data):")
        for rel in debug_only:
            print(f"  {rel}")
    for title, lines in (("the program's files", program), ("the tests' files", tests)):
        if lines:
            print(f"compare_windows_builds: {title}:")
            for line in lines:
                print(f"  {line}")
    n = len(program) + len(tests)
    if n:
        print(f"compare_windows_builds: {n} files differ ({len(program)} of the program, {len(tests)} of the tests)")
        return 1
    if debug_only:
        print(f"compare_windows_builds: the same code and data ({len(files_a)} files, {len(debug_only)} of them with "
              "other debug information)")
    else:
        print(f"compare_windows_builds: identical ({len(files_a)} files)")
    return 0


def preset_args(source):
    with open(os.path.join(source, "CMakePresets.json"), encoding="utf-8") as f:
        presets = json.load(f)
    for preset in presets.get("configurePresets", []):
        if preset.get("name") == "windows-clang":
            for key, value in sorted(preset.get("cacheVariables", {}).items()):
                if key in ("CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER"):
                    continue
                if isinstance(value, dict):
                    value = value.get("value", "")
                print(f"-D{key}={value}")
            return 0
    print("compare_windows_builds: no configure preset windows-clang", file=sys.stderr)
    return 2


def main(argv):
    if len(argv) == 3 and argv[1] == "--preset-args":
        return preset_args(argv[2])
    if len(argv) == 3:
        return compare(argv[1], argv[2])
    if len(argv) == 5 and argv[1] == "--objcopy":
        return compare(argv[3], argv[4], argv[2])
    print(__doc__.strip())
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
