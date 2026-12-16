#!/usr/bin/env python3
"""Download gbOpen full-resolution GeoJSON and convert to compact .gsgb packs.

Uses gjDownloadURL only (never simplifiedGeometryGeoJSON).
Coordinates are quantized to int32 WGS84 degrees * 1e7 (no geometry simplification).
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
import time
import urllib.error
import urllib.request
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor, as_completed
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

try:
    import orjson

    def loads_json(data: bytes) -> Any:
        return orjson.loads(data)

except ImportError:  # pragma: no cover

    def loads_json(data: bytes) -> Any:
        return json.loads(data.decode("utf-8"))


CATALOG_ADM0 = "https://www.geoboundaries.org/api/current/gbOpen/ALL/ADM0/"
CATALOG_ADM1 = "https://www.geoboundaries.org/api/current/gbOpen/ALL/ADM1/"

MAGIC = b"GSGB"
VERSION = 1
FLAG_DELTA_E7 = 1
COORD_SCALE = 10_000_000
# Keep each pack under GitHub's soft warning / well under the 100 MiB hard limit.
MAX_PACK_BYTES = 45 * 1024 * 1024
HARD_PACK_BYTES = 95 * 1024 * 1024

USER_AGENT = "gsg-borders-convert/1.0 (+https://github.com/; geoBoundaries gbOpen fetch)"


def open_url(url: str, timeout: int = 120):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    return urllib.request.urlopen(req, timeout=timeout)


def fetch_json(url: str, retries: int = 5) -> Any:
    last: Exception | None = None
    for attempt in range(retries):
        try:
            with open_url(url, timeout=120) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except Exception as exc:  # noqa: BLE001 — network retries
            last = exc
            time.sleep(2**attempt)
    raise RuntimeError(f"Failed to fetch JSON {url}: {last}")


def download_file(url: str, dest: Path, retries: int = 5) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists() and dest.stat().st_size > 0:
        return
    tmp = dest.with_suffix(dest.suffix + ".part")
    last: Exception | None = None
    for attempt in range(retries):
        try:
            with open_url(url, timeout=300) as resp, tmp.open("wb") as out:
                while True:
                    chunk = resp.read(1024 * 1024)
                    if not chunk:
                        break
                    out.write(chunk)
            tmp.replace(dest)
            return
        except Exception as exc:  # noqa: BLE001
            last = exc
            if tmp.exists():
                tmp.unlink(missing_ok=True)
            time.sleep(min(32, 2**attempt))
    raise RuntimeError(f"Failed to download {url}: {last}")


def write_uvarint(buf: bytearray, value: int) -> None:
    while value > 0x7F:
        buf.append((value & 0x7F) | 0x80)
        value >>= 7
    buf.append(value & 0x7F)


def encode_ring_coords(ring: list[Any]) -> bytes:
    n = len(ring)
    if n < 2:
        raise ValueError("ring too short")
    out = bytearray()
    out += struct.pack("<I", n)
    lon0 = int(round(float(ring[0][0]) * COORD_SCALE))
    lat0 = int(round(float(ring[0][1]) * COORD_SCALE))
    out += struct.pack("<ii", lon0, lat0)
    prev_lon, prev_lat = lon0, lat0
    append = out.append
    for i in range(1, n):
        p = ring[i]
        lon_i = int(round(float(p[0]) * COORD_SCALE))
        lat_i = int(round(float(p[1]) * COORD_SCALE))
        dlon = lon_i - prev_lon
        dlat = lat_i - prev_lat
        # zigzag
        zlon = (dlon << 1) ^ (dlon >> 31)
        zlat = (dlat << 1) ^ (dlat >> 31)
        while zlon > 0x7F:
            append((zlon & 0x7F) | 0x80)
            zlon >>= 7
        append(zlon & 0x7F)
        while zlat > 0x7F:
            append((zlat & 0x7F) | 0x80)
            zlat >>= 7
        append(zlat & 0x7F)
        prev_lon, prev_lat = lon_i, lat_i
    return bytes(out)


def encode_geometry_rings(geom: dict[str, Any]) -> list[bytes]:
    gtype = geom.get("type")
    coords = geom.get("coordinates")
    rings: list[bytes] = []
    if gtype == "Polygon":
        for ring in coords:
            if len(ring) >= 2:
                rings.append(encode_ring_coords(ring))
    elif gtype == "MultiPolygon":
        for poly in coords:
            for ring in poly:
                if len(ring) >= 2:
                    rings.append(encode_ring_coords(ring))
    else:
        raise ValueError(f"Unsupported geometry type: {gtype}")
    return rings


@dataclass
class RegionData:
    region_id: str
    name: str
    rings: list[bytes]


@dataclass
class CountryData:
    iso: str
    name: str
    country_rings: list[bytes] = field(default_factory=list)
    regions: list[RegionData] = field(default_factory=list)

    def encoded_size_estimate(self) -> int:
        n = 64 + len(self.name) + 3
        n += sum(len(r) for r in self.country_rings)
        for region in self.regions:
            n += 64 + len(region.region_id) + len(region.name)
            n += sum(len(r) for r in region.rings)
        return n


class StringTable:
    def __init__(self) -> None:
        self._data = bytearray()
        self._index: dict[str, int] = {}

    def add(self, s: str) -> int:
        if s in self._index:
            return self._index[s]
        off = len(self._data)
        encoded = s.encode("utf-8")
        if len(encoded) > 65535:
            raise ValueError("string too long")
        self._data += struct.pack("<H", len(encoded))
        self._data += encoded
        self._index[s] = off
        return off

    def bytes(self) -> bytes:
        return bytes(self._data)


def encode_country_block(country: CountryData, strings: StringTable) -> bytes:
    if len(country.iso) != 3:
        raise ValueError(f"ISO must be 3 chars, got {country.iso!r}")
    out = bytearray()
    out += country.iso.encode("ascii")
    out += struct.pack("<I", strings.add(country.name))
    out += struct.pack("<I", len(country.country_rings))
    out += struct.pack("<I", len(country.regions))
    for ring in country.country_rings:
        out += ring
    for region in country.regions:
        out += struct.pack("<I", strings.add(region.region_id))
        out += struct.pack("<I", strings.add(region.name))
        out += struct.pack("<I", len(region.rings))
        for ring in region.rings:
            out += ring
    return bytes(out)


def write_pack(path: Path, countries: list[CountryData]) -> dict[str, Any]:
    strings = StringTable()
    blocks = [encode_country_block(c, strings) for c in countries]
    string_bytes = strings.bytes()
    region_count = sum(len(c.regions) for c in countries)
    header = bytearray()
    header += MAGIC
    header += struct.pack("<HH", VERSION, FLAG_DELTA_E7)
    header += struct.pack("<I", len(countries))
    header += struct.pack("<I", region_count)
    header += struct.pack("<I", len(string_bytes))
    payload = bytes(header) + string_bytes + b"".join(blocks)
    path.write_bytes(payload)
    return {
        "path": path.name,
        "bytes": len(payload),
        "countries": len(countries),
        "regions": region_count,
        "isos": [c.iso for c in countries],
    }


def convert_one_country(args: tuple[dict[str, Any], dict[str, Any] | None, str, str]) -> dict[str, Any]:
    """Worker: convert one ISO. Returns a picklable dict."""
    meta, adm1_meta, adm0_path, adm1_path = args
    iso = meta["boundaryISO"]
    t0 = time.time()
    gj = loads_json(Path(adm0_path).read_bytes())
    features = gj.get("features") or []
    if not features:
        raise ValueError(f"no features in {adm0_path}")
    name = meta.get("boundaryName") or features[0]["properties"].get("shapeName") or iso
    rings: list[bytes] = []
    for feat in features:
        rings.extend(encode_geometry_rings(feat["geometry"]))
    if not rings:
        raise ValueError(f"no rings for {iso}")

    regions: list[dict[str, Any]] = []
    if adm1_meta is not None:
        gj1 = loads_json(Path(adm1_path).read_bytes())
        for feat in gj1.get("features") or []:
            props = feat.get("properties") or {}
            region_id = str(props.get("shapeID") or props.get("shapeISO") or "")
            region_name = str(props.get("shapeName") or region_id or "unnamed")
            rr = encode_geometry_rings(feat["geometry"])
            if not rr:
                continue
            regions.append({"id": region_id, "name": region_name, "rings": rr})

    country = CountryData(
        iso=iso,
        name=str(name),
        country_rings=rings,
        regions=[RegionData(r["id"], r["name"], r["rings"]) for r in regions],
    )
    elapsed = time.time() - t0
    return {
        "iso": iso,
        "name": str(name),
        "country_rings": rings,
        "regions": regions,
        "bytes": country.encoded_size_estimate(),
        "elapsed": elapsed,
        "adm0_meta": {
            "source": str(meta.get("boundarySource") or ""),
            "license": str(meta.get("boundaryLicense") or ""),
            "url": str(meta.get("gjDownloadURL") or ""),
        },
        "adm1_meta": None
        if adm1_meta is None
        else {
            "source": str(adm1_meta.get("boundarySource") or ""),
            "license": str(adm1_meta.get("boundaryLicense") or ""),
            "url": str(adm1_meta.get("gjDownloadURL") or ""),
        },
    }


def country_from_result(res: dict[str, Any]) -> CountryData:
    return CountryData(
        iso=res["iso"],
        name=res["name"],
        country_rings=res["country_rings"],
        regions=[
            RegionData(r["id"], r["name"], r["rings"]) for r in res["regions"]
        ],
    )


def split_country_for_size(country: CountryData) -> list[CountryData]:
    """Split a huge country into multiple packable chunks (ADM0 first, then region batches)."""
    chunks: list[CountryData] = []
    base = CountryData(iso=country.iso, name=country.name, country_rings=list(country.country_rings), regions=[])
    if base.encoded_size_estimate() > HARD_PACK_BYTES:
        # Extremely dense ADM0: emit alone anyway (caller may warn).
        chunks.append(base)
        base = CountryData(iso=country.iso, name=country.name, country_rings=[], regions=[])
    else:
        chunks.append(base)

    batch = CountryData(iso=country.iso, name=country.name, country_rings=[], regions=[])
    for region in country.regions:
        trial = CountryData(
            iso=country.iso,
            name=country.name,
            country_rings=[],
            regions=batch.regions + [region],
        )
        if batch.regions and trial.encoded_size_estimate() > MAX_PACK_BYTES:
            chunks.append(batch)
            batch = CountryData(iso=country.iso, name=country.name, country_rings=[], regions=[region])
        else:
            batch.regions.append(region)
            if batch.encoded_size_estimate() > MAX_PACK_BYTES and len(batch.regions) == 1:
                # Single region still oversized — emit alone.
                chunks.append(batch)
                batch = CountryData(iso=country.iso, name=country.name, country_rings=[], regions=[])
    if batch.regions:
        chunks.append(batch)
    # Drop empty leading chunk if ADM0 was already emitted and somehow empty.
    return [c for c in chunks if c.country_rings or c.regions]


def load_catalog(path: Path | None, url: str) -> list[dict[str, Any]]:
    if path and path.exists():
        return json.loads(path.read_text(encoding="utf-8"))
    return fetch_json(url)


def write_attribution(path: Path, snapshot: str, rows: list[dict[str, str]]) -> None:
    lines = [
        "# Border data attribution",
        "",
        "Political administrative boundaries in this directory are derived from",
        "**geoBoundaries gbOpen** full-resolution single-country GeoJSON downloads",
        f"(API catalog `current`, snapshot `{snapshot}`).",
        "",
        "## Citation",
        "",
        "Runfola, D., et al. (2020). geoBoundaries: A global database of political",
        "administrative boundaries. *PLOS ONE*, 15(4), e0231866.",
        "https://doi.org/10.1371/journal.pone.0231866",
        "",
        "Catalog endpoints used:",
        "",
        f"- ADM0: {CATALOG_ADM0}",
        f"- ADM1: {CATALOG_ADM1}",
        "",
        "Only `gjDownloadURL` full-resolution files were ingested. Simplified",
        "(`simplifiedGeometryGeoJSON`) and CGAZ global composites were not used.",
        "GADM was not used (redistribution forbidden).",
        "",
        "## License summary (this snapshot)",
        "",
        "Licenses vary by country and level. See the table below for each file.",
        "",
        "**Share-alike / copyleft** (ODbL and CC BY-SA rows): downstream products",
        "that include these geometries must respect share-alike / ODbL terms.",
        "",
        "**Attribution required** for non–public-domain rows (CC BY variants,",
        "Open Government licences, national attribution licences, etc.).",
        "",
        "**Public domain / CC0 / PDDL** rows still benefit from citing geoBoundaries",
        "(Runfola et al. 2020) as the aggregator.",
        "",
        "## Per-source records",
        "",
        "| ISO | Level | Source name | License | Download URL |",
        "| --- | --- | --- | --- | --- |",
    ]
    for row in sorted(rows, key=lambda r: (r["iso"], r["level"])):
        src = row["source"].replace("|", "\\|")
        lic = row["license"].replace("|", "\\|")
        lines.append(
            f"| {row['iso']} | {row['level']} | {src} | {lic} | {row['url']} |"
        )
    lines.append("")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw-dir", type=Path, default=Path("/tmp/gb_raw"))
    ap.add_argument("--meta-dir", type=Path, default=Path("/tmp/gb_meta"))
    ap.add_argument("--out-dir", type=Path, required=True)
    ap.add_argument("--download-workers", type=int, default=12)
    ap.add_argument("--convert-workers", type=int, default=max(1, (os_cpu_count() or 4) - 1))
    ap.add_argument("--skip-download", action="store_true")
    ap.add_argument("--only-convert", action="store_true")
    args = ap.parse_args()

    out_dir: Path = args.out_dir
    packs_dir = out_dir / "packs"
    packs_dir.mkdir(parents=True, exist_ok=True)

    adm0_meta = load_catalog(args.meta_dir / "ADM0.json", CATALOG_ADM0)
    adm1_meta = load_catalog(args.meta_dir / "ADM1.json", CATALOG_ADM1)
    args.meta_dir.mkdir(parents=True, exist_ok=True)
    (args.meta_dir / "ADM0.json").write_text(json.dumps(adm0_meta), encoding="utf-8")
    (args.meta_dir / "ADM1.json").write_text(json.dumps(adm1_meta), encoding="utf-8")

    sample_url = adm0_meta[0]["gjDownloadURL"]
    snapshot = sample_url.split("/snapshots/")[1].split("/")[0]

    downloads: list[tuple[str, Path]] = []
    for meta in adm0_meta:
        iso = meta["boundaryISO"]
        url = meta["gjDownloadURL"]
        if "simplified" in url:
            raise RuntimeError(f"refusing simplified URL for {iso}: {url}")
        downloads.append((url, args.raw_dir / "ADM0" / f"{iso}.geojson"))
    adm1_by_iso = {m["boundaryISO"]: m for m in adm1_meta}
    for meta in adm1_meta:
        iso = meta["boundaryISO"]
        url = meta["gjDownloadURL"]
        if "simplified" in url:
            raise RuntimeError(f"refusing simplified URL for {iso}: {url}")
        downloads.append((url, args.raw_dir / "ADM1" / f"{iso}.geojson"))

    if not args.skip_download and not args.only_convert:
        print(f"Downloading {len(downloads)} full-resolution GeoJSON files...", flush=True)
        failed: list[str] = []

        def job(item: tuple[str, Path]) -> tuple[str, Path, str | None]:
            url, dest = item
            try:
                download_file(url, dest)
                return url, dest, None
            except Exception as exc:  # noqa: BLE001
                return url, dest, str(exc)

        done = 0
        with ThreadPoolExecutor(max_workers=args.download_workers) as pool:
            futs = [pool.submit(job, d) for d in downloads]
            for fut in as_completed(futs):
                url, dest, err = fut.result()
                done += 1
                if err:
                    failed.append(f"{dest.name}: {err}")
                    print(f"[{done}/{len(downloads)}] FAIL {dest.name}: {err}", flush=True)
                elif done % 25 == 0 or done == len(downloads):
                    print(f"[{done}/{len(downloads)}] ok", flush=True)
        if failed:
            print("Download failures:", file=sys.stderr)
            for line in failed:
                print(" ", line, file=sys.stderr)
            return 1

    print(
        f"Converting {len(adm0_meta)} countries with {args.convert_workers} workers...",
        flush=True,
    )
    work: list[tuple[dict[str, Any], dict[str, Any] | None, str, str]] = []
    for meta in sorted(adm0_meta, key=lambda m: m["boundaryISO"]):
        iso = meta["boundaryISO"]
        adm1 = adm1_by_iso.get(iso)
        work.append(
            (
                meta,
                adm1,
                str(args.raw_dir / "ADM0" / f"{iso}.geojson"),
                str(args.raw_dir / "ADM1" / f"{iso}.geojson"),
            )
        )

    results: list[dict[str, Any]] = []
    invalid: list[str] = []
    done = 0
    with ProcessPoolExecutor(max_workers=args.convert_workers) as pool:
        futs = {pool.submit(convert_one_country, w): w[0]["boundaryISO"] for w in work}
        for fut in as_completed(futs):
            iso = futs[fut]
            done += 1
            try:
                res = fut.result()
                results.append(res)
                print(
                    f"[{done}/{len(work)}] {iso} "
                    f"regions={len(res['regions'])} ~{res['bytes']//1024}KiB "
                    f"in {res['elapsed']:.1f}s",
                    flush=True,
                )
            except Exception as exc:  # noqa: BLE001
                invalid.append(f"{iso}: {exc}")
                print(f"[{done}/{len(work)}] FAIL {iso}: {exc}", flush=True)

    if not results:
        print("No countries converted", file=sys.stderr)
        return 1

    results.sort(key=lambda r: r["iso"])
    attribution_rows: list[dict[str, str]] = []
    for res in results:
        attribution_rows.append(
            {
                "iso": res["iso"],
                "level": "ADM0",
                "name": res["name"],
                "source": res["adm0_meta"]["source"],
                "license": res["adm0_meta"]["license"],
                "url": res["adm0_meta"]["url"],
            }
        )
        if res["adm1_meta"] is not None:
            attribution_rows.append(
                {
                    "iso": res["iso"],
                    "level": "ADM1",
                    "name": res["name"],
                    "source": res["adm1_meta"]["source"],
                    "license": res["adm1_meta"]["license"],
                    "url": res["adm1_meta"]["url"],
                }
            )

    # Expand oversized countries into multiple chunks, then bin-pack.
    units: list[CountryData] = []
    for res in results:
        country = country_from_result(res)
        if country.encoded_size_estimate() > MAX_PACK_BYTES:
            units.extend(split_country_for_size(country))
        else:
            units.append(country)

    packs_meta: list[dict[str, Any]] = []
    batch: list[CountryData] = []
    batch_bytes = 0
    pack_idx = 0

    def flush() -> None:
        nonlocal batch, batch_bytes, pack_idx
        if not batch:
            return
        path = packs_dir / f"borders_{pack_idx:03d}.gsgb"
        info = write_pack(path, batch)
        packs_meta.append(info)
        print(
            f"wrote {path.name}: {info['bytes']} bytes, "
            f"{info['countries']} records, {info['regions']} regions",
            flush=True,
        )
        if info["bytes"] > HARD_PACK_BYTES:
            print(f"WARNING: {path.name} exceeds GitHub hard limit", flush=True)
        pack_idx += 1
        batch = []
        batch_bytes = 0

    for unit in units:
        est = unit.encoded_size_estimate()
        if batch and batch_bytes + est > MAX_PACK_BYTES:
            flush()
        batch.append(unit)
        batch_bytes += est
        if batch_bytes > MAX_PACK_BYTES and len(batch) > 1:
            last = batch.pop()
            batch_bytes -= est
            flush()
            batch = [last]
            batch_bytes = est
    flush()

    # Unique country count (ISO), total regions.
    isos = {r["iso"] for r in results}
    total_regions = sum(len(r["regions"]) for r in results)
    total_bytes = sum(p["bytes"] for p in packs_meta)
    manifest = {
        "format": "GSGB",
        "version": VERSION,
        "flags": ["DELTA_E7"],
        "coord_scale": COORD_SCALE,
        "dataset": "geoBoundaries gbOpen",
        "catalog": {"ADM0": CATALOG_ADM0, "ADM1": CATALOG_ADM1},
        "snapshot": snapshot,
        "build_note": (
            "Converted from full-resolution gjDownloadURL GeoJSON; "
            "simplified files not used. Coordinates stored as int32 degrees*1e7 "
            "with delta+zigzag+varint ring encoding. No geometry simplification. "
            "A country may span multiple pack records; the loader merges by ISO."
        ),
        "country_count": len(isos),
        "region_count": total_regions,
        "adm0_catalog_count": len(adm0_meta),
        "adm1_catalog_count": len(adm1_meta),
        "pack_count": len(packs_meta),
        "total_pack_bytes": total_bytes,
        "packs": packs_meta,
        "invalid": invalid,
    }
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")

    lines = [
        "GSGBMANIFEST 1",
        f"snapshot {snapshot}",
        f"coord_scale {COORD_SCALE}",
        f"countries {len(isos)}",
        f"regions {total_regions}",
        f"packs {len(packs_meta)}",
    ]
    for p in packs_meta:
        lines.append(f"pack packs/{p['path']}")
    (out_dir / "manifest.gsgbm").write_text("\n".join(lines) + "\n", encoding="utf-8")

    write_attribution(out_dir / "ATTRIBUTION.md", snapshot, attribution_rows)

    summary = {
        "snapshot": snapshot,
        "countries": len(isos),
        "regions": total_regions,
        "packs": len(packs_meta),
        "bytes": total_bytes,
        "invalid": invalid,
    }
    print(json.dumps(summary, indent=2))
    if invalid:
        print("Invalid/skipped entries:", file=sys.stderr)
        for line in invalid:
            print(" ", line, file=sys.stderr)
    return 0 if not invalid else 1


def os_cpu_count() -> int | None:
    import os

    return os.cpu_count()


if __name__ == "__main__":
    raise SystemExit(main())
