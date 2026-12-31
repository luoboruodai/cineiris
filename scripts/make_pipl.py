#!/usr/bin/env python3
"""Generate and verify the KinoLens (电影光学镜头) After Effects PiPL binary resource.

Parses ALI_NAME ("KinoLens 电影光学镜头"), ALI_CATEGORY ("KinoLens"),
ALI_ENTRY ("EffectMain"), ALI_MATCH ("KinoLens_CinemaLens"), ALI_VERSION
(0x00100601), ALI_FLAGS, and ALI_FLAGS2 from src/ae/ali_iris_identity.h (the
macro prefix and filename are intentionally retained for the AE bridge), encodes
ALI_NAME as UTF-8 (preserving Chinese characters) and CATEGORY/ENTRY/MATCH as
ASCII, builds the exact 8BIM PiPL byte stream, and optionally verifies
byte-for-byte parity against the Rez-compiled .rsrc resource fork.
"""

import argparse
import ast
import os
import re
import struct
import sys
from pathlib import Path


# Known After Effects PF_OutFlag_* and PF_OutFlag2_* bit values from AE_Effect.h.
AE_FLAG_VALUES = {
    # PF_OutFlags (eGLO)
    "PF_OutFlag_NONE": 0,
    "PF_OutFlag_KEEP_RESOURCE_OPEN": 1 << 0,
    "PF_OutFlag_WIDE_TIME_INPUT": 1 << 1,
    "PF_OutFlag_NON_PARAM_VARY": 1 << 2,
    "PF_OutFlag_RESERVED6": 1 << 3,
    "PF_OutFlag_SEQUENCE_DATA_NEEDS_FLATTENING": 1 << 4,
    "PF_OutFlag_I_DO_DIALOG": 1 << 5,
    "PF_OutFlag_USE_OUTPUT_EXTENT": 1 << 6,
    "PF_OutFlag_SEND_DO_DIALOG": 1 << 7,
    "PF_OutFlag_DISPLAY_ERROR_MESSAGE": 1 << 8,
    "PF_OutFlag_I_EXPAND_BUFFER": 1 << 9,
    "PF_OutFlag_PIX_INDEPENDENT": 1 << 10,
    "PF_OutFlag_I_WRITE_INPUT_BUFFER": 1 << 11,
    "PF_OutFlag_I_SHRINK_BUFFER": 1 << 12,
    "PF_OutFlag_WORKS_IN_PLACE": 1 << 13,
    "PF_OutFlag_RESERVED8": 1 << 14,
    "PF_OutFlag_CUSTOM_UI": 1 << 15,
    "PF_OutFlag_RESERVED7": 1 << 16,
    "PF_OutFlag_REFRESH_UI": 1 << 17,
    "PF_OutFlag_NOP_RENDER": 1 << 18,
    "PF_OutFlag_I_USE_SHUTTER_ANGLE": 1 << 19,
    "PF_OutFlag_I_USE_AUDIO": 1 << 20,
    "PF_OutFlag_I_AM_OBSOLETE": 1 << 21,
    "PF_OutFlag_FORCE_RERENDER": 1 << 22,
    "PF_OutFlag_PiPL_OVERRIDES_OUTDATA_OUTFLAGS": 1 << 23,
    "PF_OutFlag_I_HAVE_EXTERNAL_DEPENDENCIES": 1 << 24,
    "PF_OutFlag_DEEP_COLOR_AWARE": 1 << 25,
    "PF_OutFlag_SEND_UPDATE_PARAMS_UI": 1 << 26,
    "PF_OutFlag_AUDIO_FLOAT_ONLY": 1 << 27,
    "PF_OutFlag_AUDIO_IIR": 1 << 28,
    "PF_OutFlag_I_SYNTHESIZE_AUDIO": 1 << 29,
    "PF_OutFlag_AUDIO_EFFECT_TOO": 1 << 30,
    "PF_OutFlag_AUDIO_EFFECT_ONLY": 1 << 31,
    # PF_OutFlags2 (eGL2)
    "PF_OutFlag2_NONE": 0,
    "PF_OutFlag2_SUPPORTS_QUERY_DYNAMIC_FLAGS": 1 << 0,
    "PF_OutFlag2_I_USE_3D_CAMERA": 1 << 1,
    "PF_OutFlag2_I_USE_3D_LIGHTS": 1 << 2,
    "PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG": 1 << 3,
    "PF_OutFlag2_I_AM_THREADSAFE": 1 << 4,
    "PF_OutFlag2_CAN_COMBINE_WITH_DESTINATION": 1 << 5,
    "PF_OutFlag2_DOESNT_NEED_EMPTY_PIXELS": 1 << 6,
    "PF_OutFlag2_REVEALS_ZERO_ALPHA": 1 << 7,
    "PF_OutFlag2_PRESERVES_FULLY_OPAQUE_PIXELS": 1 << 8,
    "PF_OutFlag2_SUPPORTS_SMART_RENDER": 1 << 10,
    "PF_OutFlag2_RESERVED9": 1 << 11,
    "PF_OutFlag2_FLOAT_COLOR_AWARE": 1 << 12,
    "PF_OutFlag2_I_USE_COLORSPACE_ENUMERATION": 1 << 13,
    "PF_OutFlag2_I_AM_DEPRECATED": 1 << 14,
    "PF_OutFlag2_PPRO_DO_NOT_CLONE_SEQUENCE_DATA_FOR_RENDER": 1 << 15,
    "PF_OutFlag2_RESERVED10": 1 << 16,
    "PF_OutFlag2_AUTOMATIC_WIDE_TIME_INPUT": 1 << 17,
    "PF_OutFlag2_I_USE_TIMECODE": 1 << 18,
    "PF_OutFlag2_DEPENDS_ON_UNREFERENCED_MASKS": 1 << 19,
    "PF_OutFlag2_OUTPUT_IS_WATERMARKED": 1 << 20,
}

