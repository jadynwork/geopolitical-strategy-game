#!/usr/bin/env python3
"""Turn a fetch_stats.py cache into indicators.csv and provenance.json.

One row per (country, indicator) for every roster country and every
indicator in ../sources.json. A row is exactly one of:

  sourced    the provider published this number for this country and year.
  estimated  the provider published it, but marks it (or its year marks it)
             as an estimate or projection rather than an observation.
  missing    no observation in the window. value and year are empty and the
             note says why. Nothing is filled in.

No value is ever invented, interpolated, or filled from a median here. A
consumer that needs a number for a missing row must make that choice itself
and say so.

Usage:
    python build_stats.py --cache <cache-dir> [--out <dir>] [--roster <countries.gsd>]
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PACK = HERE.parent
SOURCES = PACK / "sources.json"
ROSTER = PACK.parent / "roster" / "countries.gsd"

COLUMNS = ["iso3", "indicator", "value", "unit", "year", "status",
           "provider", "source_code", "license", "retrieved", "note"]

# IMF DataMapper codes that differ from ISO 3166-1 alpha-3.
IMF_TO_ISO3 = {"WBG": "PSE", "UVK": "XKX"}

# World Bank observation-status flags that mean "estimate".
WB_ESTIMATE_FLAGS = {"E", "e", "F", "f"}


class BuildError(Exception):
    pass


def read_roster(path: Path) -> list[str]:
    """ISO3 ids of every [country] block in a .gsd file, in file order."""
    ids: list[str] = []
    in_country = False
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if line.startswith("["):
            in_country = line == "[country]"
            continue
        if in_country and line.startswith("id") and "=" in line:
            key, _, value = line.partition("=")
            if key.strip() == "id":
                ids.append(value.strip())
    if len(ids) != len(set(ids)):
        raise BuildError(f"{path}: duplicate country id")
    return ids


def load_manifest(cache: Path, verify: bool = True) -> dict:
    path = cache / "manifest.json"
    if not path.exists():
        raise BuildError(f"{path} not found; run fetch_stats.py first")
    manifest = json.loads(path.read_text(encoding="utf-8"))
    if verify:
        for name, entry in manifest["files"].items():
            body = (cache / name).read_bytes()
            if hashlib.sha256(body).hexdigest() != entry["sha256"]:
                raise BuildError(f"{name}: SHA-256 does not match manifest.json")
    return manifest


def finite(value) -> float | None:
    if value is None or value == "":
        return None
    try:
        out = float(value)
    except (TypeError, ValueError):
        return None
    return out if math.isfinite(out) else None


def wb_series(body: bytes, roster: set[str]) -> dict[str, dict[int, tuple[float, str]]]:
    """iso3 -> year -> (value, obs_status) from a World Bank v2 JSON response."""
    doc = json.loads(body)
    if not isinstance(doc, list) or len(doc) < 2 or doc[1] is None:
        raise BuildError("unexpected World Bank response shape")
    header = doc[0]
    if int(header.get("pages", 1)) > 1:
        raise BuildError("World Bank response is paginated; raise per_page")
    out: dict[str, dict[int, tuple[float, str]]] = {}
    for row in doc[1]:
        iso3 = row.get("countryiso3code") or ""
        if iso3 not in roster:
            continue
        value = finite(row.get("value"))
        if value is None:
            continue
        try:
            year = int(row["date"])
        except (KeyError, ValueError):
            continue
        out.setdefault(iso3, {})[year] = (value, str(row.get("obs_status") or ""))
    return out


def imf_series(body: bytes, code: str, roster: set[str]) -> dict[str, dict[int, tuple[float, str]]]:
    doc = json.loads(body)
    values = doc.get("values", {}).get(code)
    if values is None:
        raise BuildError(f"IMF response has no values for {code}")
    out: dict[str, dict[int, tuple[float, str]]] = {}
    for imf_code, years in values.items():
        iso3 = IMF_TO_ISO3.get(imf_code, imf_code)
        if iso3 not in roster:
            continue
        for year_text, raw in years.items():
            value = finite(raw)
            if value is None:
                continue
            out.setdefault(iso3, {})[int(year_text)] = (value, "")
    return out


def wb_metadata(body: bytes) -> dict:
    doc = json.loads(body)
    if not isinstance(doc, list) or len(doc) < 2 or not doc[1]:
        return {}
    meta = doc[1][0]
    return {
        "name": meta.get("name", ""),
        "source": (meta.get("source") or {}).get("value", ""),
        "source_organization": meta.get("sourceOrganization", ""),
        "definition": meta.get("sourceNote", ""),
    }


def fmt_value(value: float) -> str:
    """The provider's number, written without losing digits.

    repr() is the shortest text that reads back as the same double, so a
    value survives a CSV round trip exactly. Whole numbers are written
    without a trailing ".0" and without an exponent.
    """
    if value == int(value) and abs(value) < 1e17:
        return str(int(value))
    return repr(value)


def choose(series: dict[int, tuple[float, str]], lo: int, hi: int, provider: str,
           retrieval_year: int, estimate_from_retrieval_year: bool):
    """Pick one observation. Returns (year, value, status, note) or None.

    Observations are preferred over projections: for a provider whose current
    and future years are projections, the newest year before the retrieval
    year is used, and a projection only when no observation exists.
    """
    years = sorted((y for y in series if lo <= y <= hi), reverse=True)
    if not years:
        return None
    if estimate_from_retrieval_year:
        observed = [y for y in years if y < retrieval_year]
        if observed:
            y = observed[0]
            return y, series[y][0], "sourced", ""
        y = years[0]
        return y, series[y][0], "estimated", f"{provider} projection for {y}; no earlier observation in window"
    y = years[0]
    value, flag = series[y]
    if flag in WB_ESTIMATE_FLAGS:
        return y, value, "estimated", f"provider marks observation status {flag!r}"
    return y, value, "sourced", ""


def build(cache: Path, roster_ids: list[str], sources: dict) -> tuple[list[dict], dict]:
    manifest = load_manifest(cache)
    files = manifest["files"]
    lo = sources["window"]["min_year"]
    hi = sources["window"]["max_year"]
    roster = set(roster_ids)
    rows: list[dict] = []
    provenance = {"format": 1, "window": sources["window"], "indicators": {}}

    for ind in sources["indicators"]:
        prov_id = ind["provider"]
        prov = sources["providers"][prov_id]
        data_name = f"{prov_id}__{ind['code']}__data.json"
        if data_name not in files:
            raise BuildError(f"{data_name} not in cache manifest; refetch")
        entry = files[data_name]
        body = (cache / data_name).read_bytes()
        retrieved = entry["retrieved_utc"][:10]
        retrieval_year = int(retrieved[:4])
        if prov_id == "worldbank_wdi":
            series = wb_series(body, roster)
        elif prov_id == "imf_weo":
            series = imf_series(body, ind["code"], roster)
        else:
            raise BuildError(f"unknown provider {prov_id}")

        license_id = ind.get("license", prov["license"])
        meta = {}
        meta_name = f"{prov_id}__{ind['code']}__meta.json"
        if meta_name in files:
            meta = wb_metadata((cache / meta_name).read_bytes())

        counts = {"sourced": 0, "estimated": 0, "missing": 0}
        for iso3 in roster_ids:
            s = series.get(iso3, {})
            pick = choose(s, lo, hi, prov_id, retrieval_year,
                          bool(prov.get("estimate_from_retrieval_year")))
            row = {"iso3": iso3, "indicator": ind["id"], "unit": ind["unit"],
                   "provider": prov_id, "source_code": ind["code"],
                   "license": license_id, "retrieved": retrieved}
            if pick is None:
                older = sorted((y for y in s if y < lo), reverse=True)
                note = (f"latest observation {older[0]} is older than {lo}" if older
                        else "provider publishes no value for this country")
                row.update(value="", year="", status="missing", note=note)
            else:
                year, value, status, note = pick
                if not (ind["min"] <= value <= ind["max"]):
                    # A published value that cannot be true for this unit
                    # (a negative debt ratio, a tax take of 61,000 percent of
                    # GDP) is a provider error. It is not corrected or
                    # rescaled here; it is recorded as missing, with the raw
                    # number kept in the note so the rejection is traceable.
                    row.update(value="", year="", status="missing",
                               note=(f"rejected: provider value {fmt_value(value)} for {year} "
                                     f"is outside the plausible range [{ind['min']}, {ind['max']}]"))
                    counts["missing"] += 1
                    rows.append(row)
                    continue
                row.update(value=fmt_value(value), year=str(year), status=status, note=note)
            counts[row["status"]] += 1
            rows.append(row)

        provenance["indicators"][ind["id"]] = {
            "category": ind["category"],
            "provider": prov["name"],
            "source_code": ind["code"],
            "unit": ind["unit"],
            "license": license_id,
            "license_url": prov["license_url"],
            "citation": prov["citation"] + (f"; upstream {ind['upstream']}" if "upstream" in ind else ""),
            "url": entry["url"],
            "sha256": entry["sha256"],
            "retrieved_utc": entry["retrieved_utc"],
            "counts": counts,
            **({"metadata": meta} if meta else {}),
        }
    return rows, provenance


def write_outputs(out: Path, rows: list[dict], provenance: dict) -> None:
    out.mkdir(parents=True, exist_ok=True)
    with (out / "indicators.csv").open("w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=COLUMNS, lineterminator="\n")
        writer.writeheader()
        for row in sorted(rows, key=lambda r: (r["iso3"], r["indicator"])):
            writer.writerow(row)
    with (out / "provenance.json").open("w", encoding="utf-8", newline="\n") as handle:
        handle.write(json.dumps(provenance, indent=2, sort_keys=True, ensure_ascii=False) + "\n")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--cache", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=PACK)
    ap.add_argument("--roster", type=Path, default=ROSTER)
    ap.add_argument("--sources", type=Path, default=SOURCES)
    args = ap.parse_args(argv)
    try:
        sources = json.loads(args.sources.read_text(encoding="utf-8"))
        roster_ids = read_roster(args.roster)
        rows, provenance = build(args.cache, roster_ids, sources)
    except BuildError as exc:
        print(f"build_stats: {exc}", file=sys.stderr)
        return 1
    write_outputs(args.out, rows, provenance)
    for ind_id, info in provenance["indicators"].items():
        c = info["counts"]
        print(f"{ind_id:34s} sourced {c['sourced']:3d}  estimated {c['estimated']:3d}  missing {c['missing']:3d}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
