#!/usr/bin/env python3
"""Build packs/adm1_overrides.gsgb: corrected ADM1 layers for a few countries.

Why: in the committed snapshot several countries' ADM1 features came through
with repeated shapeIDs and names, so separate first-level units were stored as
one unit (Ethiopia's "Oromia" also covered Afar, SNNPR and Gambela; North
Macedonia had 2 of 8 regions). The current geoBoundaries gbOpen release of the
same build (buildDate Dec 12, 2023) has one feature per unit with unique ids.

This tool converts those countries' full-resolution gbOpen ADM1 GeoJSON with the
same encoder as download_and_convert.py, writes one small override pack, and
registers it in the manifest with an `override` line. Loaders replace the ADM1
regions of every ISO in that pack; ADM0 rings and all other countries are left
alone, so the large packs are not rewritten.

Source: the geoBoundaries GitHub release mirror (releaseData/gbOpen), because
the geoboundaries.org API is not reachable from every build machine.

    python3 data/borders/tools/build_adm1_overrides.py --raw-dir /tmp/gb_override \\
        --iso ETH MKD MMR NIC ITA:ADM2 GRC:ADM2 AZE:ADM2 PSE:ADM2 STP:ADM2

ISO:ADM2 is for countries whose gbOpen ADM1 is a statistical grouping and whose
gbOpen ADM2 is the real first level (Italy's 20 regions under 5 NUTS-1 areas).
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import sys
import urllib.request
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
BORDERS = TOOLS.parent
sys.path.insert(0, str(TOOLS))
import download_and_convert as dc  # noqa: E402

MIRROR = "https://media.githubusercontent.com/media/wmgeolab/geoBoundaries/main/releaseData/gbOpen/{iso}/{level}/"
PACK_NAME = "adm1_overrides.gsgb"


def fetch(url: str, dest: Path) -> None:
    if dest.exists() and dest.stat().st_size > 0:
        return
    req = urllib.request.Request(url, headers={"User-Agent": "gsg-borders-overrides/1.0"})
    with urllib.request.urlopen(req, timeout=600) as resp:
        data = resp.read()
    if data.startswith(b"version https://git-lfs"):
        raise SystemExit(f"{url} returned a Git LFS pointer, not data")
    dest.write_bytes(data)


def count_regions_by_iso(manifest_lines: list[str]) -> dict[str, int]:
    """Raw ADM1 record count per ISO in the regular packs (duplicates counted)."""
    sys.path.insert(0, str(BORDERS.parents[0] / "world" / "roster" / "tools"))
    import build_roster as br  # noqa: E402

    counts: dict[str, int] = {}
    for line in manifest_lines:
        if not line.startswith("pack "):
            continue
        buf = (BORDERS / line.split(None, 1)[1].strip()).read_bytes()
        pos = 8
        country_count = br._u32(buf, pos)
        pos += 8
        string_bytes = br._u32(buf, pos)
        pos += 4 + string_bytes
        for _ in range(country_count):
            iso = buf[pos : pos + 3].decode("ascii")
            pos += 7
            rings = br._u32(buf, pos)
            pos += 4
            adm1 = br._u32(buf, pos)
            pos += 4
            for _ in range(rings):
                pos = skip_ring(buf, pos, br)
            for _ in range(adm1):
                pos += 8
                k = br._u32(buf, pos)
                pos += 4
                for _ in range(k):
                    pos = skip_ring(buf, pos, br)
            counts[iso] = counts.get(iso, 0) + adm1
    return counts


def skip_ring(buf: bytes, pos: int, br) -> int:
    count = br._u32(buf, pos)
    pos += 12
    for _ in range(1, count):
        _, pos = br._uvarint(buf, pos)
        _, pos = br._uvarint(buf, pos)
    return pos


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw-dir", type=Path, required=True)
    ap.add_argument(
        "--iso",
        nargs="+",
        required=True,
        help="ISO3, or ISO3:ADM2 where gbOpen's ADM2 layer is the country's real first-level division",
    )
    args = ap.parse_args()
    args.raw_dir.mkdir(parents=True, exist_ok=True)
    wanted = {}
    for item in args.iso:
        iso, _, level = item.partition(":")
        wanted[iso] = level or "ADM1"
    isos = sorted(wanted)

    countries: list[dc.CountryData] = []
    sources = []
    for iso in isos:
        level = wanted[iso]
        base = MIRROR.format(iso=iso, level=level)
        meta_path = args.raw_dir / f"{iso}-{level}-metaData.json"
        gj_path = args.raw_dir / f"{iso}-{level}.geojson"
        fetch(base + f"geoBoundaries-{iso}-{level}-metaData.json", meta_path)
        fetch(base + f"geoBoundaries-{iso}-{level}.geojson", gj_path)
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        gj = json.loads(gj_path.read_bytes())
        regions = []
        seen = set()
        for feat in gj.get("features") or []:
            props = feat.get("properties") or {}
            rid = str(props.get("shapeID") or "")
            if not rid or rid in seen:
                raise SystemExit(f"{iso}: missing or repeated shapeID {rid!r}")
            seen.add(rid)
            rings = dc.encode_geometry_rings(feat["geometry"])
            if not rings:
                raise SystemExit(f"{iso}: {rid} has no rings")
            regions.append(dc.RegionData(rid, str(props.get("shapeName") or rid), rings))
        if int(meta.get("admUnitCount", len(regions))) != len(regions):
            raise SystemExit(f"{iso}: {len(regions)} features but admUnitCount {meta.get('admUnitCount')}")
        countries.append(dc.CountryData(iso=iso, name=str(meta.get("boundaryName") or iso), regions=regions))
        sources.append(
            {
                "iso": iso,
                "level": level,
                "units": len(regions),
                "source": meta.get("boundarySource", ""),
                "license": meta.get("boundaryLicense", ""),
                "license_source": meta.get("licenseSource", ""),
                "build_date": meta.get("buildDate", ""),
                "boundary_id": meta.get("boundaryID", ""),
                "url": base + f"geoBoundaries-{iso}-{level}.geojson",
            }
        )
        print(f"{iso}: {len(regions)} units from gbOpen {level}")

    info = dc.write_pack(BORDERS / "packs" / PACK_NAME, countries)
    print(f"wrote packs/{PACK_NAME}: {info['bytes']} bytes")

    # Manifest: one override line, region total after the override.
    mpath = BORDERS / "manifest.gsgbm"
    lines = mpath.read_text(encoding="utf-8").splitlines()
    counts = count_regions_by_iso(lines)
    total = sum(counts.values()) - sum(counts.get(i, 0) for i in isos) + sum(len(c.regions) for c in countries)
    out = []
    for line in lines:
        if line.startswith("override "):
            continue
        if line.startswith("regions "):
            line = f"regions {total}"
        out.append(line)
    out.append(f"override packs/{PACK_NAME}")
    mpath.write_text("\n".join(out) + "\n", encoding="utf-8")

    jpath = BORDERS / "manifest.json"
    manifest = json.loads(jpath.read_text(encoding="utf-8"))
    manifest["region_count"] = total
    manifest["adm1_overrides"] = {
        "path": PACK_NAME,
        "bytes": info["bytes"],
        "retrieved": dt.date.today().isoformat(),
        "reason": (
            "level ADM1: snapshot features merged separate first-level units under one label. "
            "level ADM2: gbOpen ADM1 for that country is a statistical grouping, and gbOpen ADM2 is the real first-level division."
        ),
        "countries": sources,
    }
    jpath.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"manifest regions {total}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
