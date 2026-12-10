#!/usr/bin/env python3
"""Convert cooked JSON mesh(es) to MHMS v1 .mhmesh.

Packed12F32 on-disk order: pos3, normal3, uv2, tangent3, bitangentSign
(JSON cook order is pos, uv, normal, tangent, sign — remapped here.)
See docs/mesh-format.md.

Usage:
  tools/json_mesh_to_mhmesh.py                     # all Content/*.json meshes
  tools/json_mesh_to_mhmesh.py Content/cube.json
  tools/json_mesh_to_mhmesh.py Content/cube.json -o Content/cube.mhmesh
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONTENT = ROOT / "Content"

MAGIC = b"MHMS"
HEADER_BYTES = 68

# Non-mesh JSON under Content/
SKIP_NAMES = {
    "scene.json",
    "project.json",
    "ui_layer.json",
}


def convert_one(json_path: Path, out_path: Path | None = None) -> tuple[int, int, int, int]:
    data = json.loads(json_path.read_text())
    if "vertices" not in data or "indices" not in data:
        raise ValueError(f"{json_path}: not a cooked mesh JSON (missing vertices/indices)")

    verts_json = data["vertices"]
    indices = data["indices"]
    submeshes = data.get("submeshes") or [
        {"indexOffset": 0, "indexCount": len(indices), "material": ""}
    ]

    if len(verts_json) % 12 != 0:
        raise ValueError(f"{json_path}: vertices length not multiple of 12")

    vertex_count = len(verts_json) // 12
    index_count = len(indices)
    submesh_count = len(submeshes)

    packed: list[float] = []
    for i in range(vertex_count):
        b = i * 12
        pos = verts_json[b : b + 3]
        uv = verts_json[b + 3 : b + 5]
        normal = verts_json[b + 5 : b + 8]
        tangent = verts_json[b + 8 : b + 11]
        sign = verts_json[b + 11]
        packed.extend(pos)
        packed.extend(normal)
        packed.extend(uv)
        packed.extend(tangent)
        packed.append(sign)

    verts_blob = struct.pack("<" + "f" * len(packed), *packed)
    indices_blob = struct.pack("<" + "I" * index_count, *indices)

    verts_offset = HEADER_BYTES
    indices_offset = verts_offset + len(verts_blob)
    submeshes_offset = indices_offset + len(indices_blob)

    sub_blob = bytearray()
    for sub in submeshes:
        name = sub.get("material", "") or ""
        name_b = name.encode("utf-8")
        if len(name_b) > 0xFFFF:
            raise ValueError(f"{json_path}: material name too long")
        sub_blob += struct.pack("<H", len(name_b))
        sub_blob += name_b
        sub_blob += struct.pack(
            "<II",
            int(sub.get("indexOffset", 0)),
            int(sub.get("indexCount", index_count)),
        )

    header = struct.pack(
        "<IHHIIIIIIIIIIIIIII",
        int.from_bytes(MAGIC, "little"),
        1,  # versionMajor
        0,  # versionMinor
        0,  # flags
        1,  # vertexFormat Packed12F32
        48,  # stride
        vertex_count,
        0,  # indexType u32
        index_count,
        submesh_count,
        verts_offset,
        indices_offset,
        submeshes_offset,
        0,  # boundsOffset
        0,
        0,
        0,
        0,  # reserved[4]
    )
    assert len(header) == HEADER_BYTES, len(header)

    if out_path is None:
        out_path = json_path.with_suffix(".mhmesh")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(header + verts_blob + indices_blob + bytes(sub_blob))
    return len(out_path.read_bytes()), vertex_count, index_count, submesh_count


def discover_content_meshes() -> list[Path]:
    found: list[Path] = []
    for p in sorted(CONTENT.glob("*.json")):
        if p.name in SKIP_NAMES:
            continue
        try:
            data = json.loads(p.read_text())
        except json.JSONDecodeError:
            continue
        if isinstance(data, dict) and "vertices" in data and "indices" in data:
            found.append(p)
    return found


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "inputs",
        nargs="*",
        type=Path,
        help="JSON mesh path(s). Default: all cooked meshes under Content/",
    )
    ap.add_argument("-o", "--output", type=Path, help="Output .mhmesh (only with a single input)")
    args = ap.parse_args()

    inputs = list(args.inputs) if args.inputs else discover_content_meshes()
    if not inputs:
        print("no mesh JSON inputs found", file=sys.stderr)
        return 1
    if args.output is not None and len(inputs) != 1:
        print("-o requires exactly one input", file=sys.stderr)
        return 1

    for jp in inputs:
        jp = jp if jp.is_absolute() else (ROOT / jp if not jp.exists() else jp)
        if not jp.exists():
            # try relative to Content
            alt = CONTENT / jp.name
            if alt.exists():
                jp = alt
            else:
                print(f"missing {jp}", file=sys.stderr)
                return 1
        out = args.output
        if out is not None and not out.is_absolute():
            out = ROOT / out
        try:
            size, vc, ic, sc = convert_one(jp, out)
        except Exception as ex:
            print(f"FAIL {jp}: {ex}", file=sys.stderr)
            return 1
        dest = out if out is not None else jp.with_suffix(".mhmesh")
        try:
            rel = dest.relative_to(ROOT)
        except ValueError:
            rel = dest
        print(f"Wrote {rel} ({size} bytes, {vc} verts, {ic} indices, {sc} submeshes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
