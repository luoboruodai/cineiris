#!/usr/bin/env python3
"""Package a verified KinoLens .plugin (macOS) or .aex (Windows) into a reproducible release zip.

Defaults: --platform macos, --name KinoLens, --version 2.0.1 (from CMakeLists.txt),
--display-name "KinoLens 电影光学镜头".
  --platform macos   : --bundle KinoLens.plugin from build/KinoLens.plugin
  --platform windows : --bundle KinoLens.aex    from build-win/module/KinoLens.aex

Pre-flight gates (all must pass, or packaging aborts):
  1. macOS: python3 scripts/verify_bundle.py --bundle <bundle> + codesign --verify --strict
     Windows: python3 scripts/verify_windows_aex.py <KinoLens.aex>
  2. Privacy guard (staged tree + final zip entries)

Produces inside --out-dir:
  KinoLens-v<version>-macOS-universal/   (or KinoLens-v<version>-windows-x64/) staged folder
  KinoLens-v<version>-macOS-universal.zip (or KinoLens-v<version>-windows-x64.zip)
  SHA256SUMS.txt                         LF-terminated, `shasum -a 256 -c` compatible

Privacy guard rule
------------------
Every packaged file's relative path, symlink target, and raw bytes (both in the
staged folder and inside the final zip) are scanned for local machine paths:
  /Users/  \\Users\\  /.t3  .t3/  work/reference  /private/tmp/
  /private/var/folders/  /var/folders/  /home/
Any hit aborts packaging with a non-zero exit code. A hit is exempted only when
the matched path token begins with a standard Apple system / SDK / compiler
prefix (PRIVACY_ALLOWED_PREFIXES, e.g. /System/Library/, /usr/lib/,
/Applications/Xcode.app/Contents/Developer/, /Library/Developer/CommandLineTools/)
or the documented Adobe MediaCore install directory. Release Mach-O binaries
inspected on macOS contain only /System/Library/Frameworks/*.framework and
/usr/lib/lib*.dylib load commands, so no exemption is normally triggered; the
allowlist exists solely so legitimate Apple toolchain strings can never mask a
real /Users/<name> leak. Short patterns use path-context forms (/.t3, .t3/)
instead of a bare ".t3" to avoid random byte collisions in compressed Mach-O code.

Examples:
  python3 scripts/package_release.py
  python3 scripts/package_release.py --build-dir build --out-dir dist
  python3 scripts/package_release.py --platform windows
  SOURCE_DATE_EPOCH=1767225600 python3 scripts/package_release.py --out-dir /tmp/pkg_test
"""

import argparse
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import time
import zipfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent

DEFAULT_NAME = "KinoLens"
DEFAULT_VERSION = "2.0.1"
DEFAULT_DISPLAY_NAME = "KinoLens 电影光学镜头"

SYSTEM_MEDIA_CORE = "/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore"
USER_MEDIA_CORE = "$HOME/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore"
WINDOWS_MEDIA_CORE = r"C:\Program Files\Adobe\Common\Plug-ins\7.0\MediaCore"

# Default reproducible timestamp: 2026-01-01T00:00:00Z (ZIP format cannot store < 1980).
DEFAULT_SOURCE_DATE_EPOCH = 1767225600

# Local-machine path markers that must never ship inside a public release.
# (needle_bytes, human_readable_reason)
PRIVACY_FORBIDDEN_PATTERNS = (
    (b"/Users/", "macOS user home path (/Users/<name>/...)"),
    (b"\\Users\\", "Windows user profile path (...\\Users\\<name>\\...)"),
    (b"/.t3", "local workspace metadata directory (/.t3)"),
    (b".t3/", "local workspace metadata directory (.t3/)"),
    (b"work/reference", "local reference material path (work/reference)"),
    (b"/private/tmp/", "local temporary build path (/private/tmp/)"),
    (b"/private/var/folders/", "local per-user temp path (/private/var/folders/)"),
    (b"/var/folders/", "local per-user temp path (/var/folders/)"),
    (b"/home/", "Linux user home path (/home/<name>/...)"),
)

# Standard macOS system / SDK / compiler / Adobe install prefixes that are
# legitimate inside binaries or install docs. A forbidden match is ignored only
# if the path token starting at the match begins with one of these prefixes.
PRIVACY_ALLOWED_PREFIXES = (
    b"/System/Library/",
    b"/usr/lib/",
    b"/usr/include/",
    b"/Library/Developer/CommandLineTools/",
    b"/Applications/Xcode.app/Contents/Developer/",
    b"/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore",
)

