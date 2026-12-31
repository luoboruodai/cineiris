#!/usr/bin/env python3
"""Inspect and verify a built KinoLens universal macOS .plugin bundle.

Default target: build/KinoLens.plugin (override with --bundle <path>, a
positional path, or $BUNDLE_NAME / $PLUGIN_NAME). Expected PiPL identity comes
from src/ae/ali_iris_identity.h (override with --identity / $KINOLENS_IDENTITY_HEADER
or individual --expect-* flags).

Checks:
  1. Bundle layout (Contents/MacOS/<CFBundleExecutable>, Resources/<exe>.rsrc,
     Info.plist, PkgInfo == 'eFKTFXTC')
  2. Info.plist lint via plutil + CFBundleIdentifier / CFBundleShortVersionString /
     CFBundleVersion / CFBundleExecutable / CFBundleName / package type / signature
  3. Universal Mach-O slices (arm64 + x86_64) via `lipo -archs`
  4. Exported AE entry point (_EffectMain, from ALI_ENTRY) via `nm -gU`
  5. PiPL payload (via direct .rsrc parse, `DeRez -useDF`, and make_pipl.py
     regeneration when the AE SDK headers are available):
       name / category / matchName / version (eVER) / flags / flags2 / kind / ma64
  6. Strict code signature verification via `codesign --verify --strict`
  7. SHA-256 digest and byte size of the Mach-O executable

Exit codes: 0 = all checks passed, 1 = verification failed, 2 = usage error.
"""

import argparse
import hashlib
import os
import plistlib
import re
import subprocess
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import make_pipl  # noqa: E402

# KinoLens v2.0.1 expected identity (fallbacks when the identity header is unreadable).
DEFAULT_BUNDLE_STEM = "KinoLens"
DEFAULT_BUNDLE_ID = "com.luoboruodai.kinolens"
DEFAULT_BUNDLE_VERSION = "2.0.1"
DEFAULT_DISPLAY_NAME = "KinoLens 电影光学镜头"
DEFAULT_MATCH_NAME = "KinoLens_CinemaLens"
DEFAULT_CATEGORY = "KinoLens"
DEFAULT_ENTRY = "EffectMain"
DEFAULT_PIPL_VERSION = 0x00100601
DEFAULT_FLAGS = 0x06000000
DEFAULT_FLAGS2 = 0x00001410

# Common local After Effects SDK locations probed for the optional make_pipl.py
# byte-parity check (after --sdk-root, $AE_SDK_ROOT, and CMakeCache.txt).
COMMON_SDK_ROOTS = (
    REPO_ROOT / "work" / "ae_sdk_local",
    Path.home() / "Documents" / "Adobe" / "After Effects SDK",
    Path.home() / "Documents" / "Adobe" / "AfterEffectsSDK",
    Path.home() / "Documents" / "Adobe" / "AE_SDK",
    Path.home() / "Developer" / "AfterEffectsSDK",
    Path.home() / "SDKs" / "AfterEffectsSDK",
    Path("/Applications/Adobe After Effects SDK"),
    Path("/Applications/Adobe/After Effects SDK"),
    Path("/Library/Application Support/Adobe/After Effects SDK"),
    REPO_ROOT / "SDK",
    REPO_ROOT / "ae_sdk",
    REPO_ROOT / "third_party" / "AE_SDK",
)


class VerificationError(RuntimeError):
    pass


def run_cmd(cmd, check=True):
    proc = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    if check and proc.returncode != 0:
        detail = (proc.stderr or proc.stdout or "").strip()
        raise VerificationError(f"Command failed ({proc.returncode}): {' '.join(str(c) for c in cmd)}\n{detail}")
    return proc


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_derez_pipl_bytes(derez_text: str) -> bytes:
    """Reconstruct raw PiPL bytes from DeRez `data 'PiPL' (16000) { $"..." ... }` output."""
    m = re.search(r"data\s+'PiPL'\s*\(\s*16000\s*\)\s*\{(.*?)\};", derez_text, re.S)
    if not m:
        raise VerificationError("DeRez output did not contain data 'PiPL' (16000) resource")
    body = m.group(1)
    hex_chunks = re.findall(r'\$"([0-9A-Fa-f\s]+)"', body)
    if not hex_chunks:
        raise VerificationError("DeRez PiPL resource contained no hex byte strings")
    return bytes.fromhex("".join(hex_chunks))


