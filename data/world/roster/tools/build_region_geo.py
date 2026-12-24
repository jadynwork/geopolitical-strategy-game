#!/usr/bin/env python3
"""Build data/world/roster/region_geo.csv: where each sim region is and what it touches.

Inputs (all already in the repo):

* data/borders packs                 ADM1 rings (full resolution, read here)
* observed/region_members.csv        which ADM1 units make up each sim region
* regions.gsd                        sim region ids, population
* statistics/indicators.csv          national resource rents and arable land

Output columns:

    region_id, lat, lon, area_km2, terrain, neighbors, oil, gas, minerals, farmland, timber, tourism

* lat/lon is the area-weighted centroid of the region's ADM1 units.
* neighbors are sim regions whose boundary passes through the same
  CELL_DEG x CELL_DEG grid cell as this region's boundary (land borders and
  narrow straits). Cross-country neighbours are included: that is where
  invasions go. A region left with no neighbour (a lone island) is linked to
  its ISLAND_LINKS nearest regions by centroid, as a sea route.
* terrain is a coarse class for combat: urban (population density above
  URBAN_DENSITY people/km2), mountain / desert / forest / plains from the
  centroid latitude band and the national arable and forest shares. It is a
  game classification, not a measurement.
* oil, gas, minerals, farmland, timber are deposit sizes in [0, 1]. The
  national rent share (World Bank, percent of GDP) is spread over the
  country's regions by area, with a deterministic hash of the region id
  deciding which regions hold most of it, so a country with oil rents has
  oil regions, and one without has none. Game estimate, labelled as such.
* tourism is for countries with nothing better: where no other site would pay
  for itself within POOR_PAYBACK_YEARS, about a third of the regions (at least
  one) get a tourism deposit. Also a game estimate, not a measurement.

    python3 data/world/roster/tools/build_region_geo.py
"""
from __future__ import annotations

import csv
import hashlib
import math
import struct
import sys
from collections import defaultdict
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROSTER = TOOLS.parent
DATA = ROSTER.parents[1]
sys.path.insert(0, str(TOOLS))
import build_roster as br  # noqa: E402

CELL_DEG = 0.05
POINT_STRIDE = 2
ISLAND_LINKS = 2
URBAN_DENSITY = 1500.0
POOR_PAYBACK_YEARS = 10.0


def add_tourism(by_country: dict[str, list[str]], deposits: dict[str, dict[str, float]]) -> None:
    """Something to build for countries whose other sites hardly pay (D-071)."""
    with (DATA / "world" / "rules" / "sites.csv").open(encoding="utf-8") as f:
        rows = csv.DictReader(line for line in f if not line.startswith("#"))
        pays = {r["resource"]: float(r["revenue_musd_year"]) / float(r["cost_musd"]) for r in rows}
    for rids in by_country.values():
        best = max(d * pays[kind] for r in rids for kind, d in deposits[r].items())
        luck = {r: stable_unit(f"{r}:tourism") for r in rids}
        first = min(rids, key=lambda r: luck[r])
        for r in rids:
            held = best * POOR_PAYBACK_YEARS < 1.0 and (luck[r] < 0.35 or r == first)
            size = 0.4 + 0.2 * stable_unit(f"{r}:tourism:size")
            deposits[r]["tourism"] = round(size, 3) if held else 0.0


def boundary_cells(borders_dir: Path) -> dict[str, set[tuple[int, int]]]:
    """ADM1 id -> boundary grid cells, overrides applied like the C++ loader."""
    manifest = (borders_dir / "manifest.gsgbm").read_text(encoding="utf-8").splitlines()
    packs, overrides = [], []
    for line in manifest:
        if line.startswith("pack "):
            packs.append(borders_dir / line.split(None, 1)[1].strip())
        elif line.startswith("override "):
            overrides.append(borders_dir / line.split(None, 1)[1].strip())
    cells: dict[str, set[tuple[int, int]]] = {}
    override_isos: set[str] = set()
    for path in overrides:
        for iso, units in _read_cells(path).items():
            override_isos.add(iso)
            cells.update(units)
    for path in packs:
        for iso, units in _read_cells(path).items():
            if iso in override_isos:
                continue
            for rid, cs in units.items():
                cells.setdefault(rid, set()).update(cs)
    return cells