_PATH_TOKEN_END = re.compile(rb"[\x00-\x20\"'<>|;,\)\]\}]")


class PrivacyViolation(RuntimeError):
    pass


def detect_version() -> str:
    """Read project(... VERSION X.Y.Z) from CMakeLists.txt; fall back to DEFAULT_VERSION."""
    cmake = REPO_ROOT / "CMakeLists.txt"
    if cmake.is_file():
        text = cmake.read_text(encoding="utf-8", errors="replace")
        m = re.search(r"project\s*\([^)]*?VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", text, re.IGNORECASE | re.DOTALL)
        if m:
            return m.group(1)
    return DEFAULT_VERSION


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def run_gate(cmd: list, label: str) -> None:
    print(f"[GATE] {label}: {' '.join(str(c) for c in cmd)}")
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.stdout.strip():
        for line in proc.stdout.rstrip().splitlines():
            print(f"       {line}")
    if proc.returncode != 0:
        if proc.stderr.strip():
            for line in proc.stderr.rstrip().splitlines():
                print(f"       {line}", file=sys.stderr)
        raise SystemExit(f"[FAIL] Pre-flight gate failed: {label} (exit {proc.returncode})")
    print(f"[PASS] {label}")


def _is_allowed_path_at(data: bytes, offset: int) -> bool:
    end_m = _PATH_TOKEN_END.search(data, offset)
    token = data[offset:end_m.start() if end_m else min(len(data), offset + 256)]
    return any(token.startswith(prefix) for prefix in PRIVACY_ALLOWED_PREFIXES)


def scan_bytes_for_privacy(data: bytes, label: str) -> list:
    """Return a list of human-readable privacy violations found in `data`."""
    violations = []
    for needle, reason in PRIVACY_FORBIDDEN_PATTERNS:
        start = 0
        reported = 0
        while True:
            idx = data.find(needle, start)
            if idx < 0:
                break
            start = idx + len(needle)
            if _is_allowed_path_at(data, idx):
                continue
            snippet = data[max(0, idx - 24):min(len(data), idx + 80)]
            snippet_text = snippet.decode("utf-8", errors="replace").replace("\n", " ")
            violations.append(f"{label}: offset {idx} matched {needle!r} ({reason}) near: {snippet_text!r}")
            reported += 1
            if reported >= 5:
                break
    return violations


def check_tree_privacy(root: Path) -> None:
    """Scan every entry name, symlink target, and file payload under `root`."""
    violations = []
    scanned = 0
    for path in sorted(root.rglob("*")):
        rel = path.relative_to(root).as_posix()
        violations.extend(scan_bytes_for_privacy(rel.encode("utf-8"), f"{rel} (entry name)"))
        if path.is_symlink():
            target = os.readlink(path)
            violations.extend(scan_bytes_for_privacy(target.encode("utf-8"), f"{rel} (symlink target)"))
        elif path.is_file():
            violations.extend(scan_bytes_for_privacy(path.read_bytes(), rel))
            scanned += 1
    if violations:
        raise PrivacyViolation("staged release tree:\n  - " + "\n  - ".join(violations))
    print(f"[PASS] Privacy guard (staged tree): {scanned} file(s) clean of local machine paths")


def check_zip_privacy(zip_path: Path) -> None:
    """Scan every entry name and decompressed payload inside the final zip."""
    violations = []
    scanned = 0
    with zipfile.ZipFile(zip_path, "r") as zf:
        for info in zf.infolist():
            violations.extend(scan_bytes_for_privacy(info.filename.encode("utf-8"), f"{info.filename} (zip entry)"))
            if not info.is_dir():
                violations.extend(scan_bytes_for_privacy(zf.read(info), info.filename))
                scanned += 1
    if violations:
        raise PrivacyViolation(f"{zip_path.name}:\n  - " + "\n  - ".join(violations))
    print(f"[PASS] Privacy guard (zip contents): {scanned} file(s) clean of local machine paths")