def resolve_exe_name(bundle: Path, plist: Path, override: str = None) -> str:
    """Resolve the Mach-O executable name.

    Precedence: explicit --exe-name / $KINOLENS_EXE_NAME > Info.plist CFBundleExecutable
    > sole file in Contents/MacOS > bundle stem.
    """
    if override:
        return override
    if plist.is_file():
        try:
            with plist.open("rb") as fh:
                data = plistlib.load(fh)
            exe = data.get("CFBundleExecutable")
            if isinstance(exe, str) and exe.strip():
                return exe.strip()
        except Exception:
            pass
    macos_dir = bundle / "Contents" / "MacOS"
    if macos_dir.is_dir():
        candidates = sorted(p.name for p in macos_dir.iterdir() if p.is_file())
        if len(candidates) == 1:
            return candidates[0]
    return bundle.stem


def resolve_rsrc_path(contents: Path, exe_name: str, override: str = None) -> Path:
    """Resolve the Rez .rsrc file (default: Resources/<exe>.rsrc or sole *.rsrc)."""
    res_dir = contents / "Resources"
    if override:
        return res_dir / override
    preferred = res_dir / f"{exe_name}.rsrc"
    if preferred.is_file():
        return preferred
    if res_dir.is_dir():
        found = sorted(res_dir.glob("*.rsrc"))
        if len(found) == 1:
            return found[0]
    return preferred


def check_bundle_layout(bundle: Path, exe_name: str = None, rsrc_name: str = None):
    contents = bundle / "Contents"
    plist = contents / "Info.plist"
    pkginfo = contents / "PkgInfo"

    resolved_exe = resolve_exe_name(bundle, plist, exe_name)
    binary = contents / "MacOS" / resolved_exe
    rsrc = resolve_rsrc_path(contents, resolved_exe, rsrc_name)

    for path in (binary, rsrc, plist, pkginfo):
        if not path.is_file():
            raise VerificationError(f"Missing required bundle file: {path}")

    pkg_bytes = pkginfo.read_bytes()
    if pkg_bytes != b"eFKTFXTC":
        raise VerificationError(f"Unexpected PkgInfo bytes: {pkg_bytes!r} (expected b'eFKTFXTC')")

    proc = run_cmd(["plutil", "-lint", str(plist)])
    print(f"[PASS] Bundle layout, PkgInfo (eFKTFXTC) & Info.plist lint: {proc.stdout.strip()} "
          f"(exe={resolved_exe}, rsrc={rsrc.name})")
    return binary, rsrc, plist


def check_info_plist(plist: Path, expect_bundle_id: str, expect_version: str,
                     expect_exe: str, expect_display_name: str = None):
    """Validate CFBundleIdentifier, versions, executable, package type and signature."""
    try:
        with plist.open("rb") as fh:
            info = plistlib.load(fh)
    except Exception as exc:
        raise VerificationError(f"Could not parse Info.plist {plist}: {exc}") from exc

    expected = {
        "CFBundleIdentifier": expect_bundle_id,
        "CFBundleShortVersionString": expect_version,
        "CFBundleVersion": expect_version,
        "CFBundleExecutable": expect_exe,
        "CFBundleName": expect_exe,
        "CFBundlePackageType": "eFKT",
        "CFBundleSignature": "FXTC",
    }
    if expect_display_name:
        expected["CFBundleDisplayName"] = expect_display_name

    errors = []
    for key, want in expected.items():
        got = info.get(key)
        if got != want:
            errors.append(f"{key}={got!r} != {want!r}")
    if errors:
        raise VerificationError("Info.plist validation failed:\n  - " + "\n  - ".join(errors))

    print(f"[PASS] Info.plist identity: id={info['CFBundleIdentifier']} "
          f"version={info['CFBundleShortVersionString']} ({info['CFBundleVersion']}) "
          f"exe={info['CFBundleExecutable']} name={info.get('CFBundleDisplayName')!r}")


def check_architectures(binary: Path):
    proc = run_cmd(["lipo", "-archs", str(binary)])
    archs = set(proc.stdout.split())
    missing = {"arm64", "x86_64"} - archs
    if missing:
        raise VerificationError(
            f"Binary is not universal (missing {sorted(missing)}); lipo -archs reported {sorted(archs)}"
        )
    print(f"[PASS] Universal Mach-O architectures (lipo -archs): {' '.join(sorted(archs))}")


