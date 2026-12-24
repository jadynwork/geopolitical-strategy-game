#!/usr/bin/env python3
"""Build data/world/roster/sea_grid.txt: where ships can sail and land.

Inputs (all already in the repo): the border packs, observed/region_members.csv,
region_geo.csv, region_towns.csv and sea_lanes.csv.

The coasts are drawn on a FINE_DEG grid and the ocean is flooded from every
point of sea_lanes.csv, so lakes and the Caspian stay land. A region whose
outline touches the ocean gets a port: the spot at sea nearest its biggest
town. Ships sail on a coarser grid of COARSE_DEG cells that are mostly water,
opened up where a lane or the way out of a port needs a narrower passage.

Records:
    grid,<rows>,<columns>     from the north pole and 180 W; the cells are square
    row,<index>,<runs>        lengths of land, water, land, ... from the west
    port,<region>,<lat>,<lon>

    python3 data/world/roster/tools/build_sea_grid.py
"""
from __future__ import annotations

import csv
import math
import struct
import sys
from collections import defaultdict, deque
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROSTER = TOOLS.parent
DATA = ROSTER.parents[1]
sys.path.insert(0, str(TOOLS))
import build_roster as br  # noqa: E402

FINE_DEG = 0.05
COARSE_DEG = 0.2
STEP = round(COARSE_DEG / FINE_DEG)
W, H = round(360 / FINE_DEG), round(180 / FINE_DEG)
CW, CH = W // STEP, H // STEP
WATER_SHARE = 0.5


def cell(lat: float, lon: float) -> int:
    x = math.floor((lon + 180.0) / FINE_DEG) % W
    y = min(H - 1, max(0, math.floor((90.0 - lat) / FINE_DEG)))
    return y * W + x