def install_script_text(bundle_name: str, display_name: str) -> str:
    return f"""#!/usr/bin/env bash
# {display_name} — macOS installer for Adobe After Effects (MediaCore 7.0)
# Usage:
#   ./install_macos.sh           # system-wide install (prompts for sudo)
#   ./install_macos.sh --user    # per-user install (no sudo required)
set -euo pipefail

BUNDLE="{bundle_name}"
SRC_DIR="$(cd "$(dirname "${{BASH_SOURCE[0]}}")" && pwd)"
SRC="$SRC_DIR/$BUNDLE"

MODE="system"
if [ "${{1:-}}" = "--user" ]; then
  MODE="user"
elif [ -n "${{1:-}}" ]; then
  echo "Usage: $0 [--user]" >&2
  exit 2
fi

if [ ! -d "$SRC" ]; then
  echo "Error: $BUNDLE not found next to this script ($SRC)" >&2
  exit 1
fi

if [ "$MODE" = "user" ]; then
  DEST="{USER_MEDIA_CORE}"
  mkdir -p "$DEST"
  rm -rf "$DEST/$BUNDLE"
  ditto --norsrc "$SRC" "$DEST/$BUNDLE"
  xattr -dr com.apple.quarantine "$DEST/$BUNDLE" 2>/dev/null || true
  echo "Installed (per-user) to: $DEST/$BUNDLE"
else
  DEST="{SYSTEM_MEDIA_CORE}"
  echo "Installing $BUNDLE to: $DEST"
  echo "Administrator privileges are required (sudo)..."
  sudo mkdir -p "$DEST"
  sudo rm -rf "$DEST/$BUNDLE"
  sudo ditto --norsrc "$SRC" "$DEST/$BUNDLE"
  sudo xattr -dr com.apple.quarantine "$DEST/$BUNDLE" 2>/dev/null || true
  echo "Installed (system-wide) to: $DEST/$BUNDLE"
fi

echo ""
echo "Next steps / 下一步:"
echo "  1. Quit After Effects completely (Cmd+Q), then relaunch. / 完全退出并重启 After Effects。"
echo "  2. Choose Effect > KinoLens > {display_name} / 在菜单中选择：效果 > KinoLens > {display_name}"
"""


def install_txt_text(bundle_name: str, display_name: str, version: str) -> str:
    return f"""{display_name} v{version} — Installation / 安装说明
================================================================
macOS Universal (Apple Silicon arm64 + Intel x86_64) · Adobe After Effects

[English]
1. Quit After Effects completely (Cmd+Q).
2. Drag "{bundle_name}" into:
     {SYSTEM_MEDIA_CORE}/
   (Per-user alternative, no admin rights:
     ~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/)
   Or run the optional helper in Terminal:  ./install_macos.sh   (or ./install_macos.sh --user)
3. This plug-in is ad-hoc signed. If macOS blocks it, remove quarantine in Terminal:
     xattr -dr com.apple.quarantine "{SYSTEM_MEDIA_CORE}/{bundle_name}"
4. Restart After Effects, then apply:
     Effect > KinoLens > {display_name}
   Recommended: apply on an Adjustment Layer; use 32-bpc for HDR bokeh highlights.
5. v1 migration: matchName changed to KinoLens_CinemaLens. Old CineIris projects still\n   need CineIris.plugin; re-apply KinoLens manually (settings/keyframes are not relinked).\n6. Uninstall: quit AE, delete "{bundle_name}" from the folder above, relaunch AE.

[简体中文]
1. 完全退出 After Effects（Cmd+Q）。
2. 将「{bundle_name}」拖入以下目录：
     {SYSTEM_MEDIA_CORE}/
   （免管理员权限的当前用户目录：
     ~/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/）
   也可以在「终端」中运行附带脚本：./install_macos.sh（或免 sudo 的 ./install_macos.sh --user）
3. 本插件为临时签名（ad-hoc）。若被 macOS 拦截，请在「终端」执行：
     xattr -dr com.apple.quarantine "{SYSTEM_MEDIA_CORE}/{bundle_name}"
4. 重启 After Effects，在菜单中选择：
     效果 > KinoLens > {display_name}
   建议添加到「调整图层」上使用；项目设为 32-bpc 可获得 HDR 焦外高光。
5. v1 工程迁移：matchName 已改为 KinoLens_CinemaLens。旧 CineIris 工程仍需保留\n   CineIris.plugin；请手动为图层重新施加 KinoLens（不会自动重连参数和关键帧）。\n6. 卸载：退出 AE，删除上述目录中的「{bundle_name}」，再重启 AE。
"""