def check_exports(binary: Path, entry_symbol: str = DEFAULT_ENTRY):
    proc = run_cmd(["nm", "-gU", str(binary)], check=False)
    if proc.returncode != 0:
        proc = run_cmd(["nm", "-g", str(binary)])
    want = f"_{entry_symbol.lstrip('_')}"
    lines = [line.strip() for line in proc.stdout.splitlines() if line.strip()]
    exported = []
    entry_ok = False
    for line in lines:
        parts = line.split()
        if len(parts) >= 2 and parts[-2] == "T":
            exported.append(parts[-1])
            if parts[-1] == want:
                entry_ok = True
    if not entry_ok:
        raise VerificationError(
            f"Exported symbol '{want}' not found in nm output (found T symbols: {exported[:20]})"
        )
    print(f"[PASS] Exported entry point: {want} ({len(exported)} global text symbol(s))")


def check_pipl(rsrc: Path, expect_name: str, expect_match: str,
               expect_flags: int, expect_flags2: int,
               identity_header: Path = None, sdk_headers: Path = None,
               expect_entry: str = DEFAULT_ENTRY, expect_category: str = DEFAULT_CATEGORY,
               expect_version: int = DEFAULT_PIPL_VERSION):
    raw_rsrc = rsrc.read_bytes()
    pipl_bytes = make_pipl.extract_pipl_from_rsrc(raw_rsrc)

    # Cross-check with DeRez -useDF when available.
    derez_proc = run_cmd(["xcrun", "DeRez", "-useDF", str(rsrc)], check=False)
    if derez_proc.returncode == 0:
        derez_bytes = parse_derez_pipl_bytes(derez_proc.stdout)
        if derez_bytes != pipl_bytes:
            raise VerificationError(
                f"DeRez payload ({len(derez_bytes)} B) disagrees with .rsrc payload ({len(pipl_bytes)} B)"
            )
        print(f"[PASS] DeRez -useDF PiPL extraction ({len(derez_bytes)} bytes)")
    else:
        print(f"[WARN] DeRez unavailable or failed; using direct .rsrc parse ({len(pipl_bytes)} bytes)")

    # Cross-check byte-for-byte with make_pipl.py if identity header + SDK headers are readable.
    if identity_header and identity_header.is_file() and sdk_headers and (sdk_headers / "AE_EffectVers.h").is_file():
        try:
            strings, numbers = make_pipl.identity(identity_header)
            expect_entry = strings["ENTRY"].decode("ascii")
            generated = make_pipl.build(strings, numbers, sdk_headers)
        except (OSError, ValueError) as exc:
            print(f"[WARN] make_pipl.py regeneration parity check skipped ({exc}); "
                  "field-level PiPL checks still enforced")
        else:
            if generated != pipl_bytes:
                raise VerificationError(
                    f"Bundle PiPL ({len(pipl_bytes)} B) does not match make_pipl.py output ({len(generated)} B)"
                )
            print(f"[PASS] make_pipl.py byte-for-byte parity with bundle PiPL ({len(generated)} bytes)")
    else:
        print("[WARN] AE SDK headers not found; skipping make_pipl.py regeneration parity check "
              "(field-level PiPL checks still enforced)")

    info = make_pipl.parse_pipl(pipl_bytes)
    errors = []
    if info.get("name") != expect_name:
        errors.append(f"name={info.get('name')!r} != {expect_name!r}")
    if info.get("category") != expect_category:
        errors.append(f"category={info.get('category')!r} != {expect_category!r}")
    if info.get("match_name") != expect_match:
        errors.append(f"matchName={info.get('match_name')!r} != {expect_match!r}")
    if info.get("version") != expect_version:
        got_v = info.get("version")
        got_vs = f"0x{got_v:08X}" if isinstance(got_v, int) else repr(got_v)
        errors.append(f"version(eVER)={got_vs} != 0x{expect_version:08X}")
    if info.get("flags") != expect_flags:
        got = info.get("flags")
        got_s = f"0x{got:08X}" if isinstance(got, int) else repr(got)
        errors.append(f"flags={got_s} != 0x{expect_flags:08X}")
    if info.get("flags2") != expect_flags2:
        got2 = info.get("flags2")
        got2_s = f"0x{got2:08X}" if isinstance(got2, int) else repr(got2)
        errors.append(f"flags2={got2_s} != 0x{expect_flags2:08X}")
    if info.get("kind") != "eFKT":
        errors.append(f"kind={info.get('kind')!r} != 'eFKT'")
    if info.get("entry64") != expect_entry:
        errors.append(f"ma64={info.get('entry64')!r} != {expect_entry!r}")

    if errors:
        raise VerificationError("PiPL validation failed:\n  - " + "\n  - ".join(errors))

    name_bytes = expect_name.encode("utf-8")
    print(
        f"[PASS] PiPL identity: name={info['name']!r} ({len(name_bytes)} UTF-8 bytes) "
        f"category={info.get('category')!r} matchName={info['match_name']!r} "
        f"version=0x{info['version']:08X} flags=0x{info['flags']:08X} flags2=0x{info['flags2']:08X} "
        f"sdk={info.get('sdk_version')}"
    )


