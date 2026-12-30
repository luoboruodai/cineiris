#!/usr/bin/env python3
"""Pixel-content assertion gate for KinoLens (电影光学镜头) renders (AE host + offline CLI).

Why this exists:
  `tests/ae_host_verify.jsx` historically only verified "PNG exists and > 1000 bytes",
  which let a nearly pitch-black 32-bpc render (`mean=(2.5,1.6,1.4), max=26/255`)
  pass with `"success": true`. This gate decodes actual pixels and fails loudly.

Zero third-party dependencies: Python 3 stdlib + ffmpeg (PNG -> rawvideo rgb24).
Binary PPM (P6) files are decoded natively without ffmpeg.

Offline CLI renderer: `./build/kinolens_cli_render --out-dir build/renders`
(default output directory when run from the repo root: `work/renders`).

Usage:
  ./build/kinolens_cli_render --out-dir build/renders
  python3 scripts/check_render_stats.py build/renders
  python3 scripts/check_render_stats.py work/renders --pattern '[0-9][0-9]_*.ppm'
  python3 scripts/check_render_stats.py work/ae_host/ae_0*.png
  python3 scripts/check_render_stats.py work/ae_host --expect work/ae_host/expectations.json \
      --verify-report work/ae_host/ae_verify_report.json --json work/ae_host/render_stats.json

Exit codes:
  0 = all assertions passed
  1 = one or more pixel / pairwise / parity assertions failed
  2 = usage, I/O, decode, or expectations-schema error
"""

import argparse
import fnmatch
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import time
from collections import Counter
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent

# ---------------------------------------------------------------------------
# Default thresholds
# ---------------------------------------------------------------------------
DEFAULT_MIN_MAX = 60.0            # peak channel value (0..255); catches near-black 32bpc bug
DEFAULT_MIN_STDDEV = 3.0          # spatial RMS stddev across RGB; catches flat output
DEFAULT_MIN_UNIQUE = 16           # distinct RGB triples for beauty/sweep renders
DEFAULT_MIN_UNIQUE_IDENTITY = 2   # identity pass-through of flat solids may have few colors
DEFAULT_MAX_NEAR_BLACK_PCT = 95.0 # % of pixels with all channels < 8
DEFAULT_NEAR_BLACK_LEVEL = 8      # channel threshold for "near black"
DEFAULT_CLIP_LEVEL = 250          # channel threshold for "clipped"
DEFAULT_PARITY_REL_TOL_PCT = 12.0 # 8/16/32-bpc mean agreement tolerance

DEFAULT_DEBUG_PATTERNS = ["*coc*", "*debug*", "*depth*", "*aperture*"]
DEFAULT_IDENTITY_PATTERNS = ["*identity*", "*passthrough*"]
DEFAULT_NON_RENDER_EXCLUDES = [
    "contact_sheet.png",
    "*_sheet.png",
    "screen_*.png",
    "ae26_*.png",
    "probe_*.png",
]
UNIQUE_EXACT_PIXEL_LIMIT = 400000


class GateError(RuntimeError):
    """Fatal setup/IO/decode error (exit code 2)."""


# ---------------------------------------------------------------------------
# Image decoding
# ---------------------------------------------------------------------------
def resolve_ffmpeg(explicit=None):
    candidates = []
    if explicit:
        candidates.append(explicit)
    env_ff = os.environ.get("KINOLENS_FFMPEG") or os.environ.get("CINEIRIS_FFMPEG") or os.environ.get("ALIRIS_FFMPEG")
    if env_ff:
        candidates.append(env_ff)
    candidates.append("/opt/homebrew/bin/ffmpeg")
    which = shutil.which("ffmpeg")
    if which:
        candidates.append(which)
    for c in candidates:
        if c and Path(c).is_file() and os.access(str(c), os.X_OK):
            return str(c)
    return None


def png_dimensions(path: Path):
    with path.open("rb") as f:
        header = f.read(24)
    if len(header) >= 24 and header[:8] == b"\x89PNG\r\n\x1a\n" and header[12:16] == b"IHDR":
        w, h = struct.unpack(">II", header[16:24])
        if w > 0 and h > 0:
            return w, h
    return None


