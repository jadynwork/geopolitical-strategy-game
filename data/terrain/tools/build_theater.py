#!/usr/bin/env python3
"""Build a regional "theater" terrain pack from open satellite and elevation data.

A theater is a square window (default 48 km) around a point where the map
zooms down to sector level. Each pack holds:

* colour: Sentinel-2 L2A true-colour (TCI, 10 m) from the AWS open-data
  bucket ``sentinel-cogs`` (Copernicus Sentinel data, free and open licence,
  attribution required). One acquisition date is chosen for the whole window
  so neighbouring MGRS tiles do not show seams.
* height: AWS Terrain Tiles (Terrarium PNG, zoom 12, ~30 m), reprojected from
  Web Mercator to the theater's lat/lon grid.

Output goes to ``data/terrain/theaters/<id>/`` as ``color.dds`` (BC1),
``height.dds`` (R16 metres + 32768 offset) and ``theater.json``.

Usage::

    python3 -I build_theater.py --id gao --name "Gao, Mali" \
        --lat 16.27 --lon -0.04 --size-km 48 --months 2023-11..2024-03

Needs numpy, pillow, rasterio, mgrs (tool-side only; the game reads the
output with its own loader).
"""

from __future__ import annotations

import argparse
import io
import json
import math
import os
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dds  # noqa: E402

S2_BUCKET = "https://sentinel-cogs.s3.us-west-2.amazonaws.com"
S2_PREFIX = "sentinel-s2-l2a-cogs"
TERRAIN_URL = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png"


def http_get(url: str, cache: Path | None = None) -> bytes:
    if cache is not None and cache.exists():
        return cache.read_bytes()
    req = urllib.request.Request(url, headers={"User-Agent": "gsg-terrain-tool"})
    with urllib.request.urlopen(req, timeout=120) as r:
        data = r.read()
    if cache is not None:
        cache.parent.mkdir(parents=True, exist_ok=True)
        cache.write_bytes(data)
    return data


def s3_list_prefixes(prefix: str) -> list[str]:
    import re

    url = f"{S2_BUCKET}/?list-type=2&prefix={prefix}&delimiter=/"
    text = http_get(url).decode()
    return [p for p in re.findall(r"<Prefix>([^<]*)</Prefix>", text) if p != prefix]


def window_bounds(lat: float, lon: float, size_km: float):
    half_lat = size_km * 0.5 / 111.32
    half_lon = size_km * 0.5 / (111.32 * math.cos(math.radians(lat)))
    return lon - half_lon, lat - half_lat, lon + half_lon, lat + half_lat