def install_windows_txt_text(aex_name: str, display_name: str, version: str) -> str:
    return f"""{display_name} v{version} — Installation / 安装说明
================================================================
Windows x64 · Adobe After Effects (MediaCore 7.0)

[English]
1. Quit After Effects completely.
2. Copy "{aex_name}" into:
     {WINDOWS_MEDIA_CORE}/
   (Create the MediaCore folder if it does not exist. Administrator rights are
    required for C:\\Program Files.)
   One-click option: right-click or double-click "install_windows.bat" and
   approve the Windows UAC prompt (it copies {aex_name} for you).
3. Restart After Effects, then apply:
     Effect > KinoLens > {display_name}
   Recommended: apply on an Adjustment Layer; use 32-bpc for HDR bokeh highlights.
4. This build is self-contained (MinGW runtime statically linked); no extra
   runtime DLLs or Visual C++ redistributable are required.
5. v1 migration: matchName is KinoLens_CinemaLens. Old CineIris projects still
   need the legacy plug-in; re-apply KinoLens manually (settings/keyframes are
   not relinked).
6. Uninstall: quit AE, delete "{aex_name}" from the folder above, relaunch AE.

[简体中文]
1. 完全退出 After Effects。
2. 将「{aex_name}」复制到以下目录：
     {WINDOWS_MEDIA_CORE}/
   （若 MediaCore 文件夹不存在请新建；写入 C:\\Program Files 需要管理员权限。）
   一键安装：双击「install_windows.bat」并在弹出的用户账户控制（UAC）提示中
   点击「是」，脚本会自动完成复制。
3. 重启 After Effects，在菜单中选择：
     效果 > KinoLens > {display_name}
   建议添加到「调整图层」上使用；项目设为 32-bpc 可获得 HDR 焦外高光。
4. 本版本已静态链接 MinGW 运行库，无需额外安装运行库 DLL 或 VC++ 运行环境。
5. v1 工程迁移：matchName 为 KinoLens_CinemaLens。旧 CineIris 工程仍需保留旧插件；
   请手动重新施加 KinoLens（不会自动重连参数和关键帧）。
6. 卸载：退出 AE，删除上述目录中的「{aex_name}」，再重启 AE。
"""


def install_windows_batch_text(aex_name: str, display_name: str) -> str:
    # Plain top-level commands + simple IF blocks (no batch label gotchas).
    return f"""@echo off
setlocal
set "PLUGIN={aex_name}"
set "DEST={WINDOWS_MEDIA_CORE}"

net session >nul 2>&1
if errorlevel 1 (
    echo Requesting administrator privileges / 正在请求管理员权限...
    powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -LiteralPath '%~f0' -Verb RunAs"
    exit /b 0
)

if not exist "%~dp0%PLUGIN%" (
    echo [ERROR] %PLUGIN% not found next to this script.
    echo [错误] 未在脚本同目录找到 %PLUGIN%。
    pause
    exit /b 1
)

if not exist "%DEST%" mkdir "%DEST%"
copy /Y "%~dp0%PLUGIN%" "%DEST%\\%PLUGIN%" >nul
if errorlevel 1 (
    echo [ERROR] Copy failed. Please copy %PLUGIN% manually to:
    echo         %DEST%
    echo [错误] 复制失败，请手动将 %PLUGIN% 复制到上述目录。
    pause
    exit /b 1
)

echo [OK] Installed %PLUGIN% to:
echo      %DEST%
echo.
echo Restart After Effects to load: {display_name}
echo 请重启 After Effects 以加载：{display_name}
pause
"""


def write_batch_crlf(path: Path, text: str) -> None:
    data = text.replace("\r\n", "\n").replace("\r", "\n").replace("\n", "\r\n").encode("utf-8")
    path.write_bytes(data)
    os.chmod(path, 0o644)


def copy_bundle_clean(src: Path, dst: Path) -> None:
    """Copy the bundle preserving permissions/symlinks, dropping macOS junk files."""
    def ignore(_dir, names):
        return [n for n in names if n == ".DS_Store" or n.startswith("._")]

    shutil.copytree(src, dst, symlinks=True, ignore=ignore)
    # Strip extended attributes (e.g. com.apple.quarantine) from the staged copy.
    if shutil.which("xattr"):
        subprocess.run(["xattr", "-cr", str(dst)], capture_output=True)


