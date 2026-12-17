#!/usr/bin/env python3
"""Replace the sim regions of some countries with their new ADM1 units.

Used when an override pack (data/borders) gives a country a different first-level
layer. The country keeps its sim-region count rule of PR 17: one region per ADM1
unit. Everything national is kept:

* population: each old sim region keeps its population. Its population is split
  among the new units whose centroid lies in that old unit (largest remainder,
  by area, since the new shapes have no GHS-POP weight yet). Totals do not move.
* gdp, unemployment, healthcare, unrest: national values, copied unchanged.
* debt: published debt/GDP times the new sum of regional gdp (as split_to_adm1.py).
* capital_region: the new unit that contains the Natural Earth capital point.
* ids: {ISO3}_{slug(name)}, with _2, _3 ... for repeats.

A new unit whose centroid is in no old unit takes the population of its nearest
old unit; the number of such units is printed. Nothing is invented.

    python3 data/world/roster/tools/reshape_countries.py --capitals pp.geojson HUN NER OMN KGZ
"""
from __future__ import annotations

import argparse
import csv
import json
import sys
from collections import defaultdict
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROSTER = TOOLS.parent
DATA = ROSTER.parents[1]
sys.path.insert(0, str(TOOLS))
import build_roster as br  # noqa: E402
from split_to_adm1 import parse_gsd, write_gsd  # noqa: E402

MEMBER_FIELDS = ["iso3", "region_id", "adm1_id", "adm1_name", "area_km2", "pop_weight"]


def inside(unit: dict, lon: float, lat: float) -> bool:
    """Even-odd test over all rings of a unit.

    A unit's rings include the holes of its polygons: Niamey is a hole in the
    Tillabéri polygon, Bishkek a hole in Chuy. A point in a hole is not in the
    surrounding unit, so an odd number of ring hits is needed. (br.unit_contains
    counts any hit, which puts a hole's point inside the surrounding unit too.)
    """
    hits = sum(1 for ring in unit["rings"] if br.pip(lon, lat, ring))
    return hits % 2 == 1


