#!/usr/bin/env python3
"""Turn the grouped roster into one sim region per geoBoundaries ADM1 unit.

Builds on the committed roster instead of re-downloading anything. The inputs
are the files build_roster.py already wrote:

* regions.gsd                      national values copied onto each region
* observed/region_members.csv      ADM1 id, name, area, GHS-POP weight per unit
* observed/national_statistics.csv national totals, debt/GDP, capital method
* data/borders packs               ADM1 centroids (only to re-host degenerate units)

The rules are build_roster.py's rules with the group count set to the number of
units, so each real first-level unit becomes its own region:

* a unit under 0.01 km² (Namibia's Cunene ring) joins the nearest other unit
  of the same country (nearest centroid, then smaller id), as before;
* population = the national total split by GHS-POP weight with largest
  remainder; a unit whose polygon missed every 0.1° cell gets the country's
  observed density times its area; a country with no grid weight at all is
  split by area (Monaco, Nauru);
* gdp, unemployment, healthcare, and unrest are national values already
  stored on every region of the country, so they are copied unchanged;
* debt is debt/GDP times the new sum of regional gdp, so debt/GDP is kept;
* the capital region is the capital's own ADM1 unit (the unit the old capital
  group was named for);
* ids are {ISO3}_{slug(name)}, with _2, _3 ... for repeats in ADM1-id order.

Nothing is invented: a field omitted before stays omitted.

    python3 data/world/roster/tools/split_to_adm1.py           # dry run, prints a summary
    python3 data/world/roster/tools/split_to_adm1.py --write   # rewrites the roster files
"""
from __future__ import annotations

import argparse
import csv
import io
import json
import sys
from collections import defaultdict
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROSTER = TOOLS.parent
DATA = ROSTER.parents[1]
sys.path.insert(0, str(TOOLS))
import build_roster as br  # noqa: E402

# Capitals the Natural Earth 1:110m points do not settle.
CAPITAL_NAME = {"MMR": "Naypyidaw"}
# No Natural Earth point for Palestine; the seat of government is Ramallah.
CAPITAL_UNIT = {"PSE": "Ramallah & Al Bireh"}
REGION_FIELDS = ["unrest", "population", "gdp", "unemployment", "healthcare"]
TINY_KM2 = 0.01


def parse_gsd(path: Path):
    """Return (header_lines, records). Records keep key order."""
    header: list[str] = []
    records: list[dict] = []
    cur = None
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if cur is None and (not line or line.startswith("#")):
            header.append(raw)
            continue
        if not line or line.startswith("#"):
            continue
        if line.startswith("["):
            cur = {"_kind": line}
            records.append(cur)
            continue
        key, _, value = line.partition("=")
        cur[key.strip()] = value.strip()
    return header, records


