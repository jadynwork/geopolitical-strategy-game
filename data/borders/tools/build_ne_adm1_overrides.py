#!/usr/bin/env python3
"""Build packs/ne_adm1_overrides.gsgb: first-level units from Natural Earth.

Natural Earth 10m admin-1 (states/provinces) is public domain. It is used for
countries where the geoBoundaries gbOpen ADM1 layer in this snapshot is a
different level or is missing real first-level units (Hungary's 23 urban
counties and Budapest, Niger's 8 regions, Oman's 11 governorates, Kyrgyzstan's
regions). Countries not listed here keep their geoBoundaries layers.

The units are written with the same encoder as download_and_convert.py. The
pack is registered as a second `override` line in manifest.gsgbm, so the loaders
replace the ADM1 regions of the listed ISOs only.

    python3 data/borders/tools/build_ne_adm1_overrides.py \\
        --source /tmp/ne/ne_10m_admin_1_states_provinces.geojson \\
        --iso HUN NER OMN KGZ

Source: https://github.com/nvkelso/natural-earth-vector (geojson/ne_10m_admin_1_states_provinces.geojson).
The naturalearthdata.com download is the same data; use either.
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
BORDERS = TOOLS.parent
sys.path.insert(0, str(TOOLS))
import download_and_convert as dc  # noqa: E402

PACK_NAME = "ne_adm1_overrides.gsgb"


def _shoelace(ring):
    total = 0.0
    for (x1, y1), (x2, y2) in zip(ring, ring[1:] + ring[:1]):
        total += x1 * y2 - x2 * y1
    return total / 2.0


def normalized_geometry(geom: dict) -> dict:
    """Outer rings counter-clockwise, holes clockwise.

    load.cpp starts a part at each ring with area >= 0 and treats a ring with
    area < 0 that follows it as a hole. Natural Earth writes the opposite
    (outer clockwise, holes counter-clockwise), which would make every hole a
    separate part and every second outer ring of a multipolygon a hole.
    """
    if geom["type"] == "Polygon":
        polys = [geom["coordinates"]]
    elif geom["type"] == "MultiPolygon":
        polys = geom["coordinates"]
    else:
        raise SystemExit(f"unsupported geometry {geom['type']}")
    out = []
    for poly in polys:
        fixed = []
        for k, ring in enumerate(poly):
            want_ccw = k == 0
            if (_shoelace(ring) >= 0.0) != want_ccw:
                ring = ring[::-1]
            fixed.append(ring)
        out.append(fixed)
    if geom["type"] == "Polygon":
        return {"type": "Polygon", "coordinates": out[0]}
    return {"type": "MultiPolygon", "coordinates": out}
SOURCE_URL = "https://github.com/nvkelso/natural-earth-vector/blob/master/geojson/ne_10m_admin_1_states_provinces.geojson"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", type=Path, required=True)
    ap.add_argument("--iso", nargs="+", required=True)
    args = ap.parse_args()
    isos = sorted(set(args.iso))

    data = json.loads(args.source.read_bytes())
    countries: list[dc.CountryData] = []
    counts: dict[str, int] = {}
    for iso in isos:
        feats = [f for f in data["features"] if (f["properties"].get("adm0_a3") or "") == iso]
        if not feats:
            raise SystemExit(f"{iso}: no Natural Earth admin-1 features")
        regions = []
        seen: set[str] = set()
        for feat in feats:
            props = feat["properties"]
            code = str(props.get("adm1_code") or "")
            if not code or code in seen:
                raise SystemExit(f"{iso}: missing or repeated adm1_code {code!r}")
            seen.add(code)
            rings = dc.encode_geometry_rings(normalized_geometry(feat["geometry"]))
            if not rings:
                raise SystemExit(f"{iso}: {code} has no rings")
            regions.append(dc.RegionData(code, str(props.get("name") or code), rings))
        countries.append(dc.CountryData(iso=iso, name=iso, regions=regions))
        counts[iso] = len(regions)
        print(f"{iso}: {len(regions)} Natural Earth admin-1 units")

    info = dc.write_pack(BORDERS / "packs" / PACK_NAME, countries)
    print(f"wrote packs/{PACK_NAME}: {info['bytes']} bytes")

    mpath = BORDERS / "manifest.gsgbm"
    lines = [l for l in mpath.read_text(encoding="utf-8").splitlines() if l.strip() and l != f"override packs/{PACK_NAME}"]
    lines.append(f"override packs/{PACK_NAME}")
    mpath.write_text("\n".join(lines) + "\n", encoding="utf-8")

    jpath = BORDERS / "manifest.json"
    manifest = json.loads(jpath.read_text(encoding="utf-8"))
    manifest["ne_adm1_overrides"] = {
        "path": PACK_NAME,
        "bytes": info["bytes"],
        "source": "Natural Earth 10m admin-1 states and provinces (public domain)",
        "source_url": SOURCE_URL,
        "retrieved": dt.date.today().isoformat(),
        "reason": "Countries where the gbOpen ADM1 layer is missing real first-level units or is at another level.",
        "countries": [{"iso": i, "units": counts[i]} for i in isos],
    }
    jpath.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("manifest updated; run build_roster.load_adm1 to refresh region_count")
    return 0


if __name__ == "__main__":
    sys.exit(main())
