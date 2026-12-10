#!/usr/bin/env python3
"""Regenerate Content/cube.mhmesh from Content/cube.json (wrapper)."""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from json_mesh_to_mhmesh import convert_one  # noqa: E402


def main() -> int:
    json_path = ROOT / "Content" / "cube.json"
    out_path = ROOT / "Content" / "cube.mhmesh"
    size, vc, ic, sc = convert_one(json_path, out_path)
    assert vc == 24 and ic == 36 and sc == 1
    print(f"Wrote {out_path.relative_to(ROOT)} ({size} bytes, {vc} verts, {ic} indices, {sc} submeshes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
