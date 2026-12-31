#!/usr/bin/env python3
"""Verify a cross-built Windows KinoLens.aex using only the Python standard library.

Checks:
  1. PE32+ x86-64 (Machine == 0x8664) and IMAGE_FILE_DLL (0x2000) characteristic
  2. Export table contains undecorated `EffectMain`
  3. Resource directory PiPL (type `PIPL` or numeric 16000, resource ID 16000)
     matches make_pipl.py output byte-for-byte (or contains the expected UTF-8
     identity strings and 304-byte length when SDK headers are unavailable)
  4. VERSIONINFO resource string table contains `2.0.1` and `KinoLens`
  5. Import table contains NO MinGW runtime DLLs (libstdc++ / libgcc /
     libwinpthread / libpthread) and ONLY Windows system DLLs
     (kernel32.dll, msvcrt.dll, api-ms-win-*.dll)
  6. Optional cross-check with x86_64-w64-mingw32-objdump -p when available

Usage:
  python3 scripts/verify_windows_aex.py [build-win/module/KinoLens.aex]
Exit code: 0 on success, 1 on any failed check.
"""

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

try:
    import make_pipl
except ImportError:  # Standalone fallback; direct byte/string checks still run.
    make_pipl = None

IMAGE_FILE_DLL = 0x2000
RT_VERSION = 16
PIPL_RESOURCE_ID = 16000
ALLOWED_SYSTEM_DLLS = {"kernel32.dll", "msvcrt.dll"}
FORBIDDEN_IMPORT_SUBSTRINGS = ("libstdc++", "libgcc", "libwinpthread", "libpthread")


class VerificationError(RuntimeError):
    pass


class PeImage:
    """Minimal PE32+ reader (headers, sections, RVA mapping, directories)."""

    def __init__(self, raw: bytes):
        self.raw = raw
        if len(raw) < 64 or raw[:2] != b"MZ":
            raise VerificationError("Not a PE file (missing MZ DOS signature)")
        pe_offset = struct.unpack_from("<I", raw, 0x3C)[0]
        if pe_offset + 24 > len(raw) or raw[pe_offset:pe_offset + 4] != b"PE\0\0":
            raise VerificationError("Invalid PE signature or truncated PE header")
        coff = pe_offset + 4
        (self.machine, self.num_sections, _timestamp, _sym_ptr, _num_syms,
         self.opt_hdr_size, self.characteristics) = struct.unpack_from("<HHIIIHH", raw, coff)
        self.opt_hdr = coff + 20
        if self.opt_hdr + self.opt_hdr_size > len(raw):
            raise VerificationError("Truncated PE optional header")
        (self.opt_magic,) = struct.unpack_from("<H", raw, self.opt_hdr)
        self.num_rva_and_sizes = 0
        self.data_directories = []
        if self.opt_magic == 0x20B:
            dd_base = self.opt_hdr + 112
            self.num_rva_and_sizes = struct.unpack_from("<I", raw, self.opt_hdr + 108)[0]
        elif self.opt_magic == 0x10B:
            dd_base = self.opt_hdr + 96
            self.num_rva_and_sizes = struct.unpack_from("<I", raw, self.opt_hdr + 92)[0]
        else:
            raise VerificationError(f"Unsupported optional header magic 0x{self.opt_magic:04X}")
        for i in range(min(self.num_rva_and_sizes, 16)):
            rva, size = struct.unpack_from("<II", raw, dd_base + i * 8)
            self.data_directories.append((rva, size))

        sec_base = self.opt_hdr + self.opt_hdr_size
        self.sections = []
        for i in range(self.num_sections):
            pos = sec_base + i * 40
            if pos + 40 > len(raw):
                raise VerificationError("Truncated PE section table")
            name_raw, vsize, va, raw_size, raw_ptr = struct.unpack_from("<8sIIII", raw, pos)[:5]
            name = name_raw.rstrip(b"\0").decode("ascii", errors="replace")
            self.sections.append((name, va, max(vsize, raw_size), raw_ptr, raw_size))

    def rva_to_offset(self, rva: int, size: int = 1) -> int:
        if size < 0:
            raise VerificationError(f"Negative read size for RVA 0x{rva:X}")
        for _name, va, span, raw_ptr, raw_size in self.sections:
            if va <= rva and rva + size <= va + span:
                offset = raw_ptr + (rva - va)
                if offset + size > len(self.raw):
                    raise VerificationError(f"RVA 0x{rva:X} maps outside file ({offset + size} > {len(self.raw)})")
                return offset
        # Header RVAs map 1:1 to file offsets (before the first section's raw data).
        header_limit = self.sections[0][3] if self.sections else len(self.raw)
        if 0 <= rva and rva + size <= min(header_limit, len(self.raw)):
            return rva
        raise VerificationError(f"RVA 0x{rva:X} (size {size}) not covered by any PE section")

    def read_c_string(self, rva: int, max_len: int = 512) -> str:
        offset = self.rva_to_offset(rva, 1)
        end = self.raw.find(b"\0", offset, min(len(self.raw), offset + max_len))
        if end < 0:
            raise VerificationError(f"Unterminated string at RVA 0x{rva:X}")
        return self.raw[offset:end].decode("ascii", errors="replace")

    def directory(self, index: int):
        if index >= len(self.data_directories):
            return (0, 0)
        return self.data_directories[index]