_BIN_OPS = {
    ast.BitOr: lambda a, b: a | b,
    ast.BitAnd: lambda a, b: a & b,
    ast.BitXor: lambda a, b: a ^ b,
    ast.LShift: lambda a, b: a << b,
    ast.RShift: lambda a, b: a >> b,
    ast.Add: lambda a, b: a + b,
    ast.Sub: lambda a, b: a - b,
    ast.Mult: lambda a, b: a * b,
}

_UNARY_OPS = {
    ast.UAdd: lambda a: +a,
    ast.USub: lambda a: -a,
    ast.Invert: lambda a: ~a,
}


def _strip_c_comments(text: str) -> str:
    """Remove // and /* */ comments while preserving quoted string literals."""
    pattern = re.compile(
        r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/',
        re.DOTALL,
    )

    def repl(match: re.Match) -> str:
        token = match.group(0)
        if token.startswith("//") or token.startswith("/*"):
            return " "
        return token

    return pattern.sub(repl, text)


def _eval_ast(node: ast.AST, symbols: dict) -> int:
    if isinstance(node, ast.Expression):
        return _eval_ast(node.body, symbols)
    if isinstance(node, ast.Constant) and isinstance(node.value, int):
        return int(node.value)
    if isinstance(node, ast.Name):
        if node.id in symbols:
            return int(symbols[node.id])
        raise ValueError(f"Unknown symbolic constant '{node.id}' in PiPL expression")
    if isinstance(node, ast.UnaryOp) and type(node.op) in _UNARY_OPS:
        return _UNARY_OPS[type(node.op)](_eval_ast(node.operand, symbols))
    if isinstance(node, ast.BinOp) and type(node.op) in _BIN_OPS:
        return _BIN_OPS[type(node.op)](_eval_ast(node.left, symbols), _eval_ast(node.right, symbols))
    raise ValueError(f"Unsupported expression syntax: {ast.dump(node)}")


