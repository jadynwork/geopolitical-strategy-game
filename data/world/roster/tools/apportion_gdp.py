#!/usr/bin/env python3
"""Apply the national-GDP convention to the roster (one value per country).

Each country has one national game GDP G: the copied per-capita figure in
regions.gsd, or 1000 when a country has no GDP (the simulation's neutral value).
Every region gets G apportioned by population share, so the regional sum is G.
Debt is the published debt/GDP ratio times G, stored in countries.gsd and in
observed/national_statistics.csv as debt_game.

Before this convention, every region carried G and the regional sum was n*G,
so debt was n times too large (Hungary: 19 regions then 43). Run once after
the generators; it is idempotent. A country already in the new convention is
left unchanged.

Usage: python3 apportion_gdp.py [roster_dir]
"""
import csv
import json
import pathlib
import sys

ROSTER = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[1]
DEFAULT_GDP = 1000.0


def parse_blocks(lines, header):
    blocks, cur = [], None
    for i, line in enumerate(lines):
        if line.strip() == header:
            cur = {"start": i, "keys": {}, "last": i}
            blocks.append(cur)
        elif cur is not None and "=" in line and not line.startswith("#"):
            k, v = (x.strip() for x in line.split("=", 1))
            cur["keys"].setdefault(k, (i, v))
            cur["last"] = i
    return blocks


def migrate_regions(lines):
    blocks = parse_blocks(lines, "[region]")
    by_country = {}
    for b in blocks:
        by_country.setdefault(b["keys"]["country"][1], []).append(b)
    national, changed_countries, skipped = {}, 0, 0
    inserts = []  # (line index, text) applied bottom-up
    for iso, bs in by_country.items():
        gdps = [float(b["keys"]["gdp"][1]) for b in bs if "gdp" in b["keys"]]
        if len(gdps) == len(bs) and len(set(gdps)) > 1:
            skipped += 1  # already apportioned
            continue
        G = gdps[0] if gdps else DEFAULT_GDP
        national[iso] = G
        pops = [b["keys"].get("population") for b in bs]
        weights = [float(p[1]) for p in pops] if all(p and float(p[1]) > 0 for p in pops) else [1.0] * len(bs)
        total = sum(weights)
        for b, w in zip(bs, weights):
            value = "gdp = %.6f" % (G * w / total)
            if "gdp" in b["keys"]:
                lines[b["keys"]["gdp"][0]] = value
            else:
                anchor = b["keys"].get("population", b["keys"].get("country"))
                inserts.append((anchor[0], value))
        changed_countries += 1
    for idx, value in sorted(inserts, reverse=True):
        lines.insert(idx + 1, value)
    return national, changed_countries, skipped


def record_model_defaults(regions_lines):
    # Countries with no sourced GDP now carry the neutral 1000 total apportioned
    # by population. That is a model default, not a statistic, so it moves from
    # the gdp gap list to gdp_model_default (the validator forbids a value and a gap).
    gaps_path = ROSTER / "observed" / "gaps.json"
    gaps = json.loads(gaps_path.read_text(encoding="utf-8"))
    stored = {}
    for b in parse_blocks(regions_lines, "[region]"):
        stored.setdefault(b["keys"]["country"][1], []).append("gdp" in b["keys"])
    listed = gaps.get("gaps", {}).get("gdp", [])
    moved = sorted(c for c in listed if stored.get(c) and all(stored[c]))
    if moved:
        gaps["gaps"]["gdp"] = [c for c in listed if c not in moved]
        gaps["gdp_model_default"] = sorted(set(gaps.get("gdp_model_default", [])) | set(moved))
        gaps_path.write_text(json.dumps(gaps, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return moved


def main():
    reg_path = ROSTER / "regions.gsd"
    lines = reg_path.read_text(encoding="utf-8").split("\n")
    national, changed, skipped = migrate_regions(lines)
    reg_path.write_text("\n".join(lines), encoding="utf-8")
    moved = record_model_defaults(lines)
    if moved:
        print("gdp model default (no sourced GDP):", ", ".join(moved))

    stats_path = ROSTER / "observed" / "national_statistics.csv"
    with stats_path.open(encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        rows, fields = list(reader), reader.fieldnames
    pct = {r["iso3"]: float(r["debt_to_gdp_percent"]) for r in rows if r.get("debt_to_gdp_percent")}

    cty_path = ROSTER / "countries.gsd"
    clines = cty_path.read_text(encoding="utf-8").split("\n")
    debt_changed = debt_skipped = 0
    region_count = {}
    for b in parse_blocks(lines, "[region]"):
        region_count[b["keys"]["country"][1]] = region_count.get(b["keys"]["country"][1], 0) + 1
    new_debt = {}
    regions_by_iso = {}
    for r in parse_blocks(lines, "[region]"):
        regions_by_iso.setdefault(r["keys"]["country"][1], []).append(r)
    for b in parse_blocks(clines, "[country]"):
        iso = b["keys"]["id"][1]
        if "debt" not in b["keys"] or iso not in pct or iso not in region_count:
            continue
        G = national.get(iso)
        if G is None:
            # Already apportioned: the regional values sum to the national G.
            G = sum(float(r["keys"]["gdp"][1]) for r in regions_by_iso.get(iso, []) if "gdp" in r["keys"])
        i, old_text = b["keys"]["debt"]
        old = float(old_text)
        n = region_count[iso]
        target_new = pct[iso] / 100.0 * G
        target_old = pct[iso] / 100.0 * G * n
        if abs(old - target_new) <= 0.001 * max(1.0, target_new):
            debt_skipped += 1
            new_debt[iso] = old
            continue
        if abs(old - target_old) <= 0.001 * max(1.0, target_old):
            clines[i] = "debt = %.4f" % target_new
            new_debt[iso] = target_new
            debt_changed += 1
        else:
            raise SystemExit("unexpected debt for %s: %s (expected %.4f or %.4f)" % (iso, old_text, target_old, target_new))
    cty_path.write_text("\n".join(clines), encoding="utf-8")

    for r in rows:
        iso = r["iso3"]
        if iso in new_debt and r.get("debt_game"):
            r["debt_game"] = "%.4f" % new_debt[iso]
            r["debt_basis"] = "national_gdp"
    with stats_path.open("w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)

    print("regions: apportioned %d countries, already apportioned %d" % (changed, skipped))
    print("debt: changed %d countries, already in convention %d" % (debt_changed, debt_skipped))


if __name__ == "__main__":
    main()