def parse_exports(pe: PeImage) -> list:
    rva, size = pe.directory(0)
    if not rva or not size:
        raise VerificationError("PE has no export directory")
    off = pe.rva_to_offset(rva, 40)
    (_chars, _ts, _maj, _min, _name, _base, num_funcs, num_names,
     addr_funcs, addr_names, addr_ords) = struct.unpack_from("<IIHHIIIIIII", pe.raw, off)
    if num_names == 0 or num_names > 100000:
        raise VerificationError(f"Unexpected export name count: {num_names}")
    names = []
    names_off = pe.rva_to_offset(addr_names, num_names * 4)
    for i in range(num_names):
        name_rva = struct.unpack_from("<I", pe.raw, names_off + i * 4)[0]
        names.append(pe.read_c_string(name_rva))
    return names


def parse_imports(pe: PeImage) -> list:
    rva, size = pe.directory(1)
    if not rva or not size:
        return []
    offset = pe.rva_to_offset(rva, 20)
    dlls = []
    for i in range(1024):
        pos = offset + i * 20
        if pos + 20 > len(pe.raw):
            raise VerificationError("Import directory table exceeds file bounds")
        oft, ts, fwd, name_rva, ft = struct.unpack_from("<IIIII", pe.raw, pos)
        if oft == 0 and ts == 0 and fwd == 0 and name_rva == 0 and ft == 0:
            break
        dlls.append(pe.read_c_string(name_rva))
    else:
        raise VerificationError("Import directory table did not terminate within 1024 entries")
    return dlls


def _resource_string(raw: bytes, pos: int) -> str:
    if pos + 2 > len(raw):
        raise VerificationError("Truncated resource name string")
    (length,) = struct.unpack_from("<H", raw, pos)
    start = pos + 2
    end = start + length * 2
    if end > len(raw):
        raise VerificationError("Truncated UTF-16 resource name string")
    return raw[start:end].decode("utf-16-le")


