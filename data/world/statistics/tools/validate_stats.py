#!/usr/bin/env python3
"""Validate indicators.csv against sources.json and the country roster.

Errors (exit 1):
  * header differs from build_stats.COLUMNS
  * a country is not in the roster, or a roster country is absent
  * a (country, indicator) pair is duplicated or missing
  * an indicator is not in the catalog, or unit / provider / code / license
    disagree with the catalog
  * status is not sourced, estimated, or missing
  * sourced/estimated: value is empty, not a number, NaN or infinite (the
    game loader rejects those too), outside the catalog range, or the year
    is outside the window; provider, license, or retrieved date is empty
  * estimated: note does not say why it is an estimate
  * missing: value or year is filled in, or the note is empty
  * a license is not listed in sources.json

Warnings (printed, exit 0 unless --strict):
  * two providers for the same quantity disagree by more than the tolerance
  * GDP per capita times population does not match GDP

Usage:
    python validate_stats.py [--csv indicators.csv] [--roster countries.gsd] [--strict]
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from build_stats import COLUMNS, PACK, ROSTER, SOURCES, read_roster  # noqa: E402

STATUSES = {"sourced", "estimated", "missing"}
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")

# (indicator a, indicator b, scale applied to b, relative tolerance)
CROSS_CHECKS = [
    ("population", "population_imf", 1e6, 0.10),
    ("gdp_usd", "gdp_usd_imf", 1e9, 0.20),
    ("unemployment_pct", "unemployment_pct_imf", 1.0, None),  # absolute 5 points
    ("gov_gross_debt_pct_gdp", "central_gov_debt_pct_gdp", 1.0, None),
]


def parse_number(text: str) -> float | None:
    try:
        value = float(text)
    except ValueError:
        return None
    return value if math.isfinite(value) else None


def validate(rows: list[dict], header: list[str], sources: dict,
             roster_ids: list[str]) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    warnings: list[str] = []
    if header != COLUMNS:
        errors.append(f"header is {header}, expected {COLUMNS}")
        return errors, warnings

    catalog = {ind["id"]: ind for ind in sources["indicators"]}
    providers = sources["providers"]
    licenses = sources["licenses"]
    lo, hi = sources["window"]["min_year"], sources["window"]["max_year"]
    roster = set(roster_ids)
    seen: dict[tuple[str, str], int] = {}
    values: dict[tuple[str, str], float] = {}

    for n, row in enumerate(rows, start=2):
        where = f"line {n} ({row.get('iso3')}, {row.get('indicator')})"
        iso3, ind_id, status = row["iso3"], row["indicator"], row["status"]
        if iso3 not in roster:
            errors.append(f"{where}: {iso3!r} is not a roster country")
        if ind_id not in catalog:
            errors.append(f"{where}: indicator {ind_id!r} is not in sources.json")
            continue
        key = (iso3, ind_id)
        if key in seen:
            errors.append(f"{where}: duplicate of line {seen[key]}")
        seen[key] = n
        ind = catalog[ind_id]
        expected_license = ind.get("license", providers[ind["provider"]]["license"])
        for col, want in (("unit", ind["unit"]), ("provider", ind["provider"]),
                          ("source_code", ind["code"]), ("license", expected_license)):
            if row[col] != want:
                errors.append(f"{where}: {col} is {row[col]!r}, catalog says {want!r}")
        if row["license"] not in licenses:
            errors.append(f"{where}: license {row['license']!r} is not listed in sources.json")
        if status not in STATUSES:
            errors.append(f"{where}: status {status!r} is not one of {sorted(STATUSES)}")
            continue

        if status == "missing":
            if row["value"] or row["year"]:
                errors.append(f"{where}: missing row carries a value or year")
            if not row["note"]:
                errors.append(f"{where}: missing row has no note saying why")
            continue

        value = parse_number(row["value"])
        if value is None:
            errors.append(f"{where}: value {row['value']!r} is not a finite number")
            continue
        if not (ind["min"] <= value <= ind["max"]):
            errors.append(f"{where}: value {value} outside [{ind['min']}, {ind['max']}]")
        try:
            year = int(row["year"])
        except ValueError:
            errors.append(f"{where}: year {row['year']!r} is not an integer")
        else:
            if not (lo <= year <= hi):
                errors.append(f"{where}: year {year} outside window {lo}-{hi}")
        if not DATE_RE.match(row["retrieved"]):
            errors.append(f"{where}: retrieved {row['retrieved']!r} is not YYYY-MM-DD")
        if status == "estimated" and not row["note"]:
            errors.append(f"{where}: estimated row has no note saying why")
        values[key] = value

    for iso3 in roster_ids:
        for ind_id in catalog:
            if (iso3, ind_id) not in seen:
                errors.append(f"({iso3}, {ind_id}): no row")

    for a, b, scale, tol in CROSS_CHECKS:
        if a not in catalog or b not in catalog:
            continue
        for iso3 in roster_ids:
            va, vb = values.get((iso3, a)), values.get((iso3, b))
            if va is None or vb is None:
                continue
            vb *= scale
            if tol is None:
                if abs(va - vb) > 5.0 and a.startswith("unemployment"):
                    warnings.append(f"{iso3}: {a} {va:.2f} vs {b} {vb:.2f} differ by more than 5 points")
                continue
            if max(abs(va), abs(vb)) > 0 and abs(va - vb) / max(abs(va), abs(vb)) > tol:
                warnings.append(f"{iso3}: {a} {va:.6g} vs {b} {vb:.6g} differ by more than {tol:.0%}")

    if {"gdp_usd", "population", "gdp_per_capita_usd"} <= catalog.keys():
        for iso3 in roster_ids:
            g, p, pc = (values.get((iso3, k)) for k in ("gdp_usd", "population", "gdp_per_capita_usd"))
            if None in (g, p, pc) or g == 0:
                continue
            if abs(pc * p - g) / g > 0.10:
                warnings.append(f"{iso3}: gdp_per_capita_usd x population is {pc * p:.4g}, gdp_usd is {g:.4g} (years may differ)")
    return errors, warnings


def coverage(rows: list[dict]) -> dict[str, dict[str, int]]:
    out: dict[str, dict[str, int]] = {}
    for row in rows:
        c = out.setdefault(row["indicator"], {s: 0 for s in sorted(STATUSES)})
        if row["status"] in c:
            c[row["status"]] += 1
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--csv", type=Path, default=PACK / "indicators.csv")
    ap.add_argument("--roster", type=Path, default=ROSTER)
    ap.add_argument("--sources", type=Path, default=SOURCES)
    ap.add_argument("--strict", action="store_true", help="treat warnings as errors")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args(argv)

    sources = json.loads(args.sources.read_text(encoding="utf-8"))
    roster_ids = read_roster(args.roster)
    with args.csv.open(encoding="utf-8", newline="") as handle:
        reader = csv.DictReader(handle)
        header = list(reader.fieldnames or [])
        rows = list(reader)
    errors, warnings = validate(rows, header, sources, roster_ids)

    if not args.quiet:
        for w in warnings:
            print(f"warning: {w}")
    for e in errors:
        print(f"error: {e}", file=sys.stderr)
    total = len(rows)
    by_status = {s: sum(1 for r in rows if r["status"] == s) for s in sorted(STATUSES)}
    print(f"{total} rows, {len(roster_ids)} countries: "
          + ", ".join(f"{k} {v}" for k, v in by_status.items())
          + f"; {len(errors)} error(s), {len(warnings)} warning(s)")
    if errors or (args.strict and warnings):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
