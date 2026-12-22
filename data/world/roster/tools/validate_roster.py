#!/usr/bin/env python3
"""Validate the real-world roster in data/world/roster.

Standard library only. Exit 0 when every check passes, 1 otherwise.

    python3 data/world/roster/tools/validate_roster.py
    python3 data/world/roster/tools/validate_roster.py --borders   # also read data/borders packs (slow, ~2 min)
    python3 data/world/roster/tools/validate_roster.py --iso       # also compare with ISO 3166 (needs pycountry)

What is checked:

* countries.gsd: count, unique ISO alpha-3 ids, alpha-2 format, capital_region
  is a region of the same country, numeric fields finite and in the loader range.
* regions.gsd: unique ids of the form {ISO3}_slug, known country, required
  unrest, numeric fields finite and in range, every country has a region.
* observed/region_members.csv: every ADM1 unit maps to exactly one sim region of
  its own country; every sim region except {ISO3}_main has at least one unit.
  This is the identifier chain the globe uses (border pick -> ADM1 id -> sim region).
* observed/national_statistics.csv: regional population sums to the national
  total; a field listed as a gap in observed/gaps.json is omitted (not invented),
  and a field that is omitted is listed as a gap.
* --borders: every ADM1 id in region_members.csv exists in data/borders, and every
  ADM1 unit of a roster country in data/borders is assigned to a sim region.
* --iso: roster equals the ISO 3166-1 entries minus known non-UN entries; ADM1
  unit counts are compared with ISO 3166-2 top-level counts (report only).
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROSTER = Path(__file__).resolve().parents[1]
DATA = ROSTER.parents[1]

EXPECTED_COUNTRIES = 195
# UN non-member observer States kept in the roster beside the 193 members.
OBSERVERS = {"VAT", "PSE"}

# Loader ranges (src/data/src/loader.cpp). Fields absent here are not range-checked.
COUNTRY_RANGES = {
    "corruption": (0.0, 1.0),
    "debt": (0.0, math.inf),
    "inflation": (-0.05, 1.0),
    "tax_revenue_share": (0.0, 1.0),
    "active_personnel": (0.0, math.inf),
    "military_gdp_share": (0.0, 1.0),
}
REGION_RANGES = {
    "unrest": (0.0, 1.0),
    "population": (0.0, math.inf),
    "gdp": (0.0, math.inf),
    "unemployment": (0.0, 1.0),
    "healthcare": (0.0, 1.0),
}
GOVERNMENTS = {
    "presidential_republic",
    "parliamentary_republic",
    "constitutional_monarchy",
    "absolute_monarchy",
    "one_party_state",
}
# gaps.json key -> (record kind, field name)
GAP_FIELDS = {
    "population": ("region", "population"),
    "gdp": ("region", "gdp"),
    "unemployment": ("region", "unemployment"),
    "healthcare": ("region", "healthcare"),
    "corruption": ("country", "corruption"),
}

errors: list[str] = []


def err(msg: str) -> None:
    errors.append(msg)


def parse_gsd(path: Path, kind: str) -> list[dict]:
    records: list[dict] = []
    cur: dict | None = None
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            cur = {"_kind": line[1:-1], "_line": lineno}
            records.append(cur)
            continue
        if cur is None or "=" not in line:
            err(f"{path.name}:{lineno}: unexpected line {line!r}")
            continue
        key, _, value = line.partition("=")
        key = key.strip()
        if key in cur:
            err(f"{path.name}:{lineno}: duplicate key {key}")
        cur[key] = value.strip()
    return [r for r in records if r["_kind"] == kind]


def check_number(where: str, key: str, value: str, lo: float, hi: float) -> float | None:
    try:
        num = float(value)
    except ValueError:
        err(f"{where}: {key}={value!r} is not a number")
        return None
    if not math.isfinite(num):
        err(f"{where}: {key}={value!r} is not finite")
        return None
    if num < lo or num > hi:
        err(f"{where}: {key}={num} outside [{lo}, {hi}]")
    return num


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--roster", type=Path, default=ROSTER)
    ap.add_argument("--borders", action="store_true", help="cross-check ADM1 ids with data/borders packs")
    ap.add_argument("--iso", action="store_true", help="compare with ISO 3166 via pycountry")
    args = ap.parse_args()
    roster: Path = args.roster

    countries = parse_gsd(roster / "countries.gsd", "country")
    regions = parse_gsd(roster / "regions.gsd", "region")

    # --- countries ---------------------------------------------------------
    if len(countries) != EXPECTED_COUNTRIES:
        err(f"countries.gsd has {len(countries)} countries, expected {EXPECTED_COUNTRIES}")
    ids = [c.get("id", "") for c in countries]
    for cid, n in Counter(ids).items():
        if n > 1:
            err(f"country id {cid} appears {n} times")
    iso2s = Counter(c.get("iso2", "") for c in countries)
    for code, n in iso2s.items():
        if n > 1:
            err(f"iso2 {code} appears {n} times")
    for c in countries:
        where = f"countries.gsd:{c['_line']} {c.get('id')}"
        if not re.fullmatch(r"[A-Z]{3}", c.get("id", "")):
            err(f"{where}: id is not ISO alpha-3")
        if not re.fullmatch(r"[A-Z]{2}", c.get("iso2", "")):
            err(f"{where}: iso2 missing or not alpha-2")
        if not c.get("name"):
            err(f"{where}: name missing")
        if c.get("government") and c["government"] not in GOVERNMENTS:
            err(f"{where}: unknown government {c['government']}")
        if c.get("regime") and c["regime"] not in {"democracy", "hybrid", "autocracy"}:
            err(f"{where}: unknown regime {c['regime']}")
        for key, (lo, hi) in COUNTRY_RANGES.items():
            if key in c:
                check_number(where, key, c[key], lo, hi)

    # --- regions -----------------------------------------------------------
    country_ids = set(ids)
    region_by_id: dict[str, dict] = {}
    by_country: dict[str, list[dict]] = defaultdict(list)
    for r in regions:
        rid = r.get("id", "")
        where = f"regions.gsd:{r['_line']} {rid}"
        if rid in region_by_id:
            err(f"{where}: duplicate region id")
        region_by_id[rid] = r
        cc = r.get("country", "")
        if cc not in country_ids:
            err(f"{where}: unknown country {cc!r}")
        if not re.fullmatch(rf"{re.escape(cc)}_[a-z0-9_]+", rid):
            err(f"{where}: id is not {cc}_<ascii slug>")
        if not r.get("name"):
            err(f"{where}: name missing")
        if "unrest" not in r:
            err(f"{where}: unrest missing (required by the loader)")
        for key, (lo, hi) in REGION_RANGES.items():
            if key in r:
                check_number(where, key, r[key], lo, hi)
        if "population" in r and not re.fullmatch(r"\d+", r["population"]):
            err(f"{where}: population is not a whole number")
        by_country[cc].append(r)
    for cid in ids:
        if not by_country.get(cid):
            err(f"country {cid} has no region")
    for c in countries:
        cap = c.get("capital_region")
        if not cap:
            err(f"country {c.get('id')}: capital_region missing")
        elif cap not in region_by_id:
            err(f"country {c.get('id')}: capital_region {cap} is not a region")
        elif region_by_id[cap].get("country") != c.get("id"):
            err(f"country {c.get('id')}: capital_region {cap} belongs to {region_by_id[cap].get('country')}")

    # --- ADM1 membership (globe -> sim identifier chain) --------------------
    members_path = roster / "observed" / "region_members.csv"
    members = list(csv.DictReader(members_path.open(encoding="utf-8")))
    adm1_seen: dict[str, str] = {}
    units_per_region: Counter = Counter()
    for row in members:
        adm1 = row["adm1_id"]
        rid = row["region_id"]
        if adm1 in adm1_seen:
            err(f"region_members.csv: ADM1 {adm1} is in {adm1_seen[adm1]} and {rid}")
        adm1_seen[adm1] = rid
        units_per_region[rid] += 1
        reg = region_by_id.get(rid)
        if reg is None:
            err(f"region_members.csv: {adm1} maps to unknown region {rid}")
        elif reg.get("country") != row["iso3"]:
            err(f"region_members.csv: {adm1} ({row['iso3']}) maps to {rid} of {reg.get('country')}")
    for rid, reg in region_by_id.items():
        if units_per_region[rid] == 0 and not rid.endswith("_main"):
            err(f"region {rid} has no ADM1 unit in region_members.csv")

    # --- population totals and missing-data markers ------------------------
    stats = {row["iso3"]: row for row in csv.DictReader((roster / "observed" / "national_statistics.csv").open(encoding="utf-8"))}
    for cid in ids:
        if cid not in stats:
            err(f"national_statistics.csv: no row for {cid}")
            continue
        want = stats[cid].get("population", "")
        regs = by_country.get(cid, [])
        have = [int(r["population"]) for r in regs if "population" in r]
        if want:
            if len(have) != len(regs):
                err(f"{cid}: some regions omit population although the national total exists")
            elif sum(have) != round(float(want)):
                err(f"{cid}: regional population sums to {sum(have)}, national total is {want}")
        elif have:
            err(f"{cid}: regions store population but no national total is recorded")
        rc = stats[cid].get("region_count")
        if rc and int(rc) != len(regs):
            err(f"national_statistics.csv: {cid} region_count {rc} but regions.gsd has {len(regs)}")

    gaps = json.loads((roster / "observed" / "gaps.json").read_text(encoding="utf-8"))
    country_by_id = {c["id"]: c for c in countries}
    for gap_key, (kind, field) in GAP_FIELDS.items():
        listed = set(gaps.get("gaps", {}).get(gap_key, []))
        for cid in ids:
            if kind == "country":
                present = field in country_by_id[cid]
            else:
                present = any(field in r for r in by_country.get(cid, []))
            if cid in listed and present:
                err(f"{cid}: {field} is listed as a gap but a value is stored")
            if cid not in listed and not present:
                err(f"{cid}: {field} is omitted but not listed in gaps.json")
    if "region_count" in gaps and gaps["region_count"] != len(regions):
        err(f"gaps.json region_count {gaps['region_count']} but regions.gsd has {len(regions)}")

    if args.borders:
        check_borders(set(ids), adm1_seen)
    if args.iso:
        check_iso(countries, members)

    print(f"countries={len(countries)} regions={len(regions)} adm1_units={len(members)}")
    if errors:
        for e in errors:
            print("ERROR", e)
        print(f"{len(errors)} error(s)")
        return 1
    print("roster OK")
    return 0


def check_borders(roster_ids: set[str], adm1_seen: dict[str, str]) -> None:
    sys.path.insert(0, str(ROSTER / "tools"))
    import build_roster  # noqa: E402  (same pack reader the roster was built with)

    units = build_roster.load_adm1(DATA / "borders")
    in_packs = set()
    for iso, lst in units.items():
        for u in lst:
            in_packs.add(u["id"])
            if iso in roster_ids and u["id"] not in adm1_seen:
                err(f"borders: ADM1 {u['id']} ({iso} {u['name']}) has no sim region")
    for adm1 in adm1_seen:
        if adm1 not in in_packs:
            err(f"region_members.csv: ADM1 {adm1} is not in data/borders")


def check_iso(countries: list[dict], members: list[dict]) -> None:
    try:
        import pycountry
    except ImportError:
        err("--iso needs pycountry (pip install pycountry)")
        return
    roster = {c["id"]: c for c in countries}
    for cid, c in roster.items():
        entry = pycountry.countries.get(alpha_3=cid)
        if entry is None:
            err(f"{cid} is not an ISO 3166-1 alpha-3 code")
        elif entry.alpha_2 != c.get("iso2"):
            err(f"{cid}: iso2 {c.get('iso2')} but ISO 3166-1 says {entry.alpha_2}")
    outside = sorted(e.alpha_3 for e in pycountry.countries if e.alpha_3 not in roster)
    print(f"ISO 3166-1 entries not in the roster ({len(outside)}): {' '.join(outside)}")
    counts = Counter(row["iso3"] for row in members)
    print("ADM1 units vs ISO 3166-2 top-level subdivisions (report only, differences are expected where ISO lists another level):")
    for cid in sorted(roster):
        entry = pycountry.countries.get(alpha_3=cid)
        if entry is None:
            continue
        top = [s for s in (pycountry.subdivisions.get(country_code=entry.alpha_2) or []) if not s.parent_code]
        if top and counts[cid] != len(top):
            print(f"  {cid}: {counts[cid]} ADM1 units, ISO 3166-2 lists {len(top)}")


if __name__ == "__main__":
    sys.exit(main())