def parse_resources(pe: PeImage) -> list:
    """Return list of (path_tuple, payload_bytes) leaf resources.

    path_tuple entries are strings for named entries (e.g. 'PIPL') and integers
    for numeric IDs (e.g. 16000, 16, 1033).
    """
    rva, size = pe.directory(2)
    if not rva or not size:
        raise VerificationError("PE has no .rsrc resource directory")
    base = pe.rva_to_offset(rva, 1)
    leaves = []

    def walk(rel_offset: int, path: tuple, depth: int, visited: set):
        if depth > 8 or rel_offset in visited:
            raise VerificationError(f"Malformed/cyclic resource directory at offset 0x{rel_offset:X}")
        visited.add(rel_offset)
        pos = base + rel_offset
        if pos + 16 > len(pe.raw):
            raise VerificationError("Resource directory header out of bounds")
        _chars, _ts, _maj, _min, num_named, num_ids = struct.unpack_from("<IIHHHH", pe.raw, pos)
        total = num_named + num_ids
        if total > 4096:
            raise VerificationError(f"Unreasonable resource entry count: {total}")
        for i in range(total):
            epos = pos + 16 + i * 8
            if epos + 8 > len(pe.raw):
                raise VerificationError("Resource directory entry out of bounds")
            name_raw, target_raw = struct.unpack_from("<II", pe.raw, epos)
            if name_raw & 0x80000000:
                key = _resource_string(pe.raw, base + (name_raw & 0x7FFFFFFF))
            else:
                key = name_raw & 0x7FFFFFFF
            if target_raw & 0x80000000:
                walk(target_raw & 0x7FFFFFFF, path + (key,), depth + 1, visited)
            else:
                dpos = base + target_raw
                if dpos + 16 > len(pe.raw):
                    raise VerificationError("Resource data entry out of bounds")
                data_rva, data_size, _cp, _res = struct.unpack_from("<IIII", pe.raw, dpos)
                payload_off = pe.rva_to_offset(data_rva, data_size)
                leaves.append((path + (key,), pe.raw[payload_off:payload_off + data_size]))
        visited.remove(rel_offset)

    walk(0, (), 0, set())
    return leaves


def _parse_version_block(buf: bytes, pos: int, limit: int, out_pairs: list) -> int:
    if pos + 6 > limit or pos + 6 > len(buf):
        return limit
    (w_length, w_value_length, w_type) = struct.unpack_from("<HHH", buf, pos)
    if w_length < 6 or pos + w_length > len(buf):
        return limit
    end = min(limit, pos + w_length)
    cur = pos + 6
    key_chars = []
    while cur + 2 <= end:
        (ch,) = struct.unpack_from("<H", buf, cur)
        cur += 2
        if ch == 0:
            break
        key_chars.append(chr(ch))
    key = "".join(key_chars)
    value_start = pos + (((cur - pos) + 3) & ~3)
    value_byte_len = w_value_length * 2 if w_type == 1 else w_value_length
    # Root VS_VERSION_INFO wType==0 with binary value; VarFileInfo translation value is binary.
    value_bytes = buf[value_start:min(end, value_start + value_byte_len)] if value_byte_len else b""
    if w_type == 1 and value_byte_len and len(value_bytes) >= 2:
        val_str = value_bytes.decode("utf-16-le", errors="replace").rstrip("\0")
        if val_str:
            out_pairs.append((key, val_str))

    child_pos = pos + (((value_start - pos) + value_byte_len + 3) & ~3)
    while child_pos + 6 <= end:
        (child_len,) = struct.unpack_from("<H", buf, child_pos)
        if child_len == 0 or child_pos + child_len > end:
            break
        _parse_version_block(buf, child_pos, end, out_pairs)
        child_pos += (child_len + 3) & ~3
    return pos + w_length


def extract_version_strings(payload: bytes) -> dict:
    pairs = []
    try:
        _parse_version_block(payload, 0, len(payload), pairs)
    except (struct.error, IndexError):
        pairs = []
    strings = {}
    all_values = []
    for key, val in pairs:
        strings.setdefault(key, []).append(val)
        all_values.append(val)
    # Fallback: also harvest any printable UTF-16LE runs in case block alignment differs.
    for m in re.finditer(rb"(?:[\x20-\x7e]\x00){4,}", payload):
        txt = m.group(0).decode("utf-16-le")
        all_values.append(txt)
    strings["_all"] = all_values
    return strings