def normalized_mode(path: Path) -> int:
    if path.is_dir():
        return 0o755
    mode = path.lstat().st_mode
    return 0o755 if (mode & stat.S_IXUSR) else 0o644


def write_reproducible_zip(stage_dir: Path, zip_path: Path, epoch: int) -> None:
    """Create a byte-for-byte reproducible zip: sorted entries, fixed timestamps & modes."""
    dt = time.gmtime(max(epoch, 315532800))  # clamp to >= 1980-01-01 for ZIP format
    date_time = (dt.tm_year, dt.tm_mon, dt.tm_mday, dt.tm_hour, dt.tm_min, dt.tm_sec)

    root = stage_dir.parent
    entries = sorted(stage_dir.rglob("*"), key=lambda p: p.relative_to(root).as_posix())

    if zip_path.exists():
        zip_path.unlink()

    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for path in entries:
            rel = path.relative_to(root).as_posix()
            is_dir = path.is_dir() and not path.is_symlink()
            arcname = rel + "/" if is_dir else rel
            info = zipfile.ZipInfo(arcname, date_time=date_time)
            info.create_system = 3  # Unix — preserves permission bits on extraction
            info.compress_type = zipfile.ZIP_DEFLATED
            if is_dir:
                info.external_attr = (stat.S_IFDIR | normalized_mode(path)) << 16
                zf.writestr(info, b"")
            elif path.is_symlink():
                info.external_attr = (stat.S_IFLNK | 0o777) << 16
                zf.writestr(info, os.readlink(path).encode("utf-8"))
            else:
                info.external_attr = (stat.S_IFREG | normalized_mode(path)) << 16
                zf.writestr(info, path.read_bytes())


def write_text_lf(path: Path, text: str, executable: bool = False) -> None:
    data = text.replace("\r\n", "\n").replace("\r", "\n").encode("utf-8")
    path.write_bytes(data)
    os.chmod(path, 0o755 if executable else 0o644)