def center(c: int) -> tuple[float, float]:
    return 90.0 - (c // W + 0.5) * FINE_DEG, (c % W + 0.5) * FINE_DEG - 180.0


def line_cells(lat0: float, lon0: float, lat1: float, lon1: float):
    """Cells under a line, each sharing a side with the one before."""
    dlon = (lon1 - lon0 + 540.0) % 360.0 - 180.0
    n = max(1, math.ceil(max(abs(lat1 - lat0), abs(dlon)) / (FINE_DEG * 0.2)))
    last = None
    for i in range(n + 1):
        c = cell(lat0 + (lat1 - lat0) * i / n, lon0 + dlon * i / n)
        if c == last:
            continue
        if last is not None and c // W != last // W and c % W != last % W:
            yield last // W * W + c % W
        yield c
        last = c


def read_outlines(borders: Path) -> dict[str, set[int]]:
    """ADM1 id -> cells of its outline, overrides applied like the C++ loader."""
    packs, overrides = [], []
    for line in (borders / "manifest.gsgbm").read_text(encoding="utf-8").splitlines():
        if line.startswith("pack "):
            packs.append(borders / line.split(None, 1)[1].strip())
        elif line.startswith("override "):
            overrides.append(borders / line.split(None, 1)[1].strip())
    cells: dict[str, set[int]] = {}
    done: set[str] = set()
    for path in overrides:
        for iso, units in read_pack(path).items():
            done.add(iso)
            cells.update(units)
    for path in packs:
        for iso, units in read_pack(path).items():
            if iso not in done:
                for rid, cs in units.items():
                    cells.setdefault(rid, set()).update(cs)
    return cells


def read_pack(pack: Path) -> dict[str, dict[str, set[int]]]:
    print(f"reading {pack.name}", flush=True)
    buf = pack.read_bytes()
    pos = 8
    countries, _regions, string_bytes = struct.unpack_from("<III", buf, pos)
    pos += 12
    table = buf[pos : pos + string_bytes]
    pos += string_bytes
    scale = 1.0 / br.COORD_SCALE
    # Shorter steps than half a cell can't jump over one.
    near = int(FINE_DEG * 0.5 * br.COORD_SCALE)
    out: dict[str, dict[str, set[int]]] = defaultdict(dict)
    uv, zz = br._uvarint, br._zigzag

    def ring(p: int, sink: set[int] | None) -> int:
        count = br._u32(buf, p)
        p += 4
        lon, lat = struct.unpack_from("<ii", buf, p)
        p += 8
        at_lon, at_lat = lon, lat
        if sink is not None:
            sink.add(cell(lat * scale, lon * scale))
        for i in range(1, count):
            d, p = uv(buf, p)
            lon += zz(d)
            d, p = uv(buf, p)
            lat += zz(d)
            if sink is None:
                continue
            if i < count - 1 and abs(lon - at_lon) < near and abs(lat - at_lat) < near:
                continue
            sink.update(line_cells(at_lat * scale, at_lon * scale, lat * scale, lon * scale))
            at_lon, at_lat = lon, lat
        return p

    for _ in range(countries):
        iso = buf[pos : pos + 3].decode("ascii")
        pos += 7
        rings = br._u32(buf, pos)
        units = br._u32(buf, pos + 4)
        pos += 8
        for _r in range(rings):
            pos = ring(pos, None)
        for _a in range(units):
            rid = br._string_at(table, br._u32(buf, pos))
            pos += 8
            rings = br._u32(buf, pos)
            pos += 4
            sink = out[iso].setdefault(rid, set())
            for _r in range(rings):
                pos = ring(pos, sink)
    return out


def sides(c: int, w: int, h: int):
    x, y = c % w, c // w
    yield y * w + (x + 1) % w
    yield y * w + (x - 1) % w
    if y > 0:
        yield c - w
    if y < h - 1:
        yield c + w


def main() -> None:
    outlines = read_outlines(DATA / "borders")
    members: dict[str, list[str]] = defaultdict(list)
    with (ROSTER / "observed" / "region_members.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(line for line in f if not line.startswith("#")):
            members[r["region_id"]].append(r["adm1_id"])
    geo: dict[str, tuple[float, float]] = {}
    with (ROSTER / "region_geo.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(line for line in f if not line.startswith("#")):
            geo[r["region_id"]] = (float(r["lat"]), float(r["lon"]))
    towns: dict[str, tuple[float, float]] = {}
    with (ROSTER / "region_towns.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(line for line in f if not line.startswith("#")):
            towns.setdefault(r["region_id"], (float(r["lat"]), float(r["lon"])))

    # 0 unknown, 1 coast or border, 2 ocean.
    fine = bytearray(W * H)
    for cs in outlines.values():
        for c in cs:
            fine[c] = 1

    points: dict[str, tuple[float, float]] = {}
    lanes: list[list[tuple[float, float]]] = []
    for line in (ROSTER / "sea_lanes.csv").read_text(encoding="utf-8").splitlines():
        f = line.split(",")
        if f[0] == "point":
            points[f[1]] = (float(f[2]), float(f[3]))
        elif f[0] == "strait":
            points[f[1]] = (float(f[3]), float(f[4]))
        elif f[0] == "lane":
            bends = [tuple(map(float, b.split())) for b in f[3].split(";")] if len(f) > 3 and f[3] else []
            lanes.append([points[f[1]], *bends, points[f[2]]])
    print("flooding the ocean", flush=True)
    queue = deque()
    for lat, lon in points.values():
        c = cell(lat, lon)
        if fine[c] == 0:
            fine[c] = 2
            queue.append(c)
    while queue:
        for n in sides(queue.popleft(), W, H):
            if fine[n] == 0:
                fine[n] = 2
                queue.append(n)

    ports: dict[str, int] = {}
    for rid, at in geo.items():
        lat0, lon0 = towns.get(rid, at)
        squeeze = math.cos(math.radians(lat0))
        best, best_d = -1, 1e30
        for m in members.get(rid, []):
            for c in outlines.get(m, ()):
                for n in sides(c, W, H):
                    if fine[n] != 2:
                        continue
                    lat, lon = center(n)
                    dlon = ((lon - lon0 + 540.0) % 360.0 - 180.0) * squeeze
                    d = (lat - lat0) ** 2 + dlon**2
                    if d < best_d or (d == best_d and n < best):
                        best, best_d = n, d
        if best >= 0:
            ports[rid] = best

    coarse_of = lambda c: (c // W // STEP) * CW + c % W // STEP  # noqa: E731
    count = [0] * (CW * CH)
    for y in range(H):
        row = fine[y * W : (y + 1) * W]
        base = y // STEP * CW
        for x in range(CW):
            count[base + x] += row.count(2, x * STEP, (x + 1) * STEP)
    water = bytearray(1 if n >= WATER_SHARE * STEP * STEP else 0 for n in count)
    for lane in lanes:
        for a, b in zip(lane, lane[1:]):
            for c in line_cells(*a, *b):
                water[coarse_of(c)] = 1

    def open_sea() -> bytearray:
        seen = bytearray(CW * CH)
        start = coarse_of(cell(*points["mid_atlantic"]))
        seen[start] = 1
        todo = deque([start])
        while todo:
            for n in sides(todo.popleft(), CW, CH):
                if water[n] and not seen[n]:
                    seen[n] = 1
                    todo.append(n)
        return seen

    sea = open_sea()
    dropped = []
    for rid in sorted(ports):
        # The way from the port out to the open sea, through real water.
        came = {ports[rid]: -1}
        todo = deque(came)
        end = -1
        while todo and len(came) < 400_000:
            c = todo.popleft()
            if sea[coarse_of(c)]:
                end = c
                break
            for n in sides(c, W, H):
                if fine[n] == 2 and n not in came:
                    came[n] = c
                    todo.append(n)
        if end < 0:
            dropped.append(rid)
            continue
        while end != -1:
            water[coarse_of(end)] = sea[coarse_of(end)] = 1
            end = came[end]
    for rid in dropped:
        del ports[rid]
    sea = open_sea()

    with (ROSTER / "sea_grid.txt").open("w", encoding="utf-8", newline="\n") as f:
        f.write("# Generated by tools/build_sea_grid.py: water ships can sail and where each region's port is.\n")
        f.write(f"grid,{CH},{CW}\n")
        for y in range(CH):
            runs, at, kind = [], 0, 0
            row = sea[y * CW : (y + 1) * CW]
            for x in range(CW + 1):
                if x == CW or row[x] != kind:
                    runs.append(x - at)
                    at, kind = x, 1 - kind
            f.write(f"row,{y}," + ";".join(map(str, runs)) + "\n")
        for rid in sorted(ports):
            lat, lon = center(ports[rid])
            f.write(f"port,{rid},{lat:.3f},{lon:.3f}\n")
    print(f"{len(ports)} ports, {sum(sea)} sea cells, no way out: {dropped}")
    seafaring = {r[:3] for r in ports}
    print("countries without a port:", " ".join(sorted({r[:3] for r in geo} - seafaring)))


if __name__ == "__main__":
    main()
