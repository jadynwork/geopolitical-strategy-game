#!/usr/bin/env python3
"""Compare the roster's seeded country numbers with indicators.csv.

The roster (data/world/roster) already seeds debt, inflation, tax revenue,
and military spending, and fills gaps with the roster median. This audit
lists, for each of those fields and each country:

  roster_basis   sourced | median_fallback, from the roster's own records
                 (observed/national_statistics.csv and observed/politics.json)
  stats_*        the matching row of indicators.csv (value, year, status)
  finding        ok                    both sourced and they agree
                 median_has_source     roster uses a median, but a sourced
                                       value now exists: replace the median
                 median_no_source      roster uses a median and there is still
                                       no sourced value: the field is a
                                       placeholder and should be shown as such
                 newer_value           both sourced, the statistics pack has a
                                       newer year
                 roster_later_year     the roster used a later year, usually an
                                       IMF current-year projection that this
                                       pack classes as not yet observed
                 differs               both sourced, same year, values differ
                                       by more than 1 percent (relative) or
                                       0.1 points

Writes roster_audit.csv next to indicators.csv and prints a summary.
Exit 0 always; this is a report, not a gate.
"""

from __future__ import annotations

import argparse
import csv
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from build_stats import PACK  # noqa: E402

ROSTER_DIR = PACK.parent / "roster"

# roster field -> (national_statistics.csv value/year/source columns,
#                  indicators that can back it, keyed by roster source tag)
FIELDS = {
    "debt_to_gdp_percent": {
        "cols": ("debt_to_gdp_percent", "debt_to_gdp_year", "debt_to_gdp_source"),
        "by_source": {"imf_weo_ggxwdg_ngdp": "gov_gross_debt_pct_gdp",
                      "wb_gc_dod_totl_gd_zs": "central_gov_debt_pct_gdp"},
        "preferred": ["gov_gross_debt_pct_gdp", "central_gov_debt_pct_gdp"],
    },
    "inflation_percent": {
        "cols": ("inflation_percent", "inflation_year", "inflation_source"),
        "by_source": {"imf_weo_pcpipch": "inflation_cpi_pct_imf",
                      "wb_fp_cpi_totl_zg": "inflation_cpi_pct"},
        "preferred": ["inflation_cpi_pct", "inflation_cpi_pct_imf"],
    },
    "tax_revenue_percent": {
        "cols": ("tax_revenue_percent", "tax_revenue_year", "tax_revenue_source"),
        "by_source": {"wb_gc_tax_totl_gd_zs": "tax_revenue_pct_gdp"},
        "preferred": ["tax_revenue_pct_gdp"],
    },
}

COLUMNS = ["iso3", "field", "roster_value", "roster_year", "roster_basis",
           "stats_indicator", "stats_value", "stats_year", "stats_status", "finding"]


def load_indicators(path: Path) -> dict[tuple[str, str], dict]:
    with path.open(encoding="utf-8", newline="") as handle:
        return {(r["iso3"], r["indicator"]): r for r in csv.DictReader(handle)}


def first_available(stats, iso3, names):
    for name in names:
        row = stats.get((iso3, name))
        if row and row["status"] != "missing":
            return name, row
    return names[0], stats.get((iso3, names[0]))


def compare(roster_value: float, roster_year: int, row: dict) -> str:
    year = int(row["year"])
    value = float(row["value"])
    if year > roster_year:
        return "newer_value"
    if year < roster_year:
        # Usually the roster took the IMF current-year projection and this
        # pack takes the last observed year instead.
        return "roster_later_year"
    if abs(value - roster_value) > max(0.1, 0.01 * abs(roster_value)):
        return "differs"
    return "ok"


def audit(stats: dict, national: list[dict], politics: dict) -> list[dict]:
    out: list[dict] = []
    for rec in national:
        iso3 = rec["iso3"]
        for field, spec in FIELDS.items():
            vcol, ycol, scol = spec["cols"]
            tag = rec[scol]
            basis = "median_fallback" if tag == "fallback_median" else "sourced"
            if basis == "sourced":
                ind = spec["by_source"].get(tag)
                row = stats.get((iso3, ind)) if ind else None
            else:
                ind, row = first_available(stats, iso3, spec["preferred"])
            entry = {"iso3": iso3, "field": field, "roster_value": rec[vcol],
                     "roster_year": rec[ycol], "roster_basis": basis,
                     "stats_indicator": ind or "", "stats_value": "", "stats_year": "",
                     "stats_status": "", "finding": ""}
            if row:
                entry.update(stats_value=row["value"], stats_year=row["year"],
                             stats_status=row["status"])
            has = bool(row) and row["status"] != "missing"
            if basis == "median_fallback":
                entry["finding"] = "median_has_source" if has else "median_no_source"
            elif not has:
                entry["finding"] = "stats_missing"
            else:
                entry["finding"] = compare(float(rec[vcol]), int(rec[ycol]), row)
            out.append(entry)

        # Military share: the roster lists median-filled countries explicitly.
        median_list = set(politics.get("military_gdp_share_median_countries", []))
        row = stats.get((iso3, "military_expenditure_pct_gdp"))
        has = bool(row) and row["status"] != "missing"
        if iso3 in median_list:
            finding = "median_has_source" if has else "median_no_source"
            basis = "median_fallback"
        else:
            finding, basis = ("ok" if has else "stats_missing"), "sourced_or_documented"
        out.append({"iso3": iso3, "field": "military_gdp_share", "roster_value": "",
                    "roster_year": "", "roster_basis": basis,
                    "stats_indicator": "military_expenditure_pct_gdp",
                    "stats_value": row["value"] if row else "",
                    "stats_year": row["year"] if row else "",
                    "stats_status": row["status"] if row else "", "finding": finding})
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--csv", type=Path, default=PACK / "indicators.csv")
    ap.add_argument("--roster-dir", type=Path, default=ROSTER_DIR)
    ap.add_argument("--out", type=Path, default=PACK / "roster_audit.csv")
    args = ap.parse_args(argv)

    stats = load_indicators(args.csv)
    with (args.roster_dir / "observed" / "national_statistics.csv").open(encoding="utf-8") as h:
        national = list(csv.DictReader(h))
    politics = json.loads((args.roster_dir / "observed" / "politics.json").read_text(encoding="utf-8"))
    rows = audit(stats, national, politics)
    with args.out.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=COLUMNS, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)

    summary: dict[str, dict[str, int]] = {}
    for r in rows:
        summary.setdefault(r["field"], {}).setdefault(r["finding"], 0)
        summary[r["field"]][r["finding"]] += 1
    for field, counts in summary.items():
        print(f"{field:22s} " + ", ".join(f"{k} {v}" for k, v in sorted(counts.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