def main() -> int:
    ap = argparse.ArgumentParser(description="Package a verified KinoLens macOS or Windows AE plug-in into a release zip")
    ap.add_argument("--platform", choices=("macos", "windows"), default="macos",
                    help="Target platform package format (default: macos)")
    ap.add_argument("--name", default=DEFAULT_NAME, help=f"Release/package name prefix (default: {DEFAULT_NAME})")
    ap.add_argument("--bundle", default=None, help="Bundle filename (default: <name>.plugin on macOS, <name>.aex on Windows)")
    ap.add_argument("--version", default=None,
                    help=f"Version X.Y.Z (default: read from CMakeLists.txt, fallback {DEFAULT_VERSION})")
    ap.add_argument("--build-dir", type=Path, default=None,
                    help="Build directory (default: build on macOS, build-win on Windows)")
    ap.add_argument("--out-dir", type=Path, default=REPO_ROOT / "dist", help="Output directory (default: dist)")
    ap.add_argument("--display-name", default=DEFAULT_DISPLAY_NAME,
                    help=f"Human-readable effect name for docs (default: {DEFAULT_DISPLAY_NAME})")
    args = ap.parse_args()

    is_windows = args.platform == "windows"
    build_dir = args.build_dir or (REPO_ROOT / ("build-win" if is_windows else "build"))
    bundle_name = args.bundle or (f"{args.name}.aex" if is_windows else f"{args.name}.plugin")
    version = args.version or detect_version()
    display_name = args.display_name

    if is_windows:
        candidates = [build_dir / "module" / bundle_name, build_dir / bundle_name]
        bundle_src = next((p.resolve() for p in candidates if p.is_file()), candidates[0].resolve())
        if not bundle_src.is_file():
            raise SystemExit(f"[FAIL] Windows plug-in not found: {bundle_src}\n       Build it first with ./scripts/build_windows_mingw.sh")
    else:
        bundle_src = (build_dir / bundle_name).resolve()
        if not bundle_src.is_dir():
            raise SystemExit(f"[FAIL] Bundle not found: {bundle_src}\n       Build it first with ./scripts/build_macos.sh")

    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    print(f"=== Packaging {display_name} v{version} ({'Windows x64' if is_windows else 'macOS universal'}) ===")
    print(f"    {'plug-in' if is_windows else 'bundle '} : {bundle_src}")
    print(f"    output : {out_dir}")

    # --- Pre-flight verification gates ---
    windows_gate_extra = []
    if is_windows:
        windows_gate_extra = ["--expect-version", version]
        local_pipl = build_dir / "kinolens.pipl"
        if local_pipl.is_file():
            windows_gate_extra += ["--pipl", str(local_pipl)]
        run_gate([sys.executable, str(SCRIPT_DIR / "verify_windows_aex.py"),
                  str(bundle_src)] + windows_gate_extra, "verify_windows_aex.py")
    else:
        run_gate([sys.executable, str(SCRIPT_DIR / "verify_bundle.py"), "--bundle", str(bundle_src)],
                 "verify_bundle.py")
        run_gate(["codesign", "--verify", "--strict", str(bundle_src)],
                 "codesign --verify --strict")

    # --- Stage release folder ---
    pkg_stem = f"{args.name}-v{version}-{'windows-x64' if is_windows else 'macOS-universal'}"
    stage_dir = out_dir / pkg_stem
    if stage_dir.exists():
        shutil.rmtree(stage_dir)
    stage_dir.mkdir(parents=True)

    staged_bundle = stage_dir / bundle_name
    if is_windows:
        shutil.copyfile(bundle_src, staged_bundle)
        os.chmod(staged_bundle, 0o644)
        write_text_lf(stage_dir / "INSTALL.txt", install_windows_txt_text(bundle_name, display_name, version))
        write_batch_crlf(stage_dir / "install_windows.bat", install_windows_batch_text(bundle_name, display_name))
    else:
        copy_bundle_clean(bundle_src, staged_bundle)
        write_text_lf(stage_dir / "INSTALL.txt", install_txt_text(bundle_name, display_name, version))
        write_text_lf(stage_dir / "install_macos.sh", install_script_text(bundle_name, display_name), executable=True)

    license_src = REPO_ROOT / "LICENSE"
    if license_src.is_file():
        write_text_lf(stage_dir / "LICENSE", license_src.read_text(encoding="utf-8"))
    else:
        raise SystemExit(f"[FAIL] LICENSE not found at repo root: {license_src}")

    # --- Privacy guard on staged tree (before any zip is produced) ---
    try:
        check_tree_privacy(stage_dir)
    except PrivacyViolation as exc:
        shutil.rmtree(stage_dir, ignore_errors=True)
        raise SystemExit(f"[FAIL] Privacy guard aborted packaging ({exc})")

    # --- Re-verify the staged payload after copy ---
    if is_windows:
        run_gate([sys.executable, str(SCRIPT_DIR / "verify_windows_aex.py"),
                  str(staged_bundle)] + windows_gate_extra,
                 "verify_windows_aex.py (staged copy)")
    else:
        run_gate(["codesign", "--verify", "--strict", str(staged_bundle)],
                 "codesign --verify --strict (staged copy)")

    # --- Reproducible zip ---
    epoch = int(os.environ.get("SOURCE_DATE_EPOCH", DEFAULT_SOURCE_DATE_EPOCH))
    zip_path = out_dir / f"{pkg_stem}.zip"
    sums_path = out_dir / "SHA256SUMS.txt"
    write_reproducible_zip(stage_dir, zip_path, epoch)

    # --- Privacy guard on final zip entries ---
    try:
        check_zip_privacy(zip_path)
    except PrivacyViolation as exc:
        zip_path.unlink(missing_ok=True)
        sums_path.unlink(missing_ok=True)
        raise SystemExit(f"[FAIL] Privacy guard aborted packaging ({exc})")

    # --- SHA256SUMS.txt (LF, `shasum -a 256 -c` compatible) ---
    zip_hash = sha256_file(zip_path)
    sums_path.write_bytes(f"{zip_hash}  {zip_path.name}\n".encode("utf-8"))

    size_mb = zip_path.stat().st_size / (1024 * 1024)
    print("")
    print("=== Release package ready ===")
    print(f"  staged : {stage_dir}")
    print(f"  zip    : {zip_path} ({size_mb:.2f} MB)")
    print(f"  sha256 : {zip_hash}")
    print(f"  sums   : {sums_path}")
    print("")
    print(f"Verify with: (cd {out_dir} && shasum -a 256 -c SHA256SUMS.txt)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