def check_codesign(bundle: Path):
    run_cmd(["codesign", "--verify", "--strict", "--verbose=2", str(bundle)])
    info_proc = run_cmd(["codesign", "-dv", "--verbose=2", str(bundle)], check=False)
    sig_summary = ""
    for line in (info_proc.stderr or "").splitlines():
        if line.startswith(("Signature=", "Identifier=", "Format=")):
            sig_summary += f" ({line})"
    print(f"[PASS] codesign --verify --strict{sig_summary}")


def _readable_file(path: Path) -> bool:
    """True if `path` exists and can actually be opened (macOS TCC allows stat but blocks open)."""
    try:
        with path.open("rb") as fh:
            fh.read(1)
        return True
    except OSError:
        return False


def _probe_sdk_headers(root: Path):
    """Return the Headers directory under `root` if it holds readable AE_Effect.h + AE_EffectVers.h."""
    if not root:
        return None
    for sub in ("Headers", "Examples/Headers", "."):
        cand = root / sub
        if _readable_file(cand / "AE_Effect.h") and _readable_file(cand / "AE_EffectVers.h"):
            return cand.resolve()
    return None


def resolve_sdk_headers(sdk_root: Path = None, build_dir: Path = None):
    """Find AE SDK headers: --sdk-root > $AE_SDK_ROOT > CMakeCache.txt > common local paths."""
    candidates = []
    if sdk_root:
        candidates.append(Path(sdk_root))
    env_root = os.environ.get("AE_SDK_ROOT")
    if env_root:
        candidates.append(Path(env_root))
    if build_dir:
        cache = Path(build_dir) / "CMakeCache.txt"
        if cache.is_file():
            text = cache.read_text(encoding="utf-8", errors="replace")
            for var in ("AE_SDK_HEADERS", "AE_SDK_ROOT"):
                m = re.search(rf"^{var}:[A-Z]+=(.+)$", text, re.M)
                if m and m.group(1).strip():
                    candidates.append(Path(m.group(1).strip()))
    candidates.extend(COMMON_SDK_ROOTS)

    for cand in candidates:
        found = _probe_sdk_headers(cand)
        if found:
            return found
    return None