def _read_cells(pack: Path) -> dict[str, dict[str, set[tuple[int, int]]]]:
    print(f"reading {pack.name}", flush=True)
    buf = pack.read_bytes()
    pos = 8
    country_count, _rc, string_bytes = struct.unpack_from("<III", buf, pos)
    pos += 12
    table = buf[pos : pos + string_bytes]
    pos += string_bytes
    inv = 1.0 / br.COORD_SCALE / CELL_DEG
    out: dict[str, dict[str, set[tuple[int, int]]]] = defaultdict(dict)
    uv = br._uvarint
    zz = br._zigzag

    def skip_or_cells(p: int, sink: set | None) -> int:
        count = br._u32(buf, p)
        p += 4
        lon, lat = struct.unpack_from("<ii", buf, p)
        p += 8
        if sink is not None:
            sink.add((math.floor(lon * inv), math.floor(lat * inv)))
        for i in range(1, count):
            d, p = uv(buf, p)
            lon += zz(d)
            d, p = uv(buf, p)
            lat += zz(d)
            if sink is not None and i % POINT_STRIDE == 0:
                sink.add((math.floor(lon * inv), math.floor(lat * inv)))
        return p

    for _ in range(country_count):
        iso = buf[pos : pos + 3].decode("ascii")
        pos += 3
        pos += 4
        ring_count = br._u32(buf, pos)
        pos += 4
        adm1_count = br._u32(buf, pos)
        pos += 4
        for _r in range(ring_count):
            pos = skip_or_cells(pos, None)
        for _a in range(adm1_count):
            rid = br._string_at(table, br._u32(buf, pos))
            pos += 8
            rings = br._u32(buf, pos)
            pos += 4
            sink = out[iso].setdefault(rid, set())
            for _r in range(rings):
                pos = skip_or_cells(pos, sink)
    return out


def stable_unit(text: str) -> float:
    h = hashlib.sha256(text.encode("utf-8")).digest()
    return int.from_bytes(h[:8], "little") / float(1 << 64)


def parse_regions(path: Path) -> list[dict]:
    recs, cur = [], None
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line == "[region]":
            cur = {}
            recs.append(cur)
        elif cur is not None and "=" in line and not line.startswith("#"):
            k, v = line.split("=", 1)
            cur[k.strip()] = v.strip()
    return recs


