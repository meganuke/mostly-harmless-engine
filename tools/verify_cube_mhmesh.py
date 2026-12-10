#!/usr/bin/env python3
"""Verify Content/cube.mhmesh against Content/cube.json (wrapper)."""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_mhmesh import verify_pair  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    detail = verify_pair(ROOT / "Content" / "cube.json", ROOT / "Content" / "cube.mhmesh")
    print(f"verify_cube_mhmesh OK: {detail}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