def write_gsd(path: Path, header: list[str], records: list[dict]) -> None:
    out = io.StringIO()
    for line in header:
        out.write(line.rstrip() + "\n")
    for i, rec in enumerate(records):
        if i:
            out.write("\n")
        out.write(rec["_kind"] + "\n")
        for key, value in rec.items():
            if key.startswith("_"):
                continue
            out.write(f"{key} = {value}\n")
    path.write_text(out.getvalue(), encoding="utf-8", newline="\n")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--write", action="store_true")
    ap.add_argument(
        "--capitals",
        type=Path,
        help="Natural Earth ne_110m_populated_places.geojson (public domain), for a capital group not named for a unit",
    )
    args = ap.parse_args()

    c_header, countries = parse_gsd(ROSTER / "countries.gsd")
    r_header, regions = parse_gsd(ROSTER / "regions.gsd")
    countries = [c for c in countries if c["_kind"] == "[country]"]
    regions = [r for r in regions if r["_kind"] == "[region]"]
    region_by_id = {r["id"]: r for r in regions}
    by_country: dict[str, list[dict]] = defaultdict(list)
    for r in regions:
        by_country[r["country"]].append(r)

    members = list(csv.DictReader((ROSTER / "observed" / "region_members.csv").open(encoding="utf-8")))
    stats_path = ROSTER / "observed" / "national_statistics.csv"
    with stats_path.open(encoding="utf-8") as fh:
        reader = csv.DictReader(fh)
        stat_fields = list(reader.fieldnames or [])
        stats_rows = list(reader)
    stats = {row["iso3"]: row for row in stats_rows}

    units_by_iso: dict[str, list[dict]] = defaultdict(list)
    for row in members:
        units_by_iso[row["iso3"]].append(row)
    if len(units_by_iso) and len(regions) == len(members):
        print("roster already has one region per ADM1 unit; nothing to do")
        return 0

    centroids = {}
    geom = {}
    adm1 = br.load_adm1(DATA / "borders")
    for iso, lst in adm1.items():
        for unit in lst:
            centroids[unit["id"]] = (unit["lon"], unit["lat"])
            geom[unit["id"]] = unit
    capitals = {}
    if args.capitals:
        data = json.loads(args.capitals.read_text(encoding="utf-8"))
        for f in data["features"]:
            p = f["properties"]
            if str(p.get("FEATURECLA", "")).startswith("Admin-0 capital"):
                # Myanmar has two Admin-0 capital points (Naypyidaw, Yangon).
                # The capital is Naypyidaw; keep the point whose NAME matches.
                if p["ADM0_A3"] in CAPITAL_NAME and p.get("NAME") != CAPITAL_NAME[p["ADM0_A3"]]:
                    continue
                capitals[p["ADM0_A3"]] = tuple(f["geometry"]["coordinates"][:2])
    two_level: dict[str, bool] = {}

    new_regions: list[dict] = []
    new_members: list[dict] = []
    capital_of: dict[str, str] = {}
    summary = []
    for country in countries:
        iso = country["id"]
        old = by_country[iso]
        units = sorted(units_by_iso.get(iso, []), key=lambda u: u["adm1_id"])
        if not units:  # Holy See: no ADM1 layer, keep {ISO3}_main as is.
            new_regions.extend(old)
            capital_of[iso] = country["capital_region"]
            continue
        keep = [u for u in units if float(u["area_km2"]) >= TINY_KM2]
        tiny = [u for u in units if float(u["area_km2"]) < TINY_KM2]
        host_of: dict[str, str] = {}
        if keep and tiny:
            for t in tiny:
                tl = centroids[t["adm1_id"]]
                host = min(
                    keep,
                    key=lambda k: (br.hav(tl[0], tl[1], *centroids.get(k["adm1_id"], (0.0, 0.0))) if k["adm1_id"] in centroids else 1e18, k["adm1_id"]),
                )
                host_of[t["adm1_id"]] = host["adm1_id"]
        else:
            keep = units
        # Old capital group and the unit it was named for.
        cap_old = region_by_id[country["capital_region"]]
        cap_name = cap_old["name"].split(" / ")[0]
        cap_members = [u for u in units if u["region_id"] == cap_old["id"]]
        # The old group was named for the capital's own unit when it held it.
        named = [u for u in cap_members if u["adm1_name"].replace("\n", " ").replace("#", "").strip() == cap_name.strip() and u in keep]
        cap_point = capitals.get(iso)
        cap_hit = [u for u in keep if cap_point and u["adm1_id"] in geom and br.unit_contains(geom[u["adm1_id"]], *cap_point)]
        overridden = any(not u["pop_weight"].strip() for u in units)
        fixed = [u for u in keep if u["adm1_name"].strip() == CAPITAL_UNIT.get(iso)]
        if len(fixed) == 1:
            cap_unit = fixed[0]["adm1_id"]
        elif overridden and len(cap_hit) == 1:
            # Override countries: the old group name came from a snapshot label
            # that can be on the wrong shape, so trust the capital point.
            cap_unit = cap_hit[0]["adm1_id"]
        elif len(named) == 1:
            cap_unit = named[0]["adm1_id"]
        elif len(cap_hit) == 1:
            cap_unit = cap_hit[0]["adm1_id"]
        elif stats[iso].get("capital_method", "") in ("single_region", "first_region"):
            cap_unit = min(keep, key=lambda u: u["adm1_id"])["adm1_id"]
        else:
            br.fail(f"{iso}: cannot find the capital unit {cap_name!r} in {cap_old['id']}")

        # Units whose shape came from an ADM1 override have no GHS-POP weight
        # yet (blank pop_weight). Then split each old sim region's population
        # among its own units instead (by weight when the region has one for
        # every unit, else by area), so no population moves between old regions.
        if any(not u["pop_weight"].strip() for u in units):
            two_level[iso] = True
        # Weights (GHS-POP cell sums, plus absorbed degenerate units).
        weight = {u["adm1_id"]: float(u["pop_weight"] or 0.0) for u in keep}
        area = {u["adm1_id"]: float(u["area_km2"]) for u in keep}
        for t in tiny:
            if t["adm1_id"] in host_of:
                h = host_of[t["adm1_id"]]
                weight[h] += float(t["pop_weight"] or 0.0)
                area[h] += float(t["area_km2"])
        if sum(weight.values()) <= 0.0:
            weight = {k: (a if a > 0.0 else 1.0) for k, a in area.items()}
        else:
            positive = sum(area[k] for k, w in weight.items() if w > 0.0)
            density = sum(weight.values()) / positive if positive > 0.0 else 0.0
            for k, w in list(weight.items()):
                if w <= 0.0 and area[k] > 0.0:
                    weight[k] = density * area[k]

        template = {k: v for k, v in old[0].items() if k in ("unrest", "gdp", "unemployment", "healthcare")}
        for r in old:
            for key in ("unrest", "gdp", "unemployment", "healthcare"):
                if r.get(key) != template.get(key):
                    br.fail(f"{iso}: {key} differs between regions; cannot copy a national value")
        has_pop = all("population" in r for r in old)
        total = sum(int(r["population"]) for r in old) if has_pop else None

        keys = [u["adm1_id"] for u in keep]
        if total is None:
            pops = None
        elif two_level.get(iso):
            by_key = {}
            group_of = {u["adm1_id"]: u["region_id"] for u in keep}
            for r in old:
                gkeys = [k for k in keys if group_of[k] == r["id"]]
                blank = any(not next(u for u in keep if u["adm1_id"] == k)["pop_weight"].strip() for k in gkeys)
                gw = [area[k] if blank else weight[k] for k in gkeys]
                if sum(gw) <= 0.0:
                    gw = [area[k] for k in gkeys]
                for k, v in zip(gkeys, br.largest_remainder(int(r["population"]), gw, gkeys)):
                    by_key[k] = v
            pops = [by_key[k] for k in keys]
        else:
            pops = br.largest_remainder(total, [weight[k] for k in keys], keys)
        used: set[str] = set()
        id_of: dict[str, str] = {}
        for i, u in enumerate(keep):
            name = u["adm1_name"].replace("\n", " ").replace("#", "").strip()
            base = br.slugify(name)
            rid = f"{iso}_{base}"
            n = 2
            while rid in used:
                rid = f"{iso}_{base}_{n}"
                n += 1
            used.add(rid)
            id_of[u["adm1_id"]] = rid
            rec = {"_kind": "[region]", "id": rid, "country": iso, "name": br.repair_mojibake(name)}
            rec["unrest"] = template["unrest"]
            if pops is not None:
                rec["population"] = str(pops[i])
            for key in ("gdp", "unemployment", "healthcare"):
                if key in template:
                    rec[key] = template[key]
            new_regions.append(rec)
        for t in tiny:
            id_of[t["adm1_id"]] = id_of[host_of.get(t["adm1_id"], t["adm1_id"])]
        for u in units:
            row = dict(u)
            row["region_id"] = id_of[u["adm1_id"]]
            new_members.append(row)
        capital_of[iso] = id_of[cap_unit]
        summary.append((iso, len(old), len(keep)))

    # Debt keeps debt/GDP: published percent times the new sum of regional gdp
    # (the neutral 1000 per region where gdp is omitted), as build_roster.py does.
    new_count = defaultdict(int)
    for r in new_regions:
        new_count[r["country"]] += 1
    for country in countries:
        iso = country["id"]
        old_n = len(by_country[iso])
        country["capital_region"] = capital_of[iso]
        if "debt" in country and new_count[iso] != old_n:
            pct = float(stats[iso]["debt_to_gdp_percent"])
            # One national value per country (every region carries the same copy).
            gdp_sum = next((float(r.get("gdp", "1000")) for r in new_regions if r["country"] == iso), 1000.0)
            country["debt"] = br.fmt(pct / 100.0 * gdp_sum, 4)
        row = stats[iso]
        row["capital_region"] = capital_of[iso]
        row["region_count"] = str(new_count[iso])
        if row.get("debt_game"):
            row["debt_game"] = country.get("debt", row["debt_game"])

    print(f"regions: {len(regions)} -> {len(new_regions)}")
    if two_level:
        print("population split within old regions (override units, no GHS-POP weight):", " ".join(sorted(two_level)))
    grew = sorted(summary, key=lambda s: -(s[2] - s[1]))[:10]
    print("largest increases:", ", ".join(f"{i} {a}->{b}" for i, a, b in grew))
    if not args.write:
        print("dry run; pass --write to rewrite the roster")
        return 0

    write_gsd(ROSTER / "regions.gsd", r_header, new_regions)
    write_gsd(ROSTER / "countries.gsd", c_header, countries)
    with (ROSTER / "observed" / "region_members.csv").open("w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=["iso3", "region_id", "adm1_id", "adm1_name", "area_km2", "pop_weight"])
        w.writeheader()
        for row in sorted(new_members, key=lambda r: (r["iso3"], r["region_id"], r["adm1_id"])):
            w.writerow(row)
    with stats_path.open("w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=stat_fields)
        w.writeheader()
        w.writerows(stats_rows)
    gaps_path = ROSTER / "observed" / "gaps.json"
    gaps = json.loads(gaps_path.read_text(encoding="utf-8"))
    gaps["region_count"] = len(new_regions)
    gaps["population_within_old_region"] = sorted(two_level)
    gaps_path.write_text(json.dumps(gaps, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("wrote regions.gsd, countries.gsd, observed/region_members.csv, national_statistics.csv, gaps.json")
    return 0


if __name__ == "__main__":
    sys.exit(main())
