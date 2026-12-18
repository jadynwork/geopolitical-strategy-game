#!/usr/bin/env python3
"""Map the ADM1 units of data/borders override packs onto existing sim regions.

When data/borders gains an `override` pack (see
data/borders/tools/build_adm1_overrides.py), the listed countries get new or
reshaped ADM1 units. Each new unit joins the sim region whose old unit contains
the new unit's centroid (nearest old centroid if none does). The old unit was the
merged shape of the new ones, so every sim region keeps the same ground and the
same population: no number in regions.gsd changes.

pop_weight is left empty for a unit whose shape changed, because the GHS-POP
weight for the new shape was not computed (the raster is not in the repo).
build_roster.py recomputes it from the cache.

    python3 data/world/roster/tools/apply_adm1_overrides.py --write
"""
from __future__ import annotations

import argparse
import csv
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROSTER = TOOLS.parent
DATA = ROSTER.parents[1]
sys.path.insert(0, str(TOOLS))
import build_roster as br  # noqa: E402

FIELDS = ["iso3", "region_id", "adm1_id", "adm1_name", "area_km2", "pop_weight"]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--write", action="store_true")
    ap.add_argument(
        "--capitals",
        type=Path,
        help="Natural Earth ne_110m_populated_places.geojson (public domain); names a renamed capital region for the capital's unit",
    )
    args = ap.parse_args()

    manifest = (DATA / "borders" / "manifest.gsgbm").read_text(encoding="utf-8").splitlines()
    override_packs = [DATA / "borders" / l.split(None, 1)[1].strip() for l in manifest if l.startswith("override ")]
    if not override_packs:
        print("no override pack in data/borders/manifest.gsgbm")
        return 0
    new_units = {}
    for pack in override_packs:
        new_units.update(br._read_adm1_packs([pack]))
    old_units = br.load_adm1(DATA / "borders", apply_overrides=False)

    path = ROSTER / "observed" / "region_members.csv"
    rows = list(csv.DictReader(path.open(encoding="utf-8")))
    region_of = {r["adm1_id"]: r["region_id"] for r in rows}
    old_row = {r["adm1_id"]: r for r in rows}
    # Already applied: the CSV holds exactly the override unit ids. Re-mapping
    # those would read the corrected rows as the old shapes, so skip them.
    for iso in list(new_units):
        if {r["adm1_id"] for r in rows if r["iso3"] == iso} == {u["id"] for u in new_units[iso]}:
            print(f"{iso}: already applied")
            del new_units[iso]
    out = [r for r in rows if r["iso3"] not in new_units]
    for iso, units in sorted(new_units.items()):
        olds = old_units.get(iso, [])
        if not olds:
            print(f"{iso}: no regular-pack units; skipped")
            out.extend(r for r in rows if r["iso3"] == iso)
            continue
        for unit in sorted(units, key=lambda u: u["id"]):
            prev = old_row.get(unit["id"])
            same_shape = prev is not None and abs(float(prev["area_km2"]) - unit["area"]) <= 0.01 * max(unit["area"], 1.0)
            host = None
            if same_shape:
                host = next(o for o in olds if o["id"] == unit["id"])
            for old in olds if host is None else []:
                if br.unit_contains(old, unit["lon"], unit["lat"]):
                    host = old
                    break
            how = "same unit" if same_shape else "contains"
            if host is None:
                host = min(olds, key=lambda o: (br.hav(unit["lon"], unit["lat"], o["lon"], o["lat"]), o["id"]))
                how = "nearest"
            out.append(
                {
                    "iso3": iso,
                    "region_id": region_of[host["id"]],
                    "adm1_id": unit["id"],
                    "adm1_name": unit["name"],
                    "area_km2": f"{unit['area']:.3f}",
                    "pop_weight": prev["pop_weight"] if same_shape else "",
                }
            )
            print(f"{iso} {unit['name']:40s} -> {region_of[host['id']]} ({how})")
    renames = rename_regions(out, set(new_units), new_units, load_capitals(args.capitals))
    for r in out:
        r["region_id"] = renames.get(r["region_id"], r["region_id"])
    out.sort(key=lambda r: (r["iso3"], r["region_id"], r["adm1_id"]))
    if args.write and renames:
        apply_renames(renames, out)
    if args.write:
        with path.open("w", encoding="utf-8", newline="") as fh:
            w = csv.DictWriter(fh, fieldnames=FIELDS)
            w.writeheader()
            w.writerows(out)
        print(f"wrote {path} ({len(out)} units)")
    else:
        print("dry run; pass --write")
    return 0


