#!/usr/bin/env python3
"""Rebuild data/borders/neighbors.txt via the C++ tool (preferred).

Touch rule (also embedded in neighbors.txt):
  Sample every ring edge into square lon/lat cells of 0.001 degrees
  (~111 m at the equator). Two entities are land neighbors if they
  co-occupy at least 2 cells. That cell size is the tolerance when
  source vertices do not match exactly across gbOpen single-country
  files. Water gaps wider than ~cell size do not match.

Usage (from repo root, after building src/borders):

  cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release \\
    -DGSG_BORDERS_DATA_DIR=$PWD/data/borders
  cmake --build build/borders --target gsg_borders_build_neighbors --parallel
  ./build/borders/gsg_borders_build_neighbors \\
    data/borders/manifest.gsgbm data/borders/neighbors.txt
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument(
        "--tool",
        type=Path,
        default=Path("build/borders/gsg_borders_build_neighbors"),
    )
    ap.add_argument("--manifest", type=Path, default=Path("data/borders/manifest.gsgbm"))
    ap.add_argument("--out", type=Path, default=Path("data/borders/neighbors.txt"))
    args = ap.parse_args()
    if not args.tool.exists():
        print(
            f"missing {args.tool}; build target gsg_borders_build_neighbors first",
            file=sys.stderr,
        )
        return 1
    subprocess.check_call([str(args.tool), str(args.manifest), str(args.out)])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