def _tile_in_zone(lat: float, lon: float, zone: int) -> str | None:
    from pyproj import Transformer

    epsg = (32600 if lat >= 0 else 32700) + zone
    e, n = Transformer.from_crs(4326, epsg, always_xy=True).transform(lon, lat)
    col = int(e // 100000)
    if not 1 <= col <= 8:
        return None
    letter = ["ABCDEFGH", "JKLMNPQR", "STUVWXYZ"][(zone - 1) % 3][col - 1]
    rows = "ABCDEFGHJKLMNPQRSTUV"
    row = rows[(int(n // 100000) + (5 if zone % 2 == 0 else 0)) % 20]
    band = "CDEFGHJKLMNPQRSTUVWXX"[int((lat + 80) // 8)]
    return f"{zone:02d}{band}{letter}{row}"


def mgrs_tiles(bounds) -> list[str]:
    """Sentinel-2 tiles overlap their neighbours (109.8 km), and tiles from the
    next UTM zone reach past the zone edge, so test the zones on both sides."""
    west, south, east, north = bounds
    tiles = set()
    for i in range(9):
        for j in range(9):
            la = south + (north - south) * i / 8
            lo = west + (east - west) * j / 8
            z = int((lo + 180) // 6) + 1
            for zz in (z - 1, z, z + 1):
                if 1 <= zz <= 60:
                    t = _tile_in_zone(la, lo, zz)
                    if t:
                        tiles.add(t)
                    # The tile one 100 km row south also overlaps by 9.8 km.
                    t2 = _tile_in_zone(la - 0.09, lo - 0.093, zz)
                    if t2:
                        tiles.add(t2)
    return sorted(tiles)


def month_range(spec: str):
    a, b = spec.split("..")
    ya, ma = map(int, a.split("-"))
    yb, mb = map(int, b.split("-"))
    y, m = ya, ma
    while (y, m) <= (yb, mb):
        yield y, m
        m += 1
        if m > 12:
            y, m = y + 1, 1


def list_scenes(tile: str, months: str, cache: Path):
    zone, band, sq = str(int(tile[:2])), tile[2], tile[3:]
    scenes = []
    for y, m in month_range(months):
        for p in s3_list_prefixes(f"{S2_PREFIX}/{zone}/{band}/{sq}/{y}/{m}/"):
            name = p.rstrip("/").split("/")[-1]
            scenes.append((name, p))

    def meta(item):
        name, p = item
        js = json.loads(http_get(f"{S2_BUCKET}/{p}{name}.json", cache / "items" / f"{name}.json"))
        props = js["properties"]
        return {
            "name": name,
            "prefix": p,
            "date": name.split("_")[2],
            "cloud": float(props.get("eo:cloud_cover", 100.0)),
            "nodata": float(props.get("s2:nodata_pixel_percentage", 100.0)),
            "geometry": js.get("geometry"),
        }

    with ThreadPoolExecutor(8) as ex:
        return list(ex.map(meta, scenes))


def pick_scenes(per_tile: dict[str, list[dict]], bounds, max_cloud: float):
    """Greedy cover of the window with clear scenes.

    Seeds with the date whose clear scenes cover the most of the window (one
    pass = no seams), then adds the scenes nearest that date that cover what
    is still missing.
    """
    from shapely.geometry import box, shape
    from shapely.ops import unary_union

    win = box(*bounds)
    clear = [s for scenes in per_tile.values() for s in scenes
             if s["cloud"] <= max_cloud and s["nodata"] < 99.0 and s["geometry"]]
    for s in clear:
        s["shape"] = shape(s["geometry"]).intersection(win)
    by_date: dict[str, list[dict]] = {}
    for s in clear:
        by_date.setdefault(s["date"], []).append(s)
    if not by_date:
        raise SystemExit("no clear scenes found; widen --months or --max-cloud")

    def cover(scenes):
        return unary_union([s["shape"] for s in scenes]).area / win.area

    base = max(by_date, key=lambda d: (round(cover(by_date[d]), 3), -max(s["cloud"] for s in by_date[d])))
    chosen = list(by_date[base])
    covered = unary_union([s["shape"] for s in chosen])
    rest = sorted((s for s in clear if s["date"] != base),
                  key=lambda s: (abs(int(s["date"]) - int(base)), s["cloud"]))
    for s in rest:
        if covered.area >= win.area * 0.9999:
            break
        gain = s["shape"].difference(covered).area
        if gain > win.area * 0.002:
            chosen.append(s)
            covered = covered.union(s["shape"])
    print(f"  base date {base}; window covered {covered.area / win.area * 100:.2f}% by {len(chosen)} scenes", flush=True)
    return base, chosen


def read_s2_mosaic(scenes: list[dict], bounds, width: int, height: int, quiet: bool = False,
                   overview_level: int | None = None):
    import rasterio
    from rasterio.crs import CRS
    from rasterio.transform import from_bounds
    from rasterio.warp import Resampling, reproject

    os.environ.setdefault("GDAL_DISABLE_READDIR_ON_OPEN", "EMPTY_DIR")
    os.environ.setdefault("CPL_VSIL_CURL_ALLOWED_EXTENSIONS", ".tif")
    dst_t = from_bounds(*bounds, width, height)
    out = np.zeros((3, height, width), np.uint8)
    # Least nodata first so the fullest tile wins and others only fill gaps.
    used = []
    for s in scenes:
        if not (out == 0).all(axis=0).any():
            break
        url = f"/vsicurl/{S2_BUCKET}/{s['prefix']}TCI.tif"
        with rasterio.open(url, **({"overview_level": overview_level} if overview_level is not None else {})) as src:
            tmp = np.zeros_like(out)
            for b in range(3):
                reproject(
                    source=rasterio.band(src, b + 1),
                    destination=tmp[b],
                    dst_transform=dst_t,
                    dst_crs=CRS.from_epsg(4326),
                    resampling=Resampling.average,
                    src_nodata=0,
                    dst_nodata=0,
                )
        hole = (out == 0).all(axis=0)
        fill = hole & (tmp != 0).any(axis=0)
        out[:, fill] = tmp[:, fill]
        if fill.any():
            used.append(s["name"])
        if not quiet:
            print(f"  {s['name']}: filled {fill.mean() * 100:.1f}%", flush=True)
    missing = (out == 0).all(axis=0).mean()
    if missing > 0 and not quiet:
        print(f"  warning: {missing * 100:.2f}% of the window has no imagery", flush=True)
    return np.moveaxis(out, 0, -1), sorted(used)


def terrarium_decode(png: bytes) -> np.ndarray:
    a = np.asarray(Image.open(io.BytesIO(png)).convert("RGB"), np.float32)
    return a[..., 0] * 256.0 + a[..., 1] + a[..., 2] / 256.0 - 32768.0


def merc_xy(lat, lon, z):
    n = 2.0 ** z
    x = (lon + 180.0) / 360.0 * n
    lr = np.radians(lat)
    y = (1.0 - np.log(np.tan(lr) + 1.0 / np.cos(lr)) / math.pi) / 2.0 * n
    return x, y


def read_heights(bounds, width: int, height: int, z: int, cache: Path) -> np.ndarray:
    west, south, east, north = bounds
    x0, y0 = merc_xy(north, west, z)
    x1, y1 = merc_xy(south, east, z)
    tx0, ty0, tx1, ty1 = int(x0), int(y0), int(x1), int(y1)
    tiles = {}

    def fetch(t):
        tx, ty = t
        url = TERRAIN_URL.format(z=z, x=tx, y=ty)
        return t, terrarium_decode(http_get(url, cache / "terrarium" / f"{z}_{tx}_{ty}.png"))

    want = [(tx, ty) for tx in range(tx0, tx1 + 1) for ty in range(ty0, ty1 + 1)]
    with ThreadPoolExecutor(8) as ex:
        for t, a in ex.map(fetch, want):
            tiles[t] = a
    mosaic = np.zeros(((ty1 - ty0 + 1) * 256, (tx1 - tx0 + 1) * 256), np.float32)
    for (tx, ty), a in tiles.items():
        mosaic[(ty - ty0) * 256:(ty - ty0 + 1) * 256, (tx - tx0) * 256:(tx - tx0 + 1) * 256] = a
    lats = north - (np.arange(height) + 0.5) / height * (north - south)
    lons = west + (np.arange(width) + 0.5) / width * (east - west)
    gx, _ = merc_xy(np.zeros_like(lons) + south, lons, z)
    _, gy = merc_xy(lats, np.zeros_like(lats) + west, z)
    px = (gx - tx0) * 256 - 0.5
    py = (gy - ty0) * 256 - 0.5
    return bilinear(mosaic, py[:, None] + 0 * px[None, :], px[None, :] + 0 * py[:, None])


def bilinear(img: np.ndarray, y: np.ndarray, x: np.ndarray) -> np.ndarray:
    h, w = img.shape
    x = np.clip(x, 0, w - 1.001)
    y = np.clip(y, 0, h - 1.001)
    x0 = x.astype(np.int64)
    y0 = y.astype(np.int64)
    fx = x - x0
    fy = y - y0
    a = img[y0, x0] * (1 - fx) + img[y0, x0 + 1] * fx
    b = img[y0 + 1, x0] * (1 - fx) + img[y0 + 1, x0 + 1] * fx
    return (a * (1 - fy) + b * fy).astype(np.float32)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--id", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--lat", type=float, required=True)
    ap.add_argument("--lon", type=float, required=True)
    ap.add_argument("--size-km", type=float, default=48.0)
    ap.add_argument("--pixels", type=int, default=4096, help="colour texture edge (power of two)")
    ap.add_argument("--height-pixels", type=int, default=1024)
    ap.add_argument("--months", default="2023-11..2024-03")
    ap.add_argument("--max-cloud", type=float, default=3.0)
    ap.add_argument("--terrain-zoom", type=int, default=12)
    ap.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1] / "theaters")
    ap.add_argument("--cache", type=Path, default=Path(__file__).resolve().parent / ".cache")
    ap.add_argument("--preview", action="store_true", help="also write color.jpg for review")
    args = ap.parse_args()

    bounds = window_bounds(args.lat, args.lon, args.size_km)
    tiles = mgrs_tiles(bounds)
    print(f"theater {args.id}: bounds {bounds}, MGRS tiles {tiles}", flush=True)
    per_tile = {t: list_scenes(t, args.months, args.cache) for t in tiles}
    date, chosen = pick_scenes(per_tile, bounds, args.max_cloud)
    for c in chosen:
        print(f"    {c['name']} cloud {c['cloud']:.2f}%", flush=True)
    color, used = read_s2_mosaic(chosen, bounds, args.pixels, args.pixels)
    heights = read_heights(bounds, args.height_pixels, args.height_pixels, args.terrain_zoom, args.cache)

    out = args.out / args.id
    out.mkdir(parents=True, exist_ok=True)
    if args.preview:
        Image.fromarray(color).save(out / "color_preview.jpg", quality=88)
    dds.write_bc1(out / "color.dds", color, mips=True)
    dds.write_r16(out / "height.dds", np.clip(np.round(heights + 32768.0), 0, 65535).astype(np.uint16))
    meta = {
        "id": args.id,
        "name": args.name,
        "center": [args.lat, args.lon],
        "bounds": {"west": bounds[0], "south": bounds[1], "east": bounds[2], "north": bounds[3]},
        "size_km": args.size_km,
        "color": {"file": "color.dds", "format": "BC1", "pixels": args.pixels},
        "height": {"file": "height.dds", "format": "R16 metres+32768", "pixels": args.height_pixels,
                   "min_m": float(heights.min()), "max_m": float(heights.max())},
        "sources": {
            "imagery": {
                "product": "Sentinel-2 L2A TCI (AWS open data, sentinel-cogs)",
                "scenes": used,
                "licence": "Copernicus Sentinel data terms (free, full and open; attribution required)",
                "attribution": f"Contains modified Copernicus Sentinel data {date[:4]}",
            },
            "elevation": {
                "product": f"AWS Terrain Tiles, Terrarium z{args.terrain_zoom}",
                "attribution": "Terrain Tiles: see data/terrain/ATTRIBUTION.md (SRTM, GMTED2010, ETOPO1 and others)",
            },
        },
    }
    (out / "theater.json").write_text(json.dumps(meta, indent=2) + "\n")
    # Plain index the game reads (id|name|lat|lon|west|south|east|north).
    index = args.out / "theaters.txt"
    lines = [ln for ln in (index.read_text().splitlines() if index.exists() else [])
             if ln and not ln.startswith(args.id + "|")]
    if not any(ln.startswith("#") for ln in lines):
        lines.insert(0, "# id|name|lat|lon|west|south|east|north  (written by tools/build_theater.py)")
    lines.append("|".join([args.id, args.name, f"{args.lat:.6f}", f"{args.lon:.6f}"]
                          + [f"{v:.8f}" for v in bounds]))
    index.write_text("\n".join(lines) + "\n")
    print(f"  wrote {out}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