def eval_c_int_expr(expr: str, extra_symbols: dict = None) -> int:
    """Safely evaluate a C integer/bitwise expression (hex, shifts, ORs, AE flag names)."""
    cleaned = expr.strip()
    # Strip C integer suffixes such as 1L, 1UL, 0x06000000u.
    cleaned = re.sub(r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", cleaned)
    symbols = dict(AE_FLAG_VALUES)
    if extra_symbols:
        symbols.update(extra_symbols)
    try:
        tree = ast.parse(cleaned, mode="eval")
    except SyntaxError as exc:
        raise ValueError(f"Invalid C integer expression '{expr}': {exc}") from exc
    return _eval_ast(tree, symbols) & 0xFFFFFFFF


def _decode_c_string(literal_body: str) -> str:
    """Decode standard C escape sequences while leaving raw UTF-8 characters intact."""
    simple = {
        "n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "'": "'",
        "a": "\a", "b": "\b", "f": "\f", "v": "\v",
    }
    out = []
    i = 0
    n = len(literal_body)
    while i < n:
        ch = literal_body[i]
        if ch != "\\" or i + 1 >= n:
            out.append(ch)
            i += 1
            continue
        nxt = literal_body[i + 1]
        if nxt in simple:
            out.append(simple[nxt])
            i += 2
        elif nxt == "x":
            j = i + 2
            while j < n and literal_body[j] in "0123456789abcdefABCDEF":
                j += 1
            if j == i + 2:
                out.append("x")
                i += 2
            else:
                out.append(chr(int(literal_body[i + 2:j], 16)))
                i = j
        elif nxt == "u" and i + 6 <= n:
            out.append(chr(int(literal_body[i + 2:i + 6], 16)))
            i += 6
        elif nxt == "U" and i + 10 <= n:
            out.append(chr(int(literal_body[i + 2:i + 10], 16)))
            i += 10
        elif nxt in "01234567":
            j = i + 1
            while j < min(i + 4, n) and literal_body[j] in "01234567":
                j += 1
            out.append(chr(int(literal_body[i + 1:j], 8)))
            i = j
        else:
            out.append(nxt)
            i += 2
    return "".join(out)


def identity(path: Path):
    """Parse ALI_* macros from ali_iris_identity.h.

    Returns (strings, numbers) where strings values are bytes (NAME in UTF-8,
    CATEGORY/ENTRY/MATCH in ASCII) and numbers values are 32-bit unsigned ints.
    """
    raw_text = path.read_text(encoding="utf-8")
    text = _strip_c_comments(raw_text)

    str_encodings = {
        "NAME": "utf-8",
        "CATEGORY": "ascii",
        "ENTRY": "ascii",
        "MATCH": "ascii",
    }
    strings = {}
    for key, encoding in str_encodings.items():
        m = re.search(rf'^\s*#\s*define\s+ALI_{key}\s+"((?:\\.|[^"\\])*)"', text, re.M)
        if not m:
            raise ValueError(f"Missing #define ALI_{key} \"...\" in {path}")
        value = _decode_c_string(m.group(1))
        encoded = value.encode(encoding)
        if len(encoded) > 255:
            raise ValueError(f"ALI_{key} exceeds 255-byte Pascal string limit ({len(encoded)} bytes)")
        strings[key] = encoded

    numbers = {}
    # First collect all simple numeric ALI_* defines so expressions can reference each other.
    raw_defines = {}
    for m in re.finditer(r"^\s*#\s*define\s+(ALI_[A-Z0-9_]+)\s+([^\n]+)", text, re.M):
        raw_defines[m.group(1)] = m.group(2).strip()

    extra_symbols = {}
    for key in ("VERSION", "FLAGS", "FLAGS2"):
        macro = f"ALI_{key}"
        if macro not in raw_defines:
            raise ValueError(f"Missing #define {macro} in {path}")
        numbers[key] = eval_c_int_expr(raw_defines[macro], extra_symbols)
        extra_symbols[macro] = numbers[key]

    return strings, numbers


def atom(key: bytes, data: bytes, declared: int = None) -> bytes:
    length = len(data) if declared is None else declared
    return b"8BIM" + key + struct.pack(">II", 0, length) + data


def number(key: bytes, value: int) -> bytes:
    return atom(key, struct.pack(">I", value & 0xFFFFFFFF))


def pstring_atom(key: bytes, text: bytes) -> bytes:
    if len(text) > 255:
        raise ValueError(f"Pascal string for {key!r} exceeds 255 bytes ({len(text)})")
    out = atom(key, bytes([len(text)]) + text)
    return out + b"\0" * (-len(out) % 4)


def read_sdk_versions(sdk_headers: Path):
    versions_h = sdk_headers / "AE_EffectVers.h"
    versions = versions_h.read_text(encoding="utf-8", errors="replace")
    major_m = re.search(r"^\s*#\s*define\s+PF_PLUG_IN_VERSION\s+(\d+)", versions, re.M)
    minor_m = re.search(r"^\s*#\s*define\s+PF_PLUG_IN_SUBVERS\s+(\d+)", versions, re.M)
    if not major_m or not minor_m:
        raise ValueError(f"Could not parse PF_PLUG_IN_VERSION/SUBVERS from {versions_h}")
    return int(major_m.group(1)), int(minor_m.group(1))


def build(strings: dict, numbers: dict, sdk_headers: Path) -> bytes:
    major, minor = read_sdk_versions(sdk_headers)
    out = struct.pack(">ii", 0, 12)
    out += number(b"kind", 0x65464B54)  # 'eFKT'
    out += pstring_atom(b"name", strings["NAME"])
    out += pstring_atom(b"catg", strings["CATEGORY"])
    out += pstring_atom(b"ma64", strings["ENTRY"])
    out += atom(b"ePVR", struct.pack(">HH", 2, 0))
    out += atom(b"eSVR", struct.pack(">HH", major, minor))
    out += number(b"eVER", numbers["VERSION"])
    out += atom(b"eINF", struct.pack(">H", 0) + b"\0\0", declared=2)
    out += number(b"eGLO", numbers["FLAGS"])
    out += number(b"eGL2", numbers["FLAGS2"])
    out += pstring_atom(b"eMNA", strings["MATCH"])
    out += number(b"aeFL", 0)
    return out


def extract_pipl_from_rsrc(raw: bytes, res_type: bytes = b"PiPL", res_id: int = 16000) -> bytes:
    """Extract the PiPL (16000) payload from a Mac resource fork (.rsrc data fork)."""
    if len(raw) < 16:
        raise ValueError(f"Resource fork too small ({len(raw)} bytes)")
    data_offset, map_offset, data_length, map_length = struct.unpack(">IIII", raw[:16])

    # Try walking the resource map to locate 'PiPL' (16000) precisely.
    try:
        if map_offset + 28 <= len(raw) and map_length >= 28:
            type_list_off, _name_list_off = struct.unpack(">HH", raw[map_offset + 24:map_offset + 28])
            type_list_pos = map_offset + type_list_off
            num_types = struct.unpack(">H", raw[type_list_pos:type_list_pos + 2])[0] + 1
            for i in range(num_types):
                entry_pos = type_list_pos + 2 + i * 8
                rtype, rcount_m1, ref_list_off = struct.unpack(">4sHH", raw[entry_pos:entry_pos + 8])
                if rtype != res_type:
                    continue
                ref_list_pos = type_list_pos + ref_list_off
                for j in range(rcount_m1 + 1):
                    ref_pos = ref_list_pos + j * 12
                    rid = struct.unpack(">h", raw[ref_pos:ref_pos + 2])[0]
                    if rid != res_id:
                        continue
                    data_off24 = int.from_bytes(raw[ref_pos + 5:ref_pos + 8], "big")
                    payload_pos = data_offset + data_off24
                    length = struct.unpack(">I", raw[payload_pos:payload_pos + 4])[0]
                    return raw[payload_pos + 4:payload_pos + 4 + length]
    except (struct.error, IndexError):
        pass

    # Fallback: single-resource data area (first resource block at data_offset).
    if data_offset + 4 > len(raw):
        raise ValueError("Invalid resource fork data offset")
    length = struct.unpack(">I", raw[data_offset:data_offset + 4])[0]
    payload = raw[data_offset + 4:data_offset + 4 + length]
    if len(payload) != length:
        raise ValueError(f"Truncated resource payload: expected {length} bytes, got {len(payload)}")
    return payload


def parse_pipl(data: bytes) -> dict:
    """Parse an 8BIM PiPL byte stream into a dictionary of decoded properties."""
    if len(data) < 8:
        raise ValueError(f"PiPL too short ({len(data)} bytes)")
    version, count = struct.unpack(">ii", data[:8])
    result = {
        "pipl_version": version,
        "pipl_count": count,
        "byte_length": len(data),
        "atoms": {},
    }
    pos = 8
    pstring_keys = {b"name", b"catg", b"ma64", b"eMNA", b"win ", b"ma32"}
    while pos + 16 <= len(data):
        vendor = data[pos:pos + 4]
        key = data[pos + 4:pos + 8]
        _res_id, length = struct.unpack(">II", data[pos + 8:pos + 16])
        payload_start = pos + 16
        if key in pstring_keys:
            str_len = data[payload_start]
            raw_str = data[payload_start + 1:payload_start + 1 + str_len]
            atom_total = 16 + 1 + str_len
            padded_total = atom_total + (-atom_total % 4)
            result["atoms"][key.decode("ascii")] = raw_str
            pos += padded_total
        elif key == b"eINF":
            result["atoms"][key.decode("ascii")] = struct.unpack(">H", data[payload_start:payload_start + 2])[0]
            pos += 16 + 4  # 2-byte value + 2-byte align long padding
        elif length == 4 and key in (b"ePVR", b"eSVR"):
            val = struct.unpack(">HH", data[payload_start:payload_start + 4])
            result["atoms"][key.decode("ascii")] = val
            pos += 16 + 4
        elif length == 4:
            val = struct.unpack(">I", data[payload_start:payload_start + 4])[0]
            result["atoms"][key.decode("ascii")] = val
            pos += 16 + 4
        else:
            result["atoms"][key.decode("ascii", errors="replace")] = data[payload_start:payload_start + length]
            atom_total = 16 + length
            pos += atom_total + (-atom_total % 4)

    atoms = result["atoms"]
    if "name" in atoms and isinstance(atoms["name"], bytes):
        result["name"] = atoms["name"].decode("utf-8")
    if "catg" in atoms and isinstance(atoms["catg"], bytes):
        result["category"] = atoms["catg"].decode("ascii")
    if "ma64" in atoms and isinstance(atoms["ma64"], bytes):
        result["entry64"] = atoms["ma64"].decode("ascii")
    if "eMNA" in atoms and isinstance(atoms["eMNA"], bytes):
        result["match_name"] = atoms["eMNA"].decode("ascii")
    if "kind" in atoms and isinstance(atoms["kind"], int):
        result["kind"] = atoms["kind"].to_bytes(4, "big").decode("ascii", errors="replace")
    if "eGLO" in atoms:
        result["flags"] = atoms["eGLO"]
    if "eGL2" in atoms:
        result["flags2"] = atoms["eGL2"]
    if "eVER" in atoms:
        result["version"] = atoms["eVER"]
    if "eSVR" in atoms:
        result["sdk_version"] = atoms["eSVR"]
    return result


def verify_rsrc(path: Path, expected: bytes) -> int:
    raw = path.read_bytes()
    actual = extract_pipl_from_rsrc(raw)
    if actual != expected:
        # Locate first differing byte to make debugging immediate.
        diff_at = next((i for i, (a, b) in enumerate(zip(actual, expected)) if a != b), min(len(actual), len(expected)))
        raise ValueError(
            f"PiPL mismatch at byte offset {diff_at}: "
            f"generated {len(expected)} bytes, Rez payload {len(actual)} bytes"
        )
    return len(actual)


def default_identity_header(repo_root: Path) -> Path:
    env_override = (os.environ.get("KINOLENS_IDENTITY_HEADER") or os.environ.get("CINEIRIS_IDENTITY_HEADER")
                    or os.environ.get("ALI_IDENTITY_HEADER"))
    if env_override:
        return Path(env_override)
    branded = repo_root / "src" / "ae" / "kinolens_identity.h"
    if branded.is_file():
        return branded
    return repo_root / "src" / "ae" / "ali_iris_identity.h"


def main() -> int:
    script_dir = Path(__file__).resolve().parent
    default_identity = default_identity_header(script_dir.parent)
    parser = argparse.ArgumentParser(description="Generate and verify the KinoLens AE PiPL resource from the identity header")
    parser.add_argument("--identity", type=Path, default=default_identity,
                        help="Path to identity header (default: src/ae/ali_iris_identity.h or $KINOLENS_IDENTITY_HEADER)")
    parser.add_argument("--sdk-headers", type=Path, required=True, help="Path to AE SDK Headers directory")
    parser.add_argument("--out", type=Path, required=True, help="Output .pipl binary path")
    parser.add_argument("--verify-rsrc", type=Path, help="Optional Rez .rsrc file to verify byte-for-byte")
    args = parser.parse_args()

    strings, numbers = identity(args.identity)
    data = build(strings, numbers, args.sdk_headers)
    name_str = strings["NAME"].decode("utf-8")
    category_str = strings["CATEGORY"].decode("ascii")
    match_str = strings["MATCH"].decode("ascii")
    print(
        f"Identity: name={name_str!r} ({len(strings['NAME'])} UTF-8 bytes) "
        f"category={category_str!r} match={match_str!r} "
        f"version=0x{numbers['VERSION']:08X} "
        f"flags=0x{numbers['FLAGS']:08X} flags2=0x{numbers['FLAGS2']:08X}"
    )

    if args.verify_rsrc:
        matched = verify_rsrc(args.verify_rsrc, data)
        print(f"PiPL matches Rez payload byte-for-byte ({matched} bytes)")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(data)
    print(f"Wrote {args.out} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
