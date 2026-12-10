#!/usr/bin/env python3
"""Verify .mhmesh files against sibling .json cooked meshes (counts + remapped verts/indices)."""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONTENT = ROOT / "Content"

SKIP_NAMES = {
    "scene.json",
    "project.json",
    "ui_layer.json",
}


def verify_pair(json_path: Path, mhmesh_path: Path) -> str:
    j = json.loads(json_path.read_text())
    raw = mhmesh_path.read_bytes()
    verts_json = j["vertices"]
    indices_json = j["indices"]
    submeshes_json = j.get("submeshes") or [
        {"indexOffset": 0, "indexCount": len(indices_json), "material": ""}
    ]
    vcount_json = len(verts_json) // 12
    icount_json = len(indices_json)

    if raw[:4] != b"MHMS":
        raise ValueError("bad magic")

    (
        magic,
        vmaj,
        vmin,
        flags,
        vfmt,
        stride,
        vcount,
        itype,
        icount,
        scount,
        voff,
        ioff,
        soff,
        boff,
        r0,
        r1,
        r2,
        r3,
    ) = struct.unpack_from("<IHHIIIIIIIIIIIIIII", raw, 0)

    if (vmaj, vmin, vfmt, stride, itype) != (1, 0, 1, 48, 0):
        raise ValueError(f"unexpected header fields {(vmaj, vmin, vfmt, stride, itype)}")
    if (vcount, icount) != (vcount_json, icount_json):
        raise ValueError(f"count mismatch MHMS({vcount},{icount}) JSON({vcount_json},{icount_json})")
    if (r0, r1, r2, r3, boff) != (0, 0, 0, 0, 0):
        raise ValueError("reserved/bounds should be 0 in v1 writers")
    if scount != len(submeshes_json):
        raise ValueError(f"submesh count mismatch {scount} vs {len(submeshes_json)}")

    def json_to_packed(i: int):
        b = i * 12
        pos = verts_json[b : b + 3]
        uv = verts_json[b + 3 : b + 5]
        normal = verts_json[b + 5 : b + 8]
        tangent = verts_json[b + 8 : b + 11]
        sign = verts_json[b + 11]
        return pos + normal + uv + tangent + [sign]

    for i in (0, vcount - 1) if vcount else ():
        expect = json_to_packed(i)
        got = struct.unpack_from("<12f", raw, voff + i * 48)
        if any(abs(a - b) > 1e-5 for a, b in zip(expect, got)):
            raise ValueError(f"vertex {i} mismatch")

    # Spot-check a mid vertex on large meshes
    if vcount > 2:
        mid = vcount // 2
        expect = json_to_packed(mid)
        got = struct.unpack_from("<12f", raw, voff + mid * 48)
        if any(abs(a - b) > 1e-5 for a, b in zip(expect, got)):
            raise ValueError(f"vertex {mid} mismatch")

    got_idx = struct.unpack_from("<" + "I" * icount, raw, ioff)
    if list(got_idx) != list(indices_json):
        raise ValueError("indices mismatch")

    off = soff
    for sub in submeshes_json:
        name_len = struct.unpack_from("<H", raw, off)[0]
        name = raw[off + 2 : off + 2 + name_len].decode("utf-8")
        io, ic = struct.unpack_from("<II", raw, off + 2 + name_len)
        expect_name = sub.get("material", "") or ""
        expect_io = int(sub.get("indexOffset", 0))
        expect_ic = int(sub.get("indexCount", icount))
        if (name, io, ic) != (expect_name, expect_io, expect_ic):
            raise ValueError(f"submesh mismatch got={(name, io, ic)} expect={(expect_name, expect_io, expect_ic)}")
        off += 2 + name_len + 8

    return f"{vcount} verts, {icount} indices, {scount} submeshes, file={len(raw)} bytes"


def discover_pairs() -> list[tuple[Path, Path]]:
    pairs = []
    for p in sorted(CONTENT.glob("*.json")):
        if p.name in SKIP_NAMES:
            continue
        try:
            data = json.loads(p.read_text())
        except json.JSONDecodeError:
            continue
        if not (isinstance(data, dict) and "vertices" in data and "indices" in data):
            continue
        mh = p.with_suffix(".mhmesh")
        if mh.exists():
            pairs.append((p, mh))
    return pairs


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("inputs", nargs="*", type=Path, help="JSON or .mhmesh paths (default: all Content pairs)")
    args = ap.parse_args()

    if args.inputs:
        pairs = []
        for p in args.inputs:
            p = p if p.exists() else CONTENT / p.name
            if p.suffix == ".json":
                pairs.append((p, p.with_suffix(".mhmesh")))
            elif p.suffix == ".mhmesh":
                pairs.append((p.with_suffix(".json"), p))
            else:
                print(f"skip unknown {p}", file=sys.stderr)
                return 1
    else:
        pairs = discover_pairs()

    if not pairs:
        print("no pairs to verify", file=sys.stderr)
        return 1

    failed = 0
    for jp, mp in pairs:
        name = mp.name
        try:
            detail = verify_pair(jp, mp)
            print(f"OK {name}: {detail}")
        except Exception as ex:
            print(f"FAIL {name}: {ex}", file=sys.stderr)
            failed += 1
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