def main() -> None:
    regions = parse_regions(ROSTER / "regions.gsd")
    members: dict[str, list[dict]] = defaultdict(list)
    with (ROSTER / "observed" / "region_members.csv").open(encoding="utf-8") as f:
        for row in csv.DictReader(f):
            members[row["region_id"]].append(row)

    stats: dict[str, dict[str, float]] = defaultdict(dict)
    with (DATA / "world" / "statistics" / "indicators.csv").open(encoding="utf-8") as f:
        for row in csv.DictReader(f):
            if row["status"] == "missing" or not row["value"]:
                continue
            stats[row["iso3"]][row["indicator"]] = float(row["value"])

    adm1 = br.load_adm1(DATA / "borders")
    centroid_of = {}
    for iso, units in adm1.items():
        for u in units:
            centroid_of[u["id"]] = (u["lat"], u["lon"], u["area"])

    cells = boundary_cells(DATA / "borders")

    geo = {}
    for r in regions:
        rid = r["id"]
        wsum = wlat = 0.0
        x = y = 0.0
        area = 0.0
        for m in members.get(rid, []):
            c = centroid_of.get(m["adm1_id"])
            a = float(m["area_km2"] or 0.0)
            if c is None:
                continue
            w = max(a, 1e-6)
            area += a
            wsum += w
            wlat += c[0] * w
            x += math.cos(math.radians(c[1])) * w
            y += math.sin(math.radians(c[1])) * w
        if wsum == 0.0:
            print(f"warning: no geometry for {rid}", flush=True)
            continue
        geo[rid] = {
            "lat": wlat / wsum,
            "lon": math.degrees(math.atan2(y, x)),
            "area": area,
            "country": r["country"],
            "pop": float(r.get("population", "0") or 0.0),
        }

    # Neighbours through shared boundary cells.
    cell_owner: dict[tuple[int, int], set[str]] = defaultdict(set)
    for rid in geo:
        for m in members.get(rid, []):
            for c in cells.get(m["adm1_id"], ()):
                cell_owner[c].add(rid)
    nbrs: dict[str, set[str]] = defaultdict(set)
    for owners in cell_owner.values():
        if len(owners) < 2 or len(owners) > 8:
            continue
        for a in owners:
            nbrs[a].update(o for o in owners if o != a)

    ids = sorted(geo)
    for rid in ids:
        if nbrs[rid]:
            continue
        g = geo[rid]
        dists = sorted(
            (br.hav(g["lon"], g["lat"], geo[o]["lon"], geo[o]["lat"]), o) for o in ids if o != rid
        )
        for _d, o in dists[:ISLAND_LINKS]:
            nbrs[rid].add(o)
            nbrs[o].add(rid)

    # Resources: national rent shares spread over regions by area and hash.
    by_country: dict[str, list[str]] = defaultdict(list)
    for rid in ids:
        by_country[geo[rid]["country"]].append(rid)
    kinds = {
        "oil": "oil_rents_pct_gdp",
        "gas": "gas_rents_pct_gdp",
        "minerals": "mineral_rents_pct_gdp",
        "timber": "forest_rents_pct_gdp",
    }
    deposits: dict[str, dict[str, float]] = defaultdict(dict)
    for iso, rids in by_country.items():
        s = stats.get(iso, {})
        coal = s.get("coal_rents_pct_gdp", 0.0)
        total_area = sum(max(geo[r]["area"], 1.0) for r in rids)
        for kind, ind in kinds.items():
            rent = s.get(ind, 0.0) + (coal if kind == "minerals" else 0.0)
            # National richness in [0, 1]: 10% of GDP in rents is very rich.
            rich = min(1.0, rent / 10.0)
            if rich <= 0.002:
                for r in rids:
                    deposits[r][kind] = 0.0
                continue
            for r in rids:
                share = max(geo[r]["area"], 1.0) / total_area
                luck = stable_unit(f"{r}:{kind}")
                # About a third of regions hold the deposit; size grows with
                # richness, area share and luck.
                held = luck < 0.35 or len(rids) == 1
                size = rich * (0.35 + 0.65 * luck) * min(1.0, 0.4 + share * len(rids) * 0.6)
                deposits[r][kind] = round(size, 3) if held else 0.0
        arable = s.get("arable_land_pct", 10.0) / 100.0
        for r in rids:
            luck = stable_unit(f"{r}:farmland")
            deposits[r]["farmland"] = round(min(1.0, arable * 2.0 * (0.5 + luck)), 3)

    add_tourism(by_country, deposits)

    out_path = ROSTER / "region_geo.csv"
    with out_path.open("w", encoding="utf-8", newline="") as f:
        f.write("# Generated by tools/build_region_geo.py. Terrain and deposits are game estimates; see the tool.\n")
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["region_id", "lat", "lon", "area_km2", "terrain", "neighbors",
                    "oil", "gas", "minerals", "farmland", "timber", "tourism"])
        for rid in ids:
            g = geo[rid]
            iso = g["country"]
            s = stats.get(iso, {})
            density = g["pop"] / max(g["area"], 1.0)
            alat = abs(g["lat"])
            forest_rent = s.get("forest_rents_pct_gdp", 0.0)
            arable = s.get("arable_land_pct", 10.0)
            luck = stable_unit(f"{rid}:terrain")
            if density > URBAN_DENSITY or (g["area"] < 3000 and density > 400):
                terrain = "urban"
            elif 15 <= alat <= 35 and arable < 8 and luck < 0.8:
                terrain = "desert"
            elif luck < 0.18:
                terrain = "mountain"
            elif forest_rent > 1.0 or (alat < 12 and arable < 15) or alat > 55:
                terrain = "forest"
            else:
                terrain = "plains"
            d = deposits[rid]
            w.writerow([
                rid, f"{g['lat']:.4f}", f"{g['lon']:.4f}", f"{g['area']:.1f}", terrain,
                ";".join(sorted(nbrs[rid])),
                d.get("oil", 0.0), d.get("gas", 0.0), d.get("minerals", 0.0),
                d.get("farmland", 0.0), d.get("timber", 0.0),
                d.get("tourism", 0.0),
            ])
    linked = sum(1 for r in ids if nbrs[r])
    print(f"wrote {out_path} with {len(ids)} regions, {linked} with neighbours")


if __name__ == "__main__":
    main()
