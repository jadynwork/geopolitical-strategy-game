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
    renames = rename_regions(out, set(new_units))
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


def rename_regions(rows: list[dict], isos: set[str]) -> dict[str, str]:
    """Old snapshot labels were wrong on some shapes (Ethiopia's "Somali" unit was
    the Afar shape). A sim region whose name matches none of its units is renamed
    for its largest unit; its id follows. Returns {old_id: new_id}."""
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
    for rid, members in sorted(by_region.items()):
        if any(m["adm1_name"].strip() == names[rid].split(" / ")[0].strip() for m in members):
            continue
        big = max(members, key=lambda m: (float(m["area_km2"]), m["adm1_id"]))
        new_id = f"{members[0]['iso3']}_{br.slugify(big['adm1_name'])}"
        n = 2
        while new_id in used:
            new_id = f"{members[0]['iso3']}_{br.slugify(big['adm1_name'])}_{n}"
            n += 1
        used.add(new_id)
        renames[rid] = new_id
        print(f"rename {rid} ({names[rid]}) -> {new_id} ({big['adm1_name'].strip()})")
    return renames


def apply_renames(renames: dict[str, str], rows: list[dict]) -> None:
    name_of = {}
    for r in rows:
        if r["region_id"] in renames.values():
            cur = name_of.get(r["region_id"])
            if cur is None or float(r["area_km2"]) > cur[0]:
                name_of[r["region_id"]] = (float(r["area_km2"]), r["adm1_name"].strip())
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
                lines[i] = f"name = {name_of[cur_new][1]}"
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