def decode_ppm(path: Path):
    """Decode binary P6 / ASCII P3 PPM into (width, height, rgb24 bytes)."""
    data = path.read_bytes()
    if len(data) < 2 or data[:1] != b"P" or data[1:2] not in (b"6", b"3"):
        raise GateError(f"{path.name}: unsupported PPM magic")
    is_binary = data[1:2] == b"6"

    tokens = []
    i = 2
    n = len(data)
    while len(tokens) < 3 and i < n:
        while i < n and data[i:i + 1] in b" \t\r\n":
            i += 1
        if i < n and data[i:i + 1] == b"#":
            while i < n and data[i:i + 1] != b"\n":
                i += 1
            continue
        start = i
        while i < n and data[i:i + 1] not in b" \t\r\n":
            i += 1
        tokens.append(data[start:i])
    if len(tokens) < 3:
        raise GateError(f"{path.name}: truncated PPM header")
    w, h, maxval = int(tokens[0]), int(tokens[1]), int(tokens[2])
    if w <= 0 or h <= 0 or maxval <= 0:
        raise GateError(f"{path.name}: invalid PPM dimensions {w}x{h} maxval={maxval}")

    if is_binary:
        i += 1  # single whitespace byte after maxval
        raw = data[i:]
        if maxval < 256:
            expected = w * h * 3
            if len(raw) < expected:
                raise GateError(f"{path.name}: truncated PPM payload ({len(raw)} < {expected})")
            rgb = bytes(raw[:expected])
        else:
            expected = w * h * 6
            if len(raw) < expected:
                raise GateError(f"{path.name}: truncated 16-bit PPM payload")
            rgb = bytes(raw[0:expected:2])  # big-endian MSB -> 8-bit
    else:
        vals = data[i:].split()
        expected = w * h * 3
        if len(vals) < expected:
            raise GateError(f"{path.name}: truncated P3 payload")
        scale = 255.0 / float(maxval)
        rgb = bytes(min(255, max(0, int(round(int(v) * scale)))) for v in vals[:expected])
    return w, h, rgb


def decode_image_rgb24(path: Path, ffmpeg_bin):
    """Return (width, height, rgb24 bytes) for PNG / PPM / any ffmpeg-readable image."""
    if not path.is_file():
        raise GateError(f"missing image: {path}")

    suffix = path.suffix.lower()
    if suffix in (".ppm", ".pnm"):
        return decode_ppm(path)

    if not ffmpeg_bin:
        raise GateError(
            f"ffmpeg not found (needed to decode {path.name}); "
            f"install ffmpeg or pass --ffmpeg / set CINEIRIS_FFMPEG"
        )

    dims = png_dimensions(path) if suffix == ".png" else None
    cmd = [ffmpeg_bin, "-v", "error", "-i", str(path)]
    if dims is not None:
        w, h = dims
    else:
        cmd += ["-vf", "scale=iw:ih"]
        w = h = None
    cmd += ["-f", "rawvideo", "-pix_fmt", "rgb24", "-"]
    proc = subprocess.run(cmd, capture_output=True)
    if proc.returncode != 0:
        detail = proc.stderr.decode("utf-8", "replace").strip()
        raise GateError(f"ffmpeg failed to decode {path.name}: {detail}")
    raw = proc.stdout
    if w is None or h is None:
        raise GateError(f"{path.name}: could not determine dimensions (only PNG/PPM supported without ffprobe)")
    expected = w * h * 3
    if len(raw) != expected:
        raise GateError(f"{path.name}: decoded {len(raw)} bytes, expected {expected} ({w}x{h} rgb24)")
    return w, h, raw


# ---------------------------------------------------------------------------
# Statistics
# ---------------------------------------------------------------------------
def _channel_moments(hist, n):
    if n <= 0 or not hist:
        return 0.0, 0.0, 0, 0
    total = 0
    for val, cnt in hist.items():
        total += val * cnt
    mean = total / float(n)
    acc = 0.0
    for val, cnt in hist.items():
        d = val - mean
        acc += d * d * cnt
    var = max(0.0, acc / float(n))
    return mean, math.sqrt(var), min(hist), max(hist)