def _probe_sdk_headers(root: Path):
    if not root:
        return None
    for sub in ("Headers", "Examples/Headers", "."):
        cand = Path(root) / sub
        if (cand / "AE_Effect.h").is_file() and (cand / "AE_EffectVers.h").is_file():
            return cand.resolve()
    return None


def resolve_sdk_headers(aex_path: Path, sdk_root=None, sdk_headers=None):
    if sdk_headers:
        found = _probe_sdk_headers(sdk_headers) or (Path(sdk_headers) if (Path(sdk_headers) / "AE_EffectVers.h").is_file() else None)
        if found:
            return Path(found)
    for candidate in (sdk_root, os.environ.get("AE_SDK_ROOT")):
        found = _probe_sdk_headers(Path(candidate)) if candidate else None
        if found:
            return found
    build_dir = aex_path.parent.parent
    cache = build_dir / "CMakeCache.txt"
    if cache.is_file():
        text = cache.read_text(encoding="utf-8", errors="replace")
        for var in ("AE_SDK_HEADERS", "AE_SDK_ROOT"):
            m = re.search(rf"^{var}:[A-Z]+=(.+)$", text, re.M)
            if m:
                found = _probe_sdk_headers(Path(m.group(1).strip()))
                if found:
                    return found
    return None


def _matches_pipl_type(type_key) -> bool:
    if isinstance(type_key, str):
        return type_key.upper() == "PIPL"
    return type_key == PIPL_RESOURCE_ID