def load_capitals(path: Path | None) -> dict[str, tuple[float, float]]:
    if path is None:
        return {}
    import json

    data = json.loads(path.read_text(encoding="utf-8"))
    out = {}
    for f in data["features"]:
        p = f["properties"]
        if str(p.get("FEATURECLA", "")).startswith("Admin-0 capital"):
            lon, lat = f["geometry"]["coordinates"][:2]
            out[p["ADM0_A3"]] = (lon, lat)
    return out


def rename_regions(rows: list[dict], isos: set[str], units: dict, capitals: dict) -> dict[str, str]:
    """Rename a sim region whose name is the name of a unit that now sits in a
    different region: the old snapshot label was on the wrong shape (Ethiopia's
    "Somali" unit was the Afar shape). The id follows. The new name is the unit
    holding the national capital when the region has it, otherwise the largest
    unit. Returns {old_id: new_id}."""
    cap_unit = {}
    for iso in isos:
        point = capitals.get(iso)
        if point is None:
            continue
        for u in units.get(iso, []):
            if br.unit_contains(u, point[0], point[1]):
                cap_unit[iso] = u["id"]
                break
    text = (ROSTER / "regions.gsd").read_text(encoding="utf-8")
    names = {}
    for block in text.split("[region]")[1:]:
        fields = dict(
            (k.strip(), v.strip()) for k, _, v in (line.partition("=") for line in block.splitlines() if "=" in line)
        )
        names[fields["id"]] = fields["name"]
    renames: dict[str, str] = {}
    by_region: dict[str, list[dict]] = {}
    for r in rows:
        if r["iso3"] in isos:
            by_region.setdefault(r["region_id"], []).append(r)
    used = set(names)
    region_of_name: dict[tuple[str, str], set[str]] = {}
    for rid, members in by_region.items():
        for m in members:
            region_of_name.setdefault((m["iso3"], m["adm1_name"].strip()), set()).add(rid)
    for rid, members in sorted(by_region.items()):
        label = names[rid].split(" / ")[0].strip()
        holders = region_of_name.get((members[0]["iso3"], label), set())
        # Keep the name unless it is the name of a unit that now sits in another
        # region (the label was on the wrong shape). Statistical group names such
        # as Italy's "Centro" or Palestine's "West Bank" are kept.
        if not holders or rid in holders:
            continue
        big = max(members, key=lambda m: (m["adm1_id"] == cap_unit.get(m["iso3"]), float(m["area_km2"]), m["adm1_id"]))
        new_id = f"{members[0]['iso3']}_{br.slugify(big['adm1_name'])}"
        n = 2
        while new_id in used:
            new_id = f"{members[0]['iso3']}_{br.slugify(big['adm1_name'])}_{n}"
            n += 1
        used.add(new_id)
        renames[rid] = new_id
        CHOSEN_NAME[new_id] = big["adm1_name"].strip()
        print(f"rename {rid} ({names[rid]}) -> {new_id} ({big['adm1_name'].strip()})")
    return renames


CHOSEN_NAME: dict[str, str] = {}


def apply_renames(renames: dict[str, str], rows: list[dict]) -> None:
    for fname in ("regions.gsd", "countries.gsd"):
        path = ROSTER / fname
        lines = path.read_text(encoding="utf-8").split("\n")
        cur_new = None
        for i, line in enumerate(lines):
            key, sep, value = line.partition(" = ")
            if not sep:
                continue
            if key in ("id", "capital_region") and value in renames:
                cur_new = renames[value] if key == "id" else cur_new
                lines[i] = f"{key} = {renames[value]}"
            elif key == "name" and fname == "regions.gsd" and cur_new is not None:
                lines[i] = f"name = {CHOSEN_NAME[cur_new]}"
                cur_new = None
            elif key == "id":
                cur_new = None
        path.write_text("\n".join(lines), encoding="utf-8")
    stats = ROSTER / "observed" / "national_statistics.csv"
    with stats.open(encoding="utf-8") as fh:
        reader = csv.DictReader(fh)
        fields = reader.fieldnames
        srows = list(reader)
    for r in srows:
        r["capital_region"] = renames.get(r["capital_region"], r["capital_region"])
    with stats.open("w", encoding="utf-8", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=fields)
        w.writeheader()
        w.writerows(srows)


if __name__ == "__main__":
    sys.exit(main())
