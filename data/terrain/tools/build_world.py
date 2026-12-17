#!/usr/bin/env python3
"""Build the whole-globe terrain textures (data/terrain/world).

Outputs
-------
``color.dds``   BC1 8192x4096 equirectangular land colour, with mips.
``terrain.dds`` BC5 4096x2048: R = elevation code, G = water fraction.
``world.json``  sizes, encodings and sources.

Elevation code (8-bit, sqrt so lowlands keep detail)::

    h >= 0:  code = 128 + 127 * sqrt(h / 8850)
    h <  0:  code = 127 - 127 * sqrt(-h / 11000)

Sources
-------
* Land colour: Natural Earth I with land cover (NE1_HR_LC, public domain),
  re-graded towards real satellite colour with a 3D colour table fitted to
  Sentinel-2 L2A true-colour samples across ~40 biomes (Copernicus data).
* Elevation and sea depth: AWS Terrain Tiles (Terrarium, zoom 5).
* Water: Natural Earth I water areas (pure white in NE1_HR_LC).

Usage::

    python3 -I build_world.py            # downloads into tools/.cache
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_theater as bt  # noqa: E402
import dds  # noqa: E402

NE1_URL = "https://naturalearth.s3.amazonaws.com/10m_raster/NE1_HR_LC.zip"

# (lat, lon) samples over the main biomes for the colour fit.
SAMPLES = [
    (-3, -60), (0, 22), (24, 5), (22, 48), (43, 105), (60, 100), (55, -100),
    (41, -93), (35, -112), (47, 2), (49, 32), (26, 82), (18, 77), (15, 102),
    (-1, 113), (-25, 133), (-33, 148), (-35, -62), (-45, -69), (-2, 37),
    (13, 2), (-23, 16), (32, 54), (39, 34), (32, 88), (68, -155), (64, 16),
    (24, -103), (-15, -48), (33, 115), (72, -40), (47, 100), (40, -4),
    (27, 31), (9, 39), (-19, 46), (16.3, 0.0), (62, 40), (50, 85), (36, 3),
    (-8, -38), (58, -120), (45, 125), (30, 70), (-30, 25), (5, -5),
]


def load_ne1(cache: Path) -> np.ndarray:
    tif = cache / "NE1_HR_LC" / "NE1_HR_LC.tif"
    if not tif.exists():
        z = cache / "NE1_HR_LC.zip"
        bt.http_get(NE1_URL, z)
        with zipfile.ZipFile(z) as zf:
            zf.extractall(cache / "NE1_HR_LC")
    import rasterio

    with rasterio.open(tif) as r:
        return np.moveaxis(r.read(), 0, -1)  # 10800 x 21600 x 3


def box_resize(a: np.ndarray, w: int, h: int) -> np.ndarray:
    return np.asarray(Image.fromarray(a.astype(np.float32)).resize((w, h), Image.BOX), np.float32)


def land_weighted_resize(rgb: np.ndarray, land: np.ndarray, w: int, h: int):
    lw = box_resize(land.astype(np.float32), w, h)
    out = np.zeros((h, w, 3), np.float32)
    for c in range(3):
        out[..., c] = box_resize(rgb[..., c].astype(np.float32) * land, w, h)
    out /= np.maximum(lw, 1e-6)[..., None]
    return out, lw


def sample_pairs(ne_small: np.ndarray, land_small: np.ndarray, cache: Path):
    """Pair NE1 colours with Sentinel-2 colours on the same ~3.7 km cells."""
    h, w = land_small.shape

    def one(pt):
        lat, lon = pt
        b = bt.window_bounds(lat, lon, 90.0)
        tiles = bt.mgrs_tiles(bt.window_bounds(lat, lon, 1.0))
        for tile in tiles:
            for months in ("2024-06..2024-08", "2023-12..2024-02", "2023-03..2023-05") if lat > 23 else (
                    "2023-12..2024-02", "2024-06..2024-08", "2023-09..2023-11"):
                try:
                    scenes = bt.list_scenes(tile, months, cache)
                except Exception:
                    scenes = []
                scenes = [s for s in scenes if s["cloud"] < 2.0 and s["nodata"] < 5.0]
                if not scenes:
                    continue
                s = min(scenes, key=lambda s: s["cloud"])
                from shapely.geometry import shape
                g = shape(s["geometry"]).bounds
                b = (max(b[0], g[0]), max(b[1], g[1]), min(b[2], g[2]), min(b[3], g[3]))
                # Snap to the NE grid.
                c0 = int(math.ceil((b[0] + 180) / 360 * w))
                c1 = int(math.floor((b[2] + 180) / 360 * w))
                r0 = int(math.ceil((90 - b[3]) / 180 * h))
                r1 = int(math.floor((90 - b[1]) / 180 * h))
                if c1 - c0 < 4 or r1 - r0 < 4:
                    continue
                gb = (c0 / w * 360 - 180, 90 - r1 / h * 180, c1 / w * 360 - 180, 90 - r0 / h * 180)
                try:
                    img, _ = bt.read_s2_mosaic([s], gb, c1 - c0, r1 - r0, quiet=True, overview_level=2)
                except Exception as e:  # network hiccup: skip this sample
                    print(f"  sample {pt}: {e}", flush=True)
                    continue
                ne = ne_small[r0:r1, c0:c1]
                lw = land_small[r0:r1, c0:c1]
                ok = (img.min(-1) > 0) & (lw > 0.99)
                print(f"  sample {pt}: {s['name']} {ok.sum()} cells", flush=True)
                return ne[ok], img[ok].astype(np.float32)
        print(f"  sample {pt}: no clear scene", flush=True)
        return None

    with ThreadPoolExecutor(6) as ex:
        res = [r for r in ex.map(one, SAMPLES) if r is not None]
    return np.concatenate([r[0] for r in res]), np.concatenate([r[1] for r in res])


def fit_lut(src: np.ndarray, dst: np.ndarray, n: int = 24) -> np.ndarray:
    """3D table src RGB -> dst RGB; empty cells filled by distance weighting."""
    idx = np.clip((src / 256.0 * n).astype(int), 0, n - 1)
    flat = idx[:, 0] * n * n + idx[:, 1] * n + idx[:, 2]
    cnt = np.bincount(flat, minlength=n ** 3).astype(np.float32)
    acc = np.stack([np.bincount(flat, dst[:, c], minlength=n ** 3) for c in range(3)], -1)
    filled = cnt >= 3
    centers = (np.stack(np.meshgrid(np.arange(n), np.arange(n), np.arange(n), indexing="ij"), -1)
               .reshape(-1, 3) + 0.5) / n * 256.0
    lut = np.zeros((n ** 3, 3), np.float32)
    lut[filled] = acc[filled] / cnt[filled, None]
    fc = centers[filled]
    fv = lut[filled]
    fwt = np.sqrt(cnt[filled])
    for i in np.where(~filled)[0]:
        d2 = ((fc - centers[i]) ** 2).sum(1)
        k = np.argsort(d2)[:12]
        wgt = fwt[k] / (d2[k] + 64.0)
        lut[i] = (fv[k] * wgt[:, None]).sum(0) / wgt.sum()
    # Smooth filled cells a little toward neighbours to hide noise.
    return lut.reshape(n, n, n, 3)


def apply_lut(img: np.ndarray, lut: np.ndarray) -> np.ndarray:
    n = lut.shape[0]
    out = np.empty_like(img, dtype=np.float32)
    step = 1 << 20
    flat = img.reshape(-1, 3)
    res = out.reshape(-1, 3)
    for s in range(0, len(flat), step):
        p = flat[s:s + step].astype(np.float32) / 256.0 * n - 0.5
        p0 = np.clip(np.floor(p).astype(int), 0, n - 2)
        f = np.clip(p - p0, 0, 1)
        acc = 0
        for dx in (0, 1):
            for dy in (0, 1):
                for dz in (0, 1):
                    wgt = ((f[:, 0] if dx else 1 - f[:, 0]) * (f[:, 1] if dy else 1 - f[:, 1])
                           * (f[:, 2] if dz else 1 - f[:, 2]))
                    acc = acc + lut[p0[:, 0] + dx, p0[:, 1] + dy, p0[:, 2] + dz] * wgt[:, None]
        res[s:s + step] = acc
    return out


def grade(c: np.ndarray, ne: np.ndarray) -> np.ndarray:
    """Satellite true colour reads flat and grey on a small globe: lift
    saturation, pull blue out of vegetation, roll off bright deserts, and keep
    ice white (NE1 ice is pale blue, which the colour table never saw)."""
    c = c.astype(np.float32)
    lum = c @ np.array([0.3, 0.59, 0.11], np.float32)
    c = lum[..., None] + (c - lum[..., None]) * 1.45
    green = c[..., 1] > c[..., 0]
    c[..., 2] = np.where(green, c[..., 2] * 0.65, c[..., 2])
    c[..., 0] = np.where(green, c[..., 0] * 0.9, c[..., 0])
    x = np.clip(c, 0, None) / 255.0
    c = np.tanh(x * 1.25) / np.tanh(1.25) * 0.86 * 255.0
    nef = ne.astype(np.float32)
    h, w = nef.shape[:2]
    lat = 90.0 - (np.arange(h, dtype=np.float32) + 0.5) / h * 180.0
    polar = np.clip((np.abs(lat) - 56.0) / 6.0, 0.0, 1.0)[:, None]
    # NE1 draws ice pale blue-white; mountains (Tibet) pale grey. Only call
    # it ice toward the poles, and blend softly (no hard mask edges).
    blue = np.clip((nef[..., 2] - nef[..., 0] - 2.0) / 10.0, 0.0, 1.0)
    bright = np.clip((nef.min(-1) - 190.0) / 30.0, 0.0, 1.0)
    ice = (blue * bright * polar)[..., None]
    icec = np.array([236, 241, 246], np.float32) * (nef.mean(-1, keepdims=True) / 245.0)
    c = c * (1.0 - ice) + icec * ice
    return c


def world_heights(w: int, h: int, z: int, cache: Path) -> np.ndarray:
    n = 2 ** z
    merc = np.zeros((n * 256, n * 256), np.float32)

    def fetch(t):
        tx, ty = t
        url = bt.TERRAIN_URL.format(z=z, x=tx, y=ty)
        return t, bt.terrarium_decode(bt.http_get(url, cache / "terrarium" / f"{z}_{tx}_{ty}.png"))

    with ThreadPoolExecutor(12) as ex:
        for (tx, ty), a in ex.map(fetch, [(x, y) for x in range(n) for y in range(n)]):
            merc[ty * 256:(ty + 1) * 256, tx * 256:(tx + 1) * 256] = a
    lats = np.clip(90 - (np.arange(h) + 0.5) / h * 180, -85.05, 85.05)
    lons = -180 + (np.arange(w) + 0.5) / w * 360
    gx, _ = bt.merc_xy(np.zeros_like(lons), lons, z)
    _, gy = bt.merc_xy(lats, np.zeros_like(lats), z)
    px = gx * 256 - 0.5
    py = gy * 256 - 0.5
    return bt.bilinear(merc, py[:, None] + 0 * px[None, :], px[None, :] + 0 * py[:, None])


def encode_height(hm: np.ndarray) -> np.ndarray:
    up = 128 + 127 * np.sqrt(np.clip(hm, 0, 8850) / 8850)
    dn = 127 - 127 * np.sqrt(np.clip(-hm, 0, 11000) / 11000)
    return np.clip(np.round(np.where(hm >= 0, up, dn)), 0, 255).astype(np.uint8)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1] / "world")
    ap.add_argument("--cache", type=Path, default=Path(__file__).resolve().parent / ".cache")
    ap.add_argument("--color-width", type=int, default=8192)
    ap.add_argument("--terrain-width", type=int, default=4096)
    ap.add_argument("--terrain-zoom", type=int, default=5)
    ap.add_argument("--preview", action="store_true")
    ap.add_argument("--reuse-lut", action="store_true", help="reuse .cache/lut.npy (skip Sentinel-2 sampling)")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    cw, ch = args.color_width, args.color_width // 2
    tw, th = args.terrain_width, args.terrain_width // 2

    print("loading Natural Earth I ...", flush=True)
    ne = load_ne1(args.cache)
    land = ~(ne == 255).all(-1)
    print("pairing with Sentinel-2 samples ...", flush=True)
    ne_s, land_s = land_weighted_resize(ne, land, 5400 * 2, 5400)
    lut_path = args.cache / "lut.npy"
    if args.reuse_lut and lut_path.exists():
        lut = np.load(lut_path)
        src = np.zeros((int(json.loads((args.out / "world.json").read_text())["colour_fit"]["pairs"]), 3))
    else:
        src, dst = sample_pairs(ne_s, land_s, args.cache)
        print(f"  {len(src)} colour pairs", flush=True)
        lut = fit_lut(src, dst)
        np.save(lut_path, lut)
    del ne_s, land_s

    print("colour texture ...", flush=True)
    col, cov = land_weighted_resize(ne, land, cw, ch)
    del ne
    graded = grade(apply_lut(col, lut), col)
    # Bleed land colour into water cells so coast filtering never pulls in
    # black; the shader masks water with the terrain G channel.
    graded = np.where(cov[..., None] > 0.01, graded, 0)
    from scipy import ndimage

    dist_idx = ndimage.distance_transform_edt(cov <= 0.01, return_distances=False, return_indices=True)
    graded = graded[dist_idx[0], dist_idx[1]]
    color8 = np.clip(np.round(graded), 0, 255).astype(np.uint8)
    if args.preview:
        Image.fromarray(color8).resize((2048, 1024), Image.BOX).save(args.out / "color_preview.jpg", quality=88)
    dds.write_bc1(args.out / "color.dds", color8, mips=True)

    print("elevation ...", flush=True)
    hm = world_heights(tw, th, args.terrain_zoom, args.cache)
    water = 1.0 - box_resize(land.astype(np.float32), tw, th)
    water8 = np.clip(np.round(water * 255), 0, 255).astype(np.uint8)
    dds.write_bc5(args.out / "terrain.dds", encode_height(hm), water8, mips=True)
    if args.preview:
        Image.fromarray(encode_height(hm)).resize((2048, 1024)).save(args.out / "height_preview.png")

    meta = {
        "color": {"file": "color.dds", "format": "BC1", "width": cw, "height": ch,
                  "projection": "equirectangular, row 0 = 90N, column 0 = 180W"},
        "terrain": {"file": "terrain.dds", "format": "BC5", "width": tw, "height": th,
                    "r": "elevation code: h>=0 -> 128+127*sqrt(h/8850); h<0 -> 127-127*sqrt(-h/11000)",
                    "g": "water fraction 0..1"},
        "elevation_range_m": [float(hm.min()), float(hm.max())],
        "colour_fit": {"pairs": int(len(src)), "samples": len(SAMPLES), "lut_size": int(lut.shape[0])},
        "sources": {
            "land_colour": "Natural Earth I with land cover (NE1_HR_LC), public domain, naturalearthdata.com",
            "colour_grading": "Fitted to Copernicus Sentinel-2 L2A true colour (AWS open data, sentinel-cogs)",
            "elevation": f"AWS Terrain Tiles, Terrarium zoom {args.terrain_zoom}",
        },
    }
    (args.out / "world.json").write_text(json.dumps(meta, indent=2) + "\n")
    print(f"wrote {args.out}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