def main() -> int:
    default_stem = os.environ.get("BUNDLE_NAME") or os.environ.get("PLUGIN_NAME") or DEFAULT_BUNDLE_STEM
    default_bundle = REPO_ROOT / "build" / f"{default_stem}.plugin"
    default_identity = make_pipl.default_identity_header(REPO_ROOT)

    parser = argparse.ArgumentParser(description="Verify a built KinoLens macOS .plugin bundle")
    parser.add_argument("bundle_pos", nargs="?", default=None, metavar="bundle",
                        help=f"Path to .plugin bundle (default: build/{default_stem}.plugin)")
    parser.add_argument("--bundle", dest="bundle_opt", default=None,
                        help="Path to .plugin bundle (flag form of the positional argument)")
    parser.add_argument("--exe-name", default=os.environ.get("KINOLENS_EXE_NAME") or os.environ.get("CINEIRIS_EXE_NAME") or os.environ.get("ALI_EXE_NAME"),
                        help="Mach-O executable name override (default: Info.plist CFBundleExecutable)")
    parser.add_argument("--rsrc-name", default=os.environ.get("KINOLENS_RSRC_NAME") or os.environ.get("CINEIRIS_RSRC_NAME") or os.environ.get("ALI_RSRC_NAME"),
                        help="Resource file name override (default: <exe>.rsrc or sole *.rsrc)")
    parser.add_argument("--identity", type=Path, default=default_identity,
                        help="Path to identity header for byte-parity & expected PiPL values")
    parser.add_argument("--sdk-root", type=Path, default=None,
                        help="AE SDK root or Headers directory (default: $AE_SDK_ROOT / CMakeCache.txt / common paths)")
    parser.add_argument("--expect-bundle-id", default=DEFAULT_BUNDLE_ID,
                        help=f"Expected CFBundleIdentifier (default: {DEFAULT_BUNDLE_ID})")
    parser.add_argument("--expect-bundle-version", default=DEFAULT_BUNDLE_VERSION,
                        help=f"Expected CFBundleShortVersionString / CFBundleVersion (default: {DEFAULT_BUNDLE_VERSION})")
    parser.add_argument("--expect-exe", default=DEFAULT_BUNDLE_STEM,
                        help=f"Expected CFBundleExecutable / CFBundleName (default: {DEFAULT_BUNDLE_STEM})")
    parser.add_argument("--expect-display-name", default=DEFAULT_DISPLAY_NAME,
                        help="Expected CFBundleDisplayName (pass '' to skip)")
    parser.add_argument("--expect-name", default=None,
                        help="Expected PiPL name (default: derived from --identity header)")
    parser.add_argument("--expect-category", default=None,
                        help="Expected PiPL category (default: derived from --identity header)")
    parser.add_argument("--expect-match", default=None,
                        help="Expected PiPL matchName (default: derived from --identity header)")
    parser.add_argument("--expect-version", default=None,
                        help="Expected PiPL eVER hex/int (default: derived from --identity header)")
    parser.add_argument("--expect-flags", default=None,
                        help="Expected PiPL flags (default: derived from --identity header)")
    parser.add_argument("--expect-flags2", default=None,
                        help="Expected PiPL flags2 (default: derived from --identity header)")
    args = parser.parse_args()

    if args.bundle_opt and args.bundle_pos and Path(args.bundle_opt) != Path(args.bundle_pos):
        parser.error("pass the bundle path either positionally or via --bundle, not both")
    bundle_arg = args.bundle_opt or args.bundle_pos or str(default_bundle)
    bundle = Path(bundle_arg).resolve()
    if not bundle.is_dir():
        print(f"[FAIL] Bundle not found: {bundle}", file=sys.stderr)
        return 1

    # Derive expected PiPL identity from the header so a rename only needs one edit.
    hdr_name = DEFAULT_DISPLAY_NAME
    hdr_category = DEFAULT_CATEGORY
    hdr_match = DEFAULT_MATCH_NAME
    hdr_entry = DEFAULT_ENTRY
    hdr_version = DEFAULT_PIPL_VERSION
    hdr_flags = DEFAULT_FLAGS
    hdr_flags2 = DEFAULT_FLAGS2
    if args.identity and args.identity.is_file():
        try:
            strings, numbers = make_pipl.identity(args.identity)
            hdr_name = strings["NAME"].decode("utf-8")
            hdr_category = strings["CATEGORY"].decode("ascii")
            hdr_match = strings["MATCH"].decode("ascii")
            hdr_entry = strings["ENTRY"].decode("ascii")
            hdr_version = numbers["VERSION"]
            hdr_flags = numbers["FLAGS"]
            hdr_flags2 = numbers["FLAGS2"]
        except Exception as exc:
            print(f"[WARN] Could not parse identity header {args.identity}: {exc}", file=sys.stderr)

    expect_name = args.expect_name if args.expect_name is not None else hdr_name
    expect_category = args.expect_category if args.expect_category is not None else hdr_category
    expect_match = args.expect_match if args.expect_match is not None else hdr_match
    expect_version = int(args.expect_version, 0) if args.expect_version is not None else hdr_version
    expect_flags = int(args.expect_flags, 0) if args.expect_flags is not None else hdr_flags
    expect_flags2 = int(args.expect_flags2, 0) if args.expect_flags2 is not None else hdr_flags2
    sdk_headers = resolve_sdk_headers(args.sdk_root, build_dir=bundle.parent)

    print(f"=== Verifying {bundle} ===")
    try:
        binary, rsrc, plist = check_bundle_layout(bundle, exe_name=args.exe_name, rsrc_name=args.rsrc_name)
        check_info_plist(
            plist,
            expect_bundle_id=args.expect_bundle_id,
            expect_version=args.expect_bundle_version,
            expect_exe=args.expect_exe,
            expect_display_name=args.expect_display_name or None,
        )
        check_architectures(binary)
        check_exports(binary, entry_symbol=hdr_entry)
        check_pipl(
            rsrc,
            expect_name=expect_name,
            expect_match=expect_match,
            expect_flags=expect_flags,
            expect_flags2=expect_flags2,
            identity_header=args.identity,
            sdk_headers=sdk_headers,
            expect_entry=hdr_entry,
            expect_category=expect_category,
            expect_version=expect_version,
        )
        check_codesign(bundle)
    except VerificationError as exc:
        print(f"[FAIL] {exc}", file=sys.stderr)
        return 1

    size = binary.stat().st_size
    digest = sha256_file(binary)
    print(f"[INFO] Binary: {binary}")
    print(f"[INFO] Size:   {size:,} bytes")
    print(f"[INFO] SHA256: {digest}")
    print("=== ALL BUNDLE CHECKS PASSED ===")
    return 0


if __name__ == "__main__":
    sys.exit(main())