def verify_aex(aex_path: Path, pipl_file=None, sdk_root=None, sdk_headers=None,
               objdump=None, expect_version: str = "2.0.1") -> None:
    if not aex_path.is_file():
        raise VerificationError(f"KinoLens.aex not found: {aex_path}")
    raw = aex_path.read_bytes()
    pe = PeImage(raw)

    # 1. Machine + DLL characteristics + PE32+
    if pe.machine != 0x8664:
        raise VerificationError(f"Machine is 0x{pe.machine:04X}, expected 0x8664 (x86-64)")
    if pe.opt_magic != 0x20B:
        raise VerificationError(f"Not PE32+ (optional magic 0x{pe.opt_magic:X})")
    if not (pe.characteristics & IMAGE_FILE_DLL):
        raise VerificationError(f"IMAGE_FILE_DLL flag not set (Characteristics=0x{pe.characteristics:X})")
    print(f"[PASS] PE32+ x86-64 DLL header (Machine=0x{pe.machine:04X}, Characteristics=0x{pe.characteristics:04X})")

    # 2. Exports
    exports = parse_exports(pe)
    if "EffectMain" not in exports:
        raise VerificationError(f"Undecorated 'EffectMain' missing from exports: {exports[:40]}")
    print(f"[PASS] Export table contains undecorated EffectMain ({len(exports)} named exports)")

    # 3. Resources: PiPL + VERSIONINFO
    resources = parse_resources(pe)
    pipl_candidates = [
        (path, data) for path, data in resources
        if len(path) >= 2 and path[1] == PIPL_RESOURCE_ID and _matches_pipl_type(path[0])
    ]
    if not pipl_candidates:
        raise VerificationError(
            "PiPL resource (ID 16000 under type 'PIPL' or numeric 16000) not found; "
            f"found resource paths: {[p for p, _ in resources]}"
        )
    _path, pipl_payload = pipl_candidates[0]

    expected_pipl = None
    expected_source = None
    hdr_strings = None
    hdr_numbers = None
    identity_header = REPO_ROOT / "src" / "ae" / "ali_iris_identity.h"
    if make_pipl is not None and identity_header.is_file():
        hdr_strings, hdr_numbers = make_pipl.identity(identity_header)

    found_sdk_headers = resolve_sdk_headers(aex_path, sdk_root=sdk_root, sdk_headers=sdk_headers)
    if make_pipl is not None and hdr_strings is not None and found_sdk_headers is not None:
        expected_pipl = make_pipl.build(hdr_strings, hdr_numbers, found_sdk_headers)
        expected_source = f"make_pipl.py (SDK headers {found_sdk_headers})"

    local_pipl_path = Path(pipl_file) if pipl_file else aex_path.parent.parent / "kinolens.pipl"
    if expected_pipl is None and local_pipl_path.is_file():
        expected_pipl = local_pipl_path.read_bytes()
        expected_source = str(local_pipl_path)
    elif expected_pipl is not None and local_pipl_path.is_file():
        if local_pipl_path.read_bytes() != expected_pipl:
            raise VerificationError(f"{local_pipl_path} differs from freshly generated make_pipl.py PiPL bytes")

    name_utf8 = "KinoLens 电影光学镜头".encode("utf-8")
    match_ascii = b"KinoLens_CinemaLens"
    if expected_pipl is not None:
        if pipl_payload != expected_pipl:
            diff_at = next((i for i, (a, b) in enumerate(zip(pipl_payload, expected_pipl)) if a != b),
                           min(len(pipl_payload), len(expected_pipl)))
            raise VerificationError(
                f"PiPL byte mismatch at offset {diff_at} against {expected_source}: "
                f"PE resource has {len(pipl_payload)} bytes, expected {len(expected_pipl)} bytes"
            )
        print(f"[PASS] PiPL resource (ID 16000, path {_path!r}) byte-exact against {expected_source} ({len(pipl_payload)} bytes)")
    else:
        if len(pipl_payload) != 304 or name_utf8 not in pipl_payload or match_ascii not in pipl_payload:
            raise VerificationError("PiPL resource failed fallback 304-byte / UTF-8 identity check (and no reference PiPL found)")
        print(f"[PASS] PiPL resource fallback check (304 bytes, name & matchName present; {_path!r})")

    if make_pipl is not None:
        info = make_pipl.parse_pipl(pipl_payload)
        pipl_errors = []
        if info.get("name") != "KinoLens 电影光学镜头":
            pipl_errors.append(f"name={info.get('name')!r}")
        if info.get("match_name") != "KinoLens_CinemaLens":
            pipl_errors.append(f"match_name={info.get('match_name')!r}")
        if info.get("entry64") != "EffectMain":
            pipl_errors.append(f"entry64={info.get('entry64')!r}")
        if hdr_numbers is not None and info.get("version") != hdr_numbers["VERSION"]:
            pipl_errors.append(f"version=0x{info.get('version', 0):08X} != 0x{hdr_numbers['VERSION']:08X}")
        if pipl_errors:
            raise VerificationError("PiPL field check failed: " + ", ".join(pipl_errors))
        print(f"[PASS] PiPL fields: name={info['name']!r} matchName={info['match_name']!r} eVER=0x{info.get('version', 0):08X}")

    ver_candidates = [
        (path, data) for path, data in resources
        if len(path) >= 2 and (path[0] == RT_VERSION or (isinstance(path[0], str) and path[0].upper() == "VERSION"))
    ]
    if not ver_candidates:
        raise VerificationError("No VERSIONINFO (RT_VERSION / 16) resource found in .rsrc")
    ver_payload = sorted(ver_candidates, key=lambda item: item[0][1] != 1)[0][1]
    ver_strings = extract_version_strings(ver_payload)
    all_text = " | ".join(ver_strings["_all"])
    if expect_version not in all_text or "KinoLens" not in all_text:
        raise VerificationError(
            f"VERSIONINFO strings missing {expect_version!r} or 'KinoLens'; extracted strings: {sorted(set(ver_strings['_all']))}"
        )
    print(f"[PASS] VERSIONINFO strings contain {expect_version} and KinoLens ({len(ver_payload)} bytes)")

    # 5. Imports
    imports = parse_imports(pe)
    bad_forbidden = [d for d in imports if any(sub in d.lower() for sub in FORBIDDEN_IMPORT_SUBSTRINGS)]
    if bad_forbidden:
        raise VerificationError(f"Forbidden non-system MinGW runtime DLL imports found: {bad_forbidden}")
    bad_non_system = [
        d for d in imports
        if not (d.lower() in ALLOWED_SYSTEM_DLLS or (d.lower().startswith("api-ms-win-") and d.lower().endswith(".dll")))
    ]
    if bad_non_system:
        raise VerificationError(f"Non-allowlisted DLL imports found (expected only Windows system DLLs): {bad_non_system}")
    print(f"[PASS] Import DLLs are Windows system-only ({len(imports)}): {', '.join(imports)}")

    # 6. Optional objdump cross-check
    objdump_bin = objdump or shutil.which("x86_64-w64-mingw32-objdump")
    resolved_objdump = (shutil.which(objdump_bin) or (objdump_bin if Path(objdump_bin).is_file() else None)) if objdump_bin else None
    if resolved_objdump:
        try:
            proc = subprocess.run([resolved_objdump, "-p", str(aex_path)], capture_output=True, text=True, timeout=30)
        except OSError as exc:
            print(f"[WARN] objdump cross-check skipped ({exc})")
        else:
            if proc.returncode != 0:
                raise VerificationError(f"objdump -p failed ({proc.returncode}): {proc.stderr.strip()}")
            od_dlls = re.findall(r"DLL Name:\s*(\S+)", proc.stdout)
            if {d.lower() for d in od_dlls} != {d.lower() for d in imports}:
                raise VerificationError(f"objdump DLL list {od_dlls} disagrees with parsed PE imports {imports}")
            print(f"[PASS] objdump -p cross-check agrees on DLL imports ({resolved_objdump})")