def capital_points(path: Path) -> dict[str, tuple[float, float]]:
    data = json.loads(path.read_text(encoding="utf-8"))
    out = {}
    for f in data["features"]:
        p = f["properties"]
        if str(p.get("FEATURECLA", "")).startswith("Admin-0 capital"):
            out.setdefault(p["ADM0_A3"], tuple(f["geometry"]["coordinates"][:2]))
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("isos", nargs="+")
    ap.add_argument("--capitals", type=Path, required=True)
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args()
    targets = set(args.isos)

    c_header, countries = parse_gsd(ROSTER / "countries.gsd")
    r_header, regions = parse_gsd(ROSTER / "regions.gsd")
    countries = [c for c in countries if c["_kind"] == "[country]"]
    regions = [r for r in regions if r["_kind"] == "[region]"]
    region_by_id = {r["id"]: r for r in regions}
    old_by_iso = defaultdict(list)
    for r in regions:
        old_by_iso[r["country"]].append(r)

    members = list(csv.DictReader((ROSTER / "observed" / "region_members.csv").open(encoding="utf-8")))
    stats_path = ROSTER / "observed" / "national_statistics.csv"
    with stats_path.open(encoding="utf-8") as fh:
        reader = csv.DictReader(fh)
        stat_fields = list(reader.fieldnames or [])
        stats_rows = list(reader)
    stats = {row["iso3"]: row for row in stats_rows}

    borders = DATA / "borders"
    new_units = br._read_adm1_packs([borders / "packs" / "ne_adm1_overrides.gsgb"])
    old_units = br.load_adm1(borders, apply_overrides=False)
    capitals = capital_points(args.capitals)

    new_regions: dict[str, list[dict]] = {}
    new_members: dict[str, list[dict]] = {}
    capital_of: dict[str, str] = {}
    debt_of: dict[str, float] = {}
    for iso in sorted(targets):
        units = new_units.get(iso)
        if not units:
            sys.exit(f"{iso}: no units in ne_adm1_overrides.gsgb")
        old = old_by_iso[iso]
        old_row = {m["adm1_id"]: m for m in members if m["iso3"] == iso}
        old_olds = old_units.get(iso, [])

        # Which old sim region does each new unit fall in?
        host_region: dict[str, str] = {}
        for u in units:
            holder = None
            for o in old_olds:
                if inside(o, u["lon"], u["lat"]):
                    holder = o
                    break
            if holder is None:
                holder = min(
                    old_olds,
                    key=lambda o: (br.hav(u["lon"], u["lat"], o["lon"], o["lat"]), o["id"]),
                )
                print(f"{iso} {u['name']}: centroid outside all old units; nearest used")
            host_region[u["id"]] = old_row[holder["id"]]["region_id"]

        # Population per new unit: each old region's population split by area.
        pop_of: dict[str, int] = {}
        for r in old:
            if "population" not in r:
                sys.exit(f"{iso}: old region {r['id']} has no population")
            total = int(r["population"])
            keys = [u["id"] for u in units if host_region[u["id"]] == r["id"]]
            if not keys:
                # No new unit has its centroid in this old unit: hand the
                # population to the new unit nearest its centroid.
                old_adm1 = next(m["adm1_id"] for m in old_row.values() if m["region_id"] == r["id"])
                o = next(x for x in old_olds if x["id"] == old_adm1)
                nearest = min(units, key=lambda u: (br.hav(u["lon"], u["lat"], o["lon"], o["lat"]), u["id"]))
                print(f"{iso}: old region {r['id']} has no new unit inside; population goes to {nearest['name']}")
                host_region[nearest["id"]] = r["id"]
                keys = [nearest["id"]]
            areas = [next(u for u in units if u["id"] == k)["area"] for k in keys]
            for k, v in zip(keys, br.largest_remainder(total, areas, keys)):
                pop_of[k] = v

        template = {k: old[0][k] for k in ("unrest", "gdp", "unemployment", "healthcare") if k in old[0]}
        for r in old:
            for k in template:
                if r.get(k) != template[k]:
                    sys.exit(f"{iso}: {k} differs between old regions; not a national value")

        used: set[str] = set()
        rows = []
        built = []
        for u in units:
            name = br.repair_mojibake(u["name"].replace("\n", " ").replace("#", "").strip())
            base = br.slugify(name)
            rid = f"{iso}_{base}"
            n = 2
            while rid in used:
                rid = f"{iso}_{base}_{n}"
                n += 1
            used.add(rid)
            rec = {"_kind": "[region]", "id": rid, "country": iso, "name": name, "unrest": template["unrest"]}
            rec["population"] = str(pop_of[u["id"]])
            for k in ("gdp", "unemployment", "healthcare"):
                if k in template:
                    rec[k] = template[k]
            built.append((u, rec))
            rows.append({"iso3": iso, "region_id": rid, "adm1_id": u["id"], "adm1_name": u["name"],
                         "area_km2": f"{u['area']:.3f}", "pop_weight": ""})
        new_regions[iso] = [rec for _, rec in built]
        new_members[iso] = rows

        point = capitals.get(iso)
        cap = None
        if point is not None:
            for u, rec in built:
                if inside(u, point[0], point[1]):
                    cap = rec["id"]
                    break
        if cap is None:
            sys.exit(f"{iso}: capital point is in no new unit")
        capital_of[iso] = cap
        # One national value per country (every built region carries the same copy).
        gdp_sum = float(built[0][1].get("gdp", 1000.0)) if built else 0.0
        pct = float(stats[iso]["debt_to_gdp_percent"]) if stats[iso].get("debt_to_gdp_percent") else None
        if pct is not None:
            debt_of[iso] = pct / 100.0 * gdp_sum
        print(f"{iso}: {len(old)} -> {len(built)} regions; capital {cap}; population total "
              f"{sum(int(r['population']) for r in new_regions[iso])} (was {sum(int(r['population']) for r in old)})")

    if not args.write:
        print("dry run; pass --write")
        return 0

    # regions.gsd: the block for each target goes where its first old region was.
    out_regions = []
    placed: set[str] = set()
    for r in regions:
        iso = r["country"]
        if iso in targets:
            if iso not in placed:
                out_regions.extend(new_regions[iso])
                placed.add(iso)
            continue
        out_regions.append(r)
    write_gsd(ROSTER / "regions.gsd", r_header, out_regions)

    for c in countries:
        iso = c["id"]
        if iso in targets:
            c["capital_region"] = capital_of[iso]
            c["debt"] = br.fmt(debt_of[iso], 4) if iso in debt_of else c.get("debt", "")
            if not c["debt"]:
                del c["debt"]
    write_gsd(ROSTER / "countries.gsd", c_header, countries)

    keep = [m for m in members if m["iso3"] not in targets]
    for iso in sorted(targets):
        keep.extend(new_members[iso])
    keep.sort(key=lambda m: (m["iso3"], m["region_id"], m["adm1_id"]))
    with (ROSTER / "observed" / "region_members.csv").open("w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=MEMBER_FIELDS)
        w.writeheader()
        w.writerows(keep)

    for row in stats_rows:
        iso = row["iso3"]
        if iso in targets:
            row["capital_region"] = capital_of[iso]
            row["region_count"] = str(len(new_regions[iso]))
            row["allocation"] = "ne_admin1_reshape"
            if iso in debt_of:
                row["debt_game"] = br.fmt(debt_of[iso], 4)
    with stats_path.open("w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=stat_fields)
        w.writeheader()
        w.writerows(stats_rows)

    gaps_path = ROSTER / "observed" / "gaps.json"
    gaps = json.loads(gaps_path.read_text(encoding="utf-8"))
    gaps["region_count"] = len(out_regions)
    gaps["reshaped_countries"] = sorted(set(gaps.get("reshaped_countries", [])) | targets)
    gaps_path.write_text(json.dumps(gaps, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"regions {len(regions)} -> {len(out_regions)}; wrote roster files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
