#!/usr/bin/env python3
"""Pack Natural Earth 1:10m map features into data/terrain/world/features.bin.

The game uses them to build a sector map for any region (rivers, roads,
lakes, towns, airports drawn into the synthesized ground) and to name sectors
("Airport", "River Crossing", a town name).

Source: Natural Earth (public domain), https://www.naturalearthdata.com/ via
https://github.com/nvkelso/natural-earth-vector. Download these shapefile sets
(.shp/.dbf/.shx) into one folder and pass it as --src:
  ne_10m_rivers_lake_centerlines, ne_10m_roads, ne_10m_lakes,
  ne_10m_urban_areas, ne_10m_airports, ne_10m_populated_places_simple,
  ne_10m_railroads, ne_10m_rivers_europe, ne_10m_rivers_north_america

Format (little endian):
  "GSGF" u32 version(1) u32 record_count
  record: u8 kind, u8 class, u16 name_len, name (UTF-8), u32 point_count,
          first point i32 lon*1e5, i32 lat*1e5, then (dlon, dlat) as zigzag
          varints for the rest.
  kind: 1 river (class = scalerank), 2 road (0 expressway/major, 1 secondary,
        2 other), 3 lake ring, 4 urban ring, 5 airport (0 major, 1 mid,
        2 small, 3 military), 6 town (class = scalerank, 0 = biggest),
        7 railway (class = scalerank).
Requires: pyshp (pip install pyshp).
"""
import argparse
import struct
from pathlib import Path

import shapefile


# Airports missing from Natural Earth that matter to a theater pack:
# (name, class, lon, lat). Positions checked against the pack imagery.
EXTRA_AIRPORTS = [
    ("Gao Korogoussou", 3, -0.0053, 16.2484),
]


def zz(v: int) -> int:
    return (v << 1) ^ (v >> 63)


def varint(v: int, out: bytearray) -> None:
    while v >= 0x80:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    out.append(v)


def record(kind: int, klass: int, name: str, pts, out: bytearray) -> None:
    q = [(round(x * 1e5), round(y * 1e5)) for x, y in pts]
    # Drop repeated points after quantising.
    dedup = [q[0]]
    for p in q[1:]:
        if p != dedup[-1]:
            dedup.append(p)
    nb = name.encode("utf-8")[:255]
    out += struct.pack("<BBH", kind, max(0, min(255, klass)), len(nb)) + nb
    out += struct.pack("<Iii", len(dedup), dedup[0][0], dedup[0][1])
    px, py = dedup[0]
    for x, y in dedup[1:]:
        varint(zz(x - px), out)
        varint(zz(y - py), out)
        px, py = x, y


def parts(shape):
    idx = list(shape.parts) + [len(shape.points)]
    for a, b in zip(idx[:-1], idx[1:]):
        if b - a >= 2:
            yield shape.points[a:b]


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1] / "world" / "features.bin")
    a = ap.parse_args()
    body = bytearray()
    n = 0
    counts = {}

    def add(kind, klass, name, pts):
        nonlocal n
        record(kind, klass, name, pts, body)
        n += 1
        counts[kind] = counts.get(kind, 0) + 1

    r = shapefile.Reader(str(a.src / "ne_10m_rivers_lake_centerlines"))
    for sr in r.iterShapeRecords():
        if sr.record["featurecla"] != "River":
            continue
        for p in parts(sr.shape):
            add(1, int(sr.record["scalerank"]), sr.record["name"] or "", p)
    # Regional supplements: many more mid-size rivers in Europe and North America.
    for extra in ("ne_10m_rivers_europe", "ne_10m_rivers_north_america"):
        r = shapefile.Reader(str(a.src / extra))
        for sr in r.iterShapeRecords():
            if "Lake" in (sr.record["featurecla"] or ""):
                continue
            for p in parts(sr.shape):
                add(1, int(sr.record["scalerank"]), sr.record["name"] or "", p)
    r = shapefile.Reader(str(a.src / "ne_10m_roads"))
    for sr in r.iterShapeRecords():
        if sr.record["featurecla"] == "Ferry":
            continue
        t = sr.record["type"]
        klass = 0 if (t == "Major Highway" or sr.record["expressway"] == 1) else 1 if t == "Secondary Highway" else 2
        for p in parts(sr.shape):
            add(2, klass, "", p)
    r = shapefile.Reader(str(a.src / "ne_10m_lakes"))
    for sr in r.iterShapeRecords():
        # First ring is the shore; islands (holes) are left out.
        for p in parts(sr.shape):
            if len(p) >= 3:
                add(3, int(sr.record["scalerank"]), sr.record["name"] or "", p)
            break
    r = shapefile.Reader(str(a.src / "ne_10m_urban_areas"))
    for sr in r.iterShapeRecords():
        for p in parts(sr.shape):
            if len(p) >= 3:
                add(4, int(sr.record["scalerank"]), "", p)
    r = shapefile.Reader(str(a.src / "ne_10m_airports"))
    kinds = {"major": 0, "mid": 1, "small": 2, "military": 3, "military major": 3, "military mid": 3, "mid and military": 3, "major and military": 3}
    for sr in r.iterShapeRecords():
        x, y = sr.shape.points[0]
        add(5, kinds.get(sr.record["type"], 2), sr.record["name"] or "", [(x, y)])
    for name, klass, x, y in EXTRA_AIRPORTS:
        add(5, klass, name, [(x, y)])
    r = shapefile.Reader(str(a.src / "ne_10m_populated_places_simple"))
    for sr in r.iterShapeRecords():
        x, y = sr.shape.points[0]
        add(6, int(sr.record["scalerank"]), sr.record["nameascii"] or sr.record["name"] or "", [(x, y)])

    r = shapefile.Reader(str(a.src / "ne_10m_railroads"))
    for sr in r.iterShapeRecords():
        for p in parts(sr.shape):
            add(7, int(sr.record["scalerank"]), "", p)

    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(b"GSGF" + struct.pack("<II", 1, n) + body)
    print(f"wrote {a.out} ({len(body) / 1e6:.1f} MB, {n} records, by kind {counts})")


if __name__ == "__main__":
    main()