def main() -> int:
    ap = argparse.ArgumentParser(description="Verify Windows KinoLens.aex PE header, exports, PiPL, VERSIONINFO, and DLL imports")
    ap.add_argument("aex_pos", nargs="?", default=None, help="Path to KinoLens.aex (default: build-win/module/KinoLens.aex)")
    ap.add_argument("--aex", dest="aex_opt", default=None, help="Path to KinoLens.aex (flag form)")
    ap.add_argument("--pipl", type=Path, default=None, help="Optional reference kinolens.pipl for byte-exact comparison")
    ap.add_argument("--sdk-root", type=Path, default=None, help="AE SDK root directory (for regenerating expected PiPL)")
    ap.add_argument("--sdk-headers", type=Path, default=None, help="AE SDK Headers directory (for regenerating expected PiPL)")
    ap.add_argument("--objdump", default=None, help="Path to x86_64-w64-mingw32-objdump (optional cross-check)")
    ap.add_argument("--expect-version", default="2.0.1", help="Expected VERSIONINFO version string (default: 2.0.1)")
    args = ap.parse_args()

    if args.aex_pos and args.aex_opt and Path(args.aex_pos) != Path(args.aex_opt):
        ap.error("pass the .aex path either positionally or via --aex, not both")
    aex_path = Path(args.aex_opt or args.aex_pos or (REPO_ROOT / "build-win" / "module" / "KinoLens.aex")).resolve()

    print(f"=== Verifying Windows AE plug-in: {aex_path} ===")
    try:
        verify_aex(aex_path, pipl_file=args.pipl, sdk_root=args.sdk_root,
                   sdk_headers=args.sdk_headers, objdump=args.objdump,
                   expect_version=args.expect_version)
    except (VerificationError, OSError, struct.error, ValueError) as exc:
        print(f"[FAIL] {exc}", file=sys.stderr)
        return 1
    print("=== ALL WINDOWS AEX CHECKS PASSED ===")
    return 0


if __name__ == "__main__":
    sys.exit(main())