def compute_stats(path: Path, w: int, h: int, raw: bytes,
                  near_black_level=DEFAULT_NEAR_BLACK_LEVEL,
                  clip_level=DEFAULT_CLIP_LEVEL):
    n = w * h
    r = raw[0::3]
    g = raw[1::3]
    b = raw[2::3]

    hr, hg, hb = Counter(r), Counter(g), Counter(b)
    mr, sr, minr, maxr = _channel_moments(hr, n)
    mg, sg, ming, maxg = _channel_moments(hg, n)
    mb, sb, minb, maxb = _channel_moments(hb, n)

    mean_luma = 0.2126 * mr + 0.7152 * mg + 0.0722 * mb
    stddev = math.sqrt((sr * sr + sg * sg + sb * sb) / 3.0)

    # Distinct RGB triples (exact for test-sized frames, strided estimate for huge frames).
    estimated = False
    if n <= UNIQUE_EXACT_PIXEL_LIMIT:
        uniq = len(set(zip(r, g, b)))
    else:
        stride = max(1, n // 200000)
        uniq = len(set(zip(r[::stride], g[::stride], b[::stride])))
        estimated = True

    # Near-black: all channels < near_black_level; Clipped: any channel >= clip_level.
    max_ch = bytes(map(max, r, g, b))
    hmax = Counter(max_ch)
    near_black = sum(cnt for val, cnt in hmax.items() if val < near_black_level)
    clipped_any = sum(cnt for val, cnt in hmax.items() if val >= clip_level)
    min_ch = bytes(map(min, r, g, b))
    clipped_all = sum(cnt for val, cnt in Counter(min_ch).items() if val >= clip_level)

    return {
        "file": path.name,
        "path": str(path),
        "width": w,
        "height": h,
        "pixels": n,
        "mean_rgb": [round(mr, 3), round(mg, 3), round(mb, 3)],
        "mean_luma": round(mean_luma, 3),
        "min_rgb": [minr, ming, minb],
        "max_rgb": [maxr, maxg, maxb],
        "max_val": max(maxr, maxg, maxb),
        "stddev_rgb": [round(sr, 3), round(sg, 3), round(sb, 3)],
        "stddev": round(stddev, 3),
        "unique_colors": uniq,
        "unique_estimated": estimated,
        "near_black_pct": round(100.0 * near_black / float(n), 3),
        "clipped_pct": round(100.0 * clipped_any / float(n), 3),
        "clipped_all_pct": round(100.0 * clipped_all / float(n), 3),
    }


def compare_pair(raw_a: bytes, raw_b: bytes):
    """Mean absolute difference (0..255), RMSE, and max per-channel abs diff."""
    if len(raw_a) != len(raw_b):
        raise GateError("pairwise comparison requires identical dimensions")
    if raw_a == raw_b:
        return 0.0, 0.0, 0
    total = sum(map(abs, map(int.__sub__, raw_a, raw_b)))
    mad = total / float(len(raw_a))
    sq = 0.0
    max_d = 0
    for x, y in zip(raw_a, raw_b):
        d = x - y
        sq += d * d
        ad = -d if d < 0 else d
        if ad > max_d:
            max_d = ad
    rmse = math.sqrt(sq / float(len(raw_a)))
    return mad, rmse, max_d


def mean_rel_diff_pct(stats_a, stats_b):
    """Worst relative % difference across R, G, B and Rec.709 luma means."""
    worst = 0.0
    va = list(stats_a["mean_rgb"]) + [stats_a["mean_luma"]]
    vb = list(stats_b["mean_rgb"]) + [stats_b["mean_luma"]]
    for a, b in zip(va, vb):
        denom = max(abs(a), abs(b), 1.0)
        rel = 100.0 * abs(a - b) / denom
        if rel > worst:
            worst = rel
    return worst


# ---------------------------------------------------------------------------
# Role classification & per-image assertions
# ---------------------------------------------------------------------------
def classify_role(filename: str, explicit_role, debug_patterns, identity_patterns):
    if explicit_role:
        return str(explicit_role).lower()
    low = filename.lower()
    for pat in debug_patterns:
        if fnmatch.fnmatch(low, pat.lower()):
            return "debug"
    for pat in identity_patterns:
        if fnmatch.fnmatch(low, pat.lower()):
            return "identity"
    return "beauty"


def evaluate_image(stats, role, cfg, overrides):
    """Return list of failure strings (empty == PASS).

    Precedence: explicit per-image override > role-specific default > global default.
    Debug views (CoC / Depth / Aperture) skip variance/uniqueness checks but must still
    clear the brightness gate (`max >= min_max`) so an all-black debug view fails too.
    Identity pass-through renders of flat solid test charts legitimately have few unique
    colors, so they use `min_unique_identity` (>= 2, still catching single-color output)
    unless explicitly overridden per image or via --min-unique.
    """
    failures = []
    min_max = float(overrides["min_max"]) if overrides.get("min_max") is not None else cfg["min_max"]
    if stats["max_val"] < min_max:
        failures.append(
            f"max={stats['max_val']} < {min_max:g} (near-black/broken render; "
            f"mean={stats['mean_luma']:.1f}, nb={stats['near_black_pct']:.1f}%)"
        )

    max_nb = (
        float(overrides["max_near_black_pct"])
        if overrides.get("max_near_black_pct") is not None
        else cfg["max_near_black_pct"]
    )
    if stats["near_black_pct"] > max_nb:
        failures.append(f"near_black={stats['near_black_pct']:.1f}% > {max_nb:g}%")

    min_luma = cfg["min_mean_luma"]
    if min_luma > 0 and stats["mean_luma"] < min_luma:
        failures.append(f"mean_luma={stats['mean_luma']:.1f} < {min_luma:g}")

    if role != "debug":
        min_std = cfg["min_stddev"]
        if stats["stddev"] < min_std:
            failures.append(f"stddev={stats['stddev']:.2f} < {min_std:g} (flat output)")

        if "min_unique" in overrides and overrides["min_unique"] is not None:
            min_u = int(overrides["min_unique"])
        elif cfg.get("force_min_unique"):
            min_u = int(cfg["min_unique"])
        elif role == "identity":
            min_u = int(cfg["min_unique_identity"])
        else:
            min_u = int(cfg["min_unique"])
        if stats["unique_colors"] < min_u:
            failures.append(f"unique={stats['unique_colors']} < {min_u} (flat/banded output)")

    return failures


# ---------------------------------------------------------------------------
# Input collection & expectations
# ---------------------------------------------------------------------------
def collect_input_files(paths, patterns, excludes):
    files = []
    seen = set()

    def add(p: Path):
        rp = p.resolve()
        if rp in seen:
            return
        seen.add(rp)
        files.append(p)

    for raw_p in paths:
        p = Path(raw_p)
        if p.is_dir():
            matched = []
            for entry in sorted(p.iterdir()):
                if not entry.is_file():
                    continue
                name = entry.name
                if not any(fnmatch.fnmatch(name, pat) for pat in patterns):
                    continue
                if any(fnmatch.fnmatch(name, pat) for pat in excludes):
                    continue
                matched.append(entry)
            for m in matched:
                add(m)
        elif p.is_file():
            add(p)
        else:
            raise GateError(f"input path does not exist: {p}")
    return files


def load_expectations(path: Path):
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        raise GateError(f"failed to read expectations {path}: {exc}")
    if not isinstance(data, dict):
        raise GateError(f"expectations {path} must be a JSON object")
    return data


def verify_host_report(report_path: Path, analyzed_names, expectations_dir=None):
    """Cross-check ae_verify_report.json (steps, renders, errors, language dumps)."""
    failures = []
    checks = []
    try:
        rep = json.loads(report_path.read_text(encoding="utf-8"))
    except Exception as exc:
        raise GateError(f"failed to read host report {report_path}: {exc}")

    def rec(name, ok, detail):
        checks.append({"name": name, "ok": bool(ok), "detail": detail})
        if not ok:
            failures.append(f"host-report: {name}: {detail}")

    rec("report.success", rep.get("success") is True, f"success={rep.get('success')!r}")
    errs = rep.get("errors", [])
    rec("report.errors empty", len(errs) == 0, f"{len(errs)} error(s): {errs[:3]}")
    for st in rep.get("steps", []):
        rec(f"step:{st.get('name')}", bool(st.get("ok")), str(st.get("detail", "")))
    for rd in rep.get("renders", []):
        fn = rd.get("file")
        rec(f"render-ok:{fn}", bool(rd.get("ok")), f"bytes={rd.get('bytes')}")
        if fn:
            rec(f"render-analyzed:{fn}", fn in analyzed_names, "present in pixel-stats set")

    lang = rep.get("param_names_by_language")
    if lang is not None:
        for code in ("1", "2", "3"):
            dump = lang.get(code) or lang.get(int(code))
            if not isinstance(dump, dict) or not dump:
                rec(f"lang-dump:{code}", False, "missing or empty")
                continue
            names = [str(v) for v in dump.values()]
            empty = sum(1 for nm in names if not nm.strip() or "???" in nm)
            has_cjk = any(any("\u4e00" <= ch <= "\u9fff" for ch in nm) for nm in names)
            if code == "2":
                ok = empty == 0 and has_cjk
                detail = f"n={len(names)} empty={empty} has_cjk={has_cjk}"
            elif code == "3":
                ok = empty == 0 and not has_cjk
                detail = f"n={len(names)} empty={empty} has_cjk={has_cjk} (EN must be CJK-free)"
            else:
                ok = empty == 0
                detail = f"n={len(names)} empty={empty}"
            rec(f"lang-dump:{code}", ok, detail)

    return checks, failures


# ---------------------------------------------------------------------------
# Formatting
# ---------------------------------------------------------------------------
def print_table(rows):
    hdr = (
        f"{'STATUS':6s} {'FILE':40s} {'SIZE':9s} "
        f"{'MEAN RGB':19s} {'MAX':11s} {'STDDEV':6s} {'UNIQ':6s} {'NB%':6s} {'CLIP%':6s}"
    )
    print(hdr)
    print("-" * len(hdr))
    for st, s, role, notes in rows:
        name = s["file"]
        if len(name) > 40:
            name = name[:37] + "..."
        mean_s = f"{s['mean_rgb'][0]:5.1f},{s['mean_rgb'][1]:5.1f},{s['mean_rgb'][2]:5.1f}"
        max_s = f"{s['max_rgb'][0]},{s['max_rgb'][1]},{s['max_rgb'][2]}"
        est = "~" if s.get("unique_estimated") else " "
        print(
            f"{st:6s} {name:40s} {str(s['width']) + 'x' + str(s['height']):9s} "
            f"{mean_s:19s} {max_s:11s} {s['stddev']:6.2f} {est}{s['unique_colors']:<5d} "
            f"{s['near_black_pct']:6.1f} {s['clipped_pct']:6.1f}"
        )
        if notes:
            print(f"       -> [{role}] {notes}")


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Pixel-content assertion gate for KinoLens renders (catches near-black / flat / parity regressions)."
    )
    ap.add_argument("paths", nargs="*", help="PNG/PPM files and/or directories to scan")
    ap.add_argument("--expect", help="JSON expectations file (per-image rules, pairwise diffs, parity groups)")
    ap.add_argument("--json", dest="json_out", help="Write full machine-readable JSON stats report")
    ap.add_argument("--verify-report", help="Cross-check ae_verify_report.json (steps/renders/language dumps)")
    ap.add_argument("--pattern", action="append", default=None,
                    help="Glob pattern(s) for directory scans (default: *.png, *.ppm)")
    ap.add_argument("--exclude", action="append", default=None,
                    help="Glob pattern(s) to skip during directory scans")
    ap.add_argument("--ffmpeg", default=None, help="Path to ffmpeg binary")
    ap.add_argument("--min-max", type=float, default=None, help=f"Min peak channel value (default {DEFAULT_MIN_MAX:g})")
    ap.add_argument("--min-stddev", type=float, default=None, help=f"Min spatial stddev (default {DEFAULT_MIN_STDDEV:g})")
    ap.add_argument("--min-unique", type=int, default=None, help=f"Min unique RGB colors (default {DEFAULT_MIN_UNIQUE})")
    ap.add_argument("--max-near-black-pct", type=float, default=None,
                    help=f"Max %% of near-black pixels (default {DEFAULT_MAX_NEAR_BLACK_PCT:g})")
    ap.add_argument("--quiet", action="store_true", help="Only print failures and summary")
    args = ap.parse_args(argv)

    t_start = time.time()
    expectations = load_expectations(Path(args.expect)) if args.expect else {}
    exp_defaults = expectations.get("defaults", {}) if isinstance(expectations.get("defaults", {}), dict) else {}

    patterns = args.pattern if args.pattern else ["*.png", "*.ppm"]
    excludes = list(DEFAULT_NON_RENDER_EXCLUDES)
    if args.exclude:
        excludes.extend(args.exclude)

    base_dir = Path(expectations.get("base_dir", "."))
    if args.expect and not base_dir.is_absolute():
        exp_parent = Path(args.expect).resolve().parent
        cand = (exp_parent / base_dir).resolve()
        base_dir = cand if cand.exists() else exp_parent

    ffmpeg_bin = resolve_ffmpeg(args.ffmpeg)

    # Collect files from positional paths + expectations "images"/"required_files"/"pairs"/"parity_groups"
    input_files = collect_input_files(args.paths, patterns, excludes)
    by_name = {p.name: p for p in input_files}

    def resolve_ref(name):
        if name in by_name:
            return by_name[name]
        p = Path(name)
        if p.is_file():
            return p
        cand = base_dir / name
        if cand.is_file():
            return cand
        return None

    exp_images = expectations.get("images", []) or []
    exp_image_cfg = {}
    ordered_extra = []
    for entry in exp_images:
        if isinstance(entry, str):
            entry = {"file": entry}
        fn = entry.get("file")
        if not fn:
            continue
        exp_image_cfg[fn] = entry
        p = resolve_ref(fn)
        if p is not None:
            ordered_extra.append(p)

    for fn in expectations.get("required_files", []) or []:
        p = resolve_ref(fn)
        if p is not None:
            ordered_extra.append(p)

    pair_specs = list(expectations.get("pairs", []) or [])
    sweep = expectations.get("sweep")
    if isinstance(sweep, dict) and sweep.get("base"):
        base_fn = sweep["base"]
        sweep_min = float(sweep.get("min_mad", 0.5))
        for item in sweep.get("files", []) or []:
            if isinstance(item, str):
                fn, thr, label = item, sweep_min, Path(item).stem
            else:
                fn = item.get("file")
                thr = float(item.get("min_mad", sweep_min))
                label = item.get("name", Path(fn).stem)
            if fn:
                pair_specs.append({"name": f"sweep:{label}", "a": base_fn, "b": fn, "min_mad": thr})
                p = resolve_ref(fn)
                if p is not None:
                    ordered_extra.append(p)
        p = resolve_ref(base_fn)
        if p is not None:
            ordered_extra.append(p)

    parity_groups = list(expectations.get("parity_groups", []) or [])
    for grp in parity_groups:
        for fn in grp.get("files", []) or []:
            p = resolve_ref(fn)
            if p is not None:
                ordered_extra.append(p)

    for pr in pair_specs:
        for key in ("a", "b"):
            fn = pr.get(key)
            if fn:
                p = resolve_ref(fn)
                if p is not None:
                    ordered_extra.append(p)

    all_files = list(input_files)
    seen_paths = {p.resolve() for p in all_files}
    for p in ordered_extra:
        rp = p.resolve()
        if rp not in seen_paths:
            seen_paths.add(rp)
            all_files.append(p)

    if not all_files:
        raise GateError("no input images found (pass PNG/PPM files, a directory, or --expect with images)")

    debug_patterns = exp_defaults.get("debug_patterns", DEFAULT_DEBUG_PATTERNS)
    identity_patterns = exp_defaults.get("identity_patterns", DEFAULT_IDENTITY_PATTERNS)

    global_cfg = {
        "min_max": args.min_max if args.min_max is not None else float(exp_defaults.get("min_max", DEFAULT_MIN_MAX)),
        "min_stddev": args.min_stddev if args.min_stddev is not None else float(exp_defaults.get("min_stddev", DEFAULT_MIN_STDDEV)),
        "min_unique": args.min_unique if args.min_unique is not None else int(exp_defaults.get("min_unique", DEFAULT_MIN_UNIQUE)),
        "min_unique_identity": int(exp_defaults.get("min_unique_identity", DEFAULT_MIN_UNIQUE_IDENTITY)),
        "max_near_black_pct": args.max_near_black_pct if args.max_near_black_pct is not None
        else float(exp_defaults.get("max_near_black_pct", DEFAULT_MAX_NEAR_BLACK_PCT)),
        "min_mean_luma": float(exp_defaults.get("min_mean_luma", 0.0)),
        "force_min_unique": args.min_unique is not None,
    }

    stats_list = []
    raw_cache = {}
    stats_by_name = {}
    table_rows = []
    image_failures = []

    for p in all_files:
        w, h, raw = decode_image_rgb24(p, ffmpeg_bin)
        st = compute_stats(p, w, h, raw)
        st["role"] = classify_role(p.name, exp_image_cfg.get(p.name, {}).get("role"),
                                   debug_patterns, identity_patterns)
        cfg = dict(global_cfg)
        ov = exp_image_cfg.get(p.name, {})
        for k in ("min_max", "min_stddev", "max_near_black_pct", "min_mean_luma"):
            if k in ov and ov[k] is not None:
                cfg[k] = ov[k]
        fails = evaluate_image(st, st["role"], cfg, ov)
        st["ok"] = len(fails) == 0
        st["failures"] = fails
        stats_list.append(st)
        stats_by_name[p.name] = st
        raw_cache[p.name] = (w, h, raw)
        note = "; ".join(fails)
        table_rows.append(("PASS" if st["ok"] else "FAIL", st, st["role"], note))
        for f in fails:
            image_failures.append(f"{p.name}: {f}")

    if not args.quiet:
        print("=== KinoLens Render Pixel Statistics ===")
        print_table(table_rows)
        print()

    # Required files check
    missing_required = []
    for fn in expectations.get("required_files", []) or []:
        if fn not in stats_by_name:
            missing_required.append(fn)

    # Pairwise checks
    pair_results = []
    pair_failures = []

    def get_pair(a_name, b_name):
        sa = stats_by_name.get(a_name)
        sb = stats_by_name.get(b_name)
        if sa is None or sb is None:
            missing = a_name if sa is None else b_name
            return None, None, f"missing image '{missing}'"
        wa, ha, ra = raw_cache[a_name]
        wb, hb, rb = raw_cache[b_name]
        if (wa, ha) != (wb, hb):
            return None, None, f"dimension mismatch {wa}x{ha} vs {wb}x{hb}"
        mad, rmse, maxd = compare_pair(ra, rb)
        return (sa, sb), (mad, rmse, maxd), None

    for pr in pair_specs:
        label = pr.get("name", f"{pr.get('a')} vs {pr.get('b')}")
        a_name, b_name = pr.get("a"), pr.get("b")
        pair, metrics, err = get_pair(a_name, b_name)
        fails = []
        if err:
            fails.append(err)
        else:
            sa, sb = pair
            mad, rmse, maxd = metrics
            rel = mean_rel_diff_pct(sa, sb)
            if "min_mad" in pr and mad < float(pr["min_mad"]):
                fails.append(f"MAD={mad:.3f} < min {float(pr['min_mad']):g} (no visible effect)")
            if "max_mad" in pr and mad > float(pr["max_mad"]):
                fails.append(f"MAD={mad:.3f} > max {float(pr['max_mad']):g}")
            if "mean_rel_tol_pct" in pr and rel > float(pr["mean_rel_tol_pct"]):
                fails.append(f"mean_rel_diff={rel:.2f}% > {float(pr['mean_rel_tol_pct']):g}%")
            pair_results.append({
                "name": label, "a": a_name, "b": b_name, "ok": not fails,
                "mad": round(mad, 4), "rmse": round(rmse, 4), "max_abs_diff": maxd,
                "mean_rel_diff_pct": round(rel, 3),
                "min_mad": pr.get("min_mad"), "max_mad": pr.get("max_mad"),
                "mean_rel_tol_pct": pr.get("mean_rel_tol_pct"),
                "failures": fails,
            })
            for f in fails:
                pair_failures.append(f"{label} ({a_name} vs {b_name}): {f}")
            continue
        pair_results.append({
            "name": label, "a": a_name, "b": b_name, "ok": False, "failures": fails,
        })
        for f in fails:
            pair_failures.append(f"{label} ({a_name} vs {b_name}): {f}")

    # Parity groups (e.g. 8 / 16 / 32-bpc same scene)
    parity_results = []
    for grp in parity_groups:
        gname = grp.get("name", "parity-group")
        tol = float(grp.get("mean_rel_tol_pct", DEFAULT_PARITY_REL_TOL_PCT))
        max_mad = grp.get("max_mad")
        files = grp.get("files", []) or []
        gfails = []
        gmeans = {}
        for fn in files:
            if fn not in stats_by_name:
                gfails.append(f"missing image '{fn}'")
            else:
                gmeans[fn] = stats_by_name[fn]["mean_luma"]
        comparisons = []
        for i in range(len(files)):
            for j in range(i + 1, len(files)):
                fa, fb = files[i], files[j]
                if fa not in stats_by_name or fb not in stats_by_name:
                    continue
                rel = mean_rel_diff_pct(stats_by_name[fa], stats_by_name[fb])
                wa, ha, ra = raw_cache[fa]
                wb, hb, rb = raw_cache[fb]
                mad = compare_pair(ra, rb)[0] if (wa, ha) == (wb, hb) else None
                ok = rel <= tol and (max_mad is None or (mad is not None and mad <= float(max_mad)))
                if rel > tol:
                    gfails.append(f"{fa} vs {fb}: mean_rel_diff={rel:.2f}% > {tol:g}%")
                if max_mad is not None and (mad is None or mad > float(max_mad)):
                    gfails.append(f"{fa} vs {fb}: MAD={mad} > {float(max_mad):g}")
                comparisons.append({
                    "a": fa, "b": fb, "ok": ok,
                    "mean_rel_diff_pct": round(rel, 3),
                    "mad": None if mad is None else round(mad, 4),
                })
        parity_results.append({
            "name": gname, "files": files, "ok": not gfails,
            "mean_rel_tol_pct": tol, "max_mad": max_mad,
            "mean_luma": gmeans, "comparisons": comparisons, "failures": gfails,
        })
        for f in gfails:
            pair_failures.append(f"{gname}: {f}")

    # Host report cross-check
    host_checks, host_failures = [], []
    if args.verify_report:
        host_checks, host_failures = verify_host_report(Path(args.verify_report), set(stats_by_name.keys()))

    for fn in missing_required:
        pair_failures.append(f"required file missing: {fn}")

    if not args.quiet and (pair_results or parity_results or host_checks):
        print("=== Pairwise / Parity / Host-Report Assertions ===")
        for r in pair_results:
            st = "PASS" if r["ok"] else "FAIL"
            if "mad" in r:
                rule = []
                if r.get("min_mad") is not None:
                    rule.append(f"min_mad={r['min_mad']:g}")
                if r.get("max_mad") is not None:
                    rule.append(f"max_mad={r['max_mad']:g}")
                if r.get("mean_rel_tol_pct") is not None:
                    rule.append(f"tol={r['mean_rel_tol_pct']:g}%")
                detail = (
                    f"MAD={r['mad']:.3f} RMSE={r['rmse']:.3f} relMean={r['mean_rel_diff_pct']:.2f}% "
                    f"[{', '.join(rule)}]"
                )
                if not r["ok"]:
                    detail += " -> " + "; ".join(r["failures"])
            else:
                detail = "; ".join(r["failures"])
            print(f"{st:6s} {r['name']}: {r['a']} vs {r['b']} | {detail}")
        for g in parity_results:
            st = "PASS" if g["ok"] else "FAIL"
            luma_s = ", ".join(f"{k}={v:.1f}" for k, v in g["mean_luma"].items())
            print(f"{st:6s} {g['name']} (tol={g['mean_rel_tol_pct']:g}%): {luma_s}")
            for c in g["comparisons"]:
                cst = "PASS" if c["ok"] else "FAIL"
                mad_s = "n/a" if c["mad"] is None else f"{c['mad']:.3f}"
                print(f"       {cst:4s} {c['a']} vs {c['b']}: relMean={c['mean_rel_diff_pct']:.2f}% MAD={mad_s}")
            for f in g["failures"]:
                print(f"       -> {f}")
        for hc in host_checks:
            st = "PASS" if hc["ok"] else "FAIL"
            print(f"{st:6s} host:{hc['name']} | {hc['detail']}")
        print()

    all_failures = image_failures + pair_failures + host_failures
    passed = len(all_failures) == 0

    print("=== Summary ===")
    print(
        f"images={len(stats_list)} failed_images={sum(1 for s in stats_list if not s['ok'])} "
        f"pair_checks={len(pair_results)} parity_groups={len(parity_results)} "
        f"host_checks={len(host_checks)} total_failures={len(all_failures)} "
        f"elapsed={time.time() - t_start:.2f}s -> {'PASS' if passed else 'FAIL'}"
    )
    if not passed:
        print("FAILURES:")
        for f in all_failures:
            print(f"  [FAIL] {f}")

    if args.json_out:
        out_obj = {
            "tool": "scripts/check_render_stats.py",
            "generated_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
            "ffmpeg": ffmpeg_bin,
            "thresholds": global_cfg,
            "expectations": str(Path(args.expect).resolve()) if args.expect else None,
            "passed": passed,
            "exit_code": 0 if passed else 1,
            "images": stats_list,
            "pairs": pair_results,
            "parity_groups": parity_results,
            "host_checks": host_checks,
            "failures": all_failures,
        }
        out_path = Path(args.json_out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(out_obj, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        if not args.quiet:
            print(f"Wrote JSON stats report: {out_path}")

    return 0 if passed else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except GateError as exc:
        print(f"[ERROR] {exc}", file=sys.stderr)
        sys.exit(2)
    except KeyboardInterrupt:
        sys.exit(130)
