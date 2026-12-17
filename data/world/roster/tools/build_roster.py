#!/usr/bin/env python3
"""Build the roster's regions and numeric fields from open data.

This script is the grouping rule and the unit conversions. It does not
download by itself. Point --src at a cache that already holds:

  wb_SP.POP.TOTL.json, wb_NY.GDP.MKTP.CD.json, wb_SL.UEM.TOTL.ZS.json
  who_uhc.json
  cpi_try.bin          (Transparency International CPI workbook)
  ne_110m_populated_places.zip
  pop_01.tif           (GHS-POP 2025 summed to 0.1 degree, overviews off)

Regeneration commands and licenses are in ../SOURCES.md.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import os
import pickle
import struct
import subprocess
import unicodedata
import zipfile
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
BORDERS = ROOT / "data" / "borders"
ROSTER = ROOT / "data" / "world" / "roster"
COORD_SCALE = 10_000_000
MAX_RING_POINTS = 180

NS = {"m": "http://purl.oclc.org/ooxml/spreadsheetml/main"}


def fail(msg: str) -> None:
    raise SystemExit(msg)


def round_half_up(value: float) -> int:
    return int(math.floor(value + 0.5))


def target_count(n: int, area_km2: float) -> int:
    """Largest practical group count for one country. Cap is 12.

    Land area and the ADM1 count both raise the count. A country under
    25,000 km² stays in the 1–3 band no matter how many tiny units it has.
    """
    if n <= 1:
        return 1
    area = area_km2 if area_km2 > 1.0 else 1.0
    # 10 km² → 0, 10 million km² → 1.
    area_score = (math.log10(area) - 1.0) / 6.0
    if area_score < 0.0:
        area_score = 0.0
    if area_score > 1.0:
        area_score = 1.0
    unit_score = math.sqrt(n) / math.sqrt(80.0)
    if unit_score > 1.0:
        unit_score = 1.0
    # Area leads. Unit count can only fill the area band, not override it.
    score = area_score * (0.55 + 0.45 * unit_score)
    k = round_half_up(1.0 + 11.0 * score)
    if area < 500.0:
        k = 1
    elif area < 5000.0:
        if k > 2:
            k = 2
    elif area < 25000.0:
        if k > 3:
            k = 3
    if k < 1:
        k = 1
    if k > 12:
        k = 12
    if k > n:
        k = n
    return k


def repair_mojibake(text: str) -> str:
    """Undo UTF-8 that was decoded as Latin-1 upstream ("RegiÃ³n" -> "Región").

    Genuine Latin-1 text such as "São" is not valid UTF-8 once re-encoded,
    so it is returned unchanged.
    """
    if text.isascii():
        return text
    try:
        return text.encode("latin-1").decode("utf-8")
    except (UnicodeEncodeError, UnicodeDecodeError):
        return text


def slugify(name: str) -> str:
    text = unicodedata.normalize("NFKD", name)
    text = "".join(ch for ch in text if not unicodedata.combining(ch))
    out = []
    for ch in text.lower():
        if ch.isascii() and ch.isalnum():
            out.append(ch)
        else:
            out.append("_")
    slug = "".join(out)
    while "__" in slug:
        slug = slug.replace("__", "_")
    slug = slug.strip("_")
    if not slug:
        slug = "region"
    return slug[:40]


def hav(lon1: float, lat1: float, lon2: float, lat2: float) -> float:
    phi1 = math.radians(lat1)
    phi2 = math.radians(lat2)
    dphi = math.radians(lat2 - lat1)
    dl = math.radians(lon2 - lon1)
    while dl > math.pi:
        dl -= 2 * math.pi
    while dl < -math.pi:
        dl += 2 * math.pi
    a = math.sin(dphi / 2) ** 2 + math.cos(phi1) * math.cos(phi2) * math.sin(dl / 2) ** 2
    return 2 * math.atan2(math.sqrt(a), math.sqrt(max(0.0, 1 - a)))


def wrap_lon(lon: float) -> float:
    x = (lon + 180.0) % 360.0 - 180.0
    if x == -180.0:
        return 180.0
    return x


def unwrap_lons(lons: list[float]) -> list[float]:
    if not lons:
        return lons
    if max(lons) - min(lons) <= 180.0:
        return lons
    shifted = [lon + 360.0 if lon < 0.0 else lon for lon in lons]
    if max(shifted) - min(shifted) <= 180.0:
        return shifted
    return lons


# --- border pack reader ---------------------------------------------------

def _u16(buf: bytes, off: int) -> int:
    return struct.unpack_from("<H", buf, off)[0]


def _u32(buf: bytes, off: int) -> int:
    return struct.unpack_from("<I", buf, off)[0]


def _i32(buf: bytes, off: int) -> int:
    return struct.unpack_from("<i", buf, off)[0]


def _uvarint(buf: bytes, pos: int) -> tuple[int, int]:
    result = 0
    shift = 0
    for _ in range(5):
        byte = buf[pos]
        pos += 1
        result |= (byte & 0x7F) << shift
        if (byte & 0x80) == 0:
            return result, pos
        shift += 7
    fail("uvarint overflow")


def _zigzag(n: int) -> int:
    value = (n >> 1) ^ -(n & 1)
    value &= 0xFFFFFFFF
    if value >= 0x80000000:
        value -= 0x100000000
    return value


def _string_at(table: bytes, offset: int) -> str:
    length = _u16(table, offset)
    return table[offset + 2 : offset + 2 + length].decode("utf-8")


def _ring(buf: bytes, pos: int) -> tuple[int, float, float, float, list[list[float]]]:
    count = _u32(buf, pos)
    pos += 4
    if count < 2:
        fail("ring shorter than 2 points")
    lon = _i32(buf, pos)
    lat = _i32(buf, pos + 4)
    pos += 8
    inv = 1.0 / COORD_SCALE
    raw_lon = [lon * inv]
    raw_lat = [lat * inv]
    stride = max(1, count // MAX_RING_POINTS)
    keep_lon = [raw_lon[0]]
    keep_lat = [raw_lat[0]]
    for i in range(1, count):
        dlon, pos = _uvarint(buf, pos)
        dlat, pos = _uvarint(buf, pos)
        lon += _zigzag(dlon)
        lat += _zigzag(dlat)
        if lon >= 0x80000000:
            lon -= 0x100000000
        if lon < -0x80000000:
            lon += 0x100000000
        if lat >= 0x80000000:
            lat -= 0x100000000
        if lat < -0x80000000:
            lat += 0x100000000
        lo = lon * inv
        la = lat * inv
        raw_lon.append(lo)
        raw_lat.append(la)
        if i % stride == 0 or i == count - 1:
            keep_lon.append(lo)
            keep_lat.append(la)
    area, clon, clat = _ring_stats(raw_lon, raw_lat)
    simplified = _split_dateline(list(zip(keep_lon, keep_lat)))
    return pos, area, clon, clat, simplified


def _ring_stats(lons: list[float], lats: list[float]) -> tuple[float, float, float]:
    ulons = unwrap_lons(lons)
    if len(ulons) < 3:
        return 0.0, ulons[0], lats[0]
    lat0 = sum(lats) / len(lats)
    cos0 = math.cos(math.radians(lat0))
    if abs(cos0) < 1e-6:
        cos0 = 1e-6
    xs = [lon * cos0 for lon in ulons]
    ys = lats
    if xs[0] != xs[-1] or ys[0] != ys[-1]:
        xs.append(xs[0])
        ys.append(ys[0])
    acc = 0.0
    cx = 0.0
    cy = 0.0
    for i in range(len(xs) - 1):
        cross = xs[i] * ys[i + 1] - xs[i + 1] * ys[i]
        acc += cross
        cx += (xs[i] + xs[i + 1]) * cross
        cy += (ys[i] + ys[i + 1]) * cross
    acc *= 0.5
    area = abs(acc) * (111.32 ** 2)
    if abs(acc) < 1e-18:
        return 0.0, wrap_lon(ulons[0]), lats[0]
    cx /= 6.0 * acc
    cy /= 6.0 * acc
    return area, wrap_lon(cx / cos0), max(-90.0, min(90.0, cy))


def _split_dateline(ring: list[tuple[float, float]]) -> list[list[list[float]]]:
    if len(ring) < 3:
        return []
    parts: list[list[tuple[float, float]]] = []
    cur = [ring[0]]
    for point in ring[1:]:
        if abs(point[0] - cur[-1][0]) > 180.0:
            if len(cur) >= 3:
                parts.append(cur)
            cur = [point]
        else:
            cur.append(point)
    if len(cur) >= 3:
        parts.append(cur)
    out = []
    for part in parts:
        if part[0] != part[-1]:
            part = part + [part[0]]
        if len(part) >= 4:
            out.append([[round(lon, 5), round(lat, 5)] for lon, lat in part])
    return out


def load_adm1(borders_dir: Path, apply_overrides: bool = True) -> dict[str, list[dict]]:
    """ADM1 units by ISO. Units that share a shapeID are merged.

    An `override` pack in the manifest replaces every ADM1 unit of the ISOs it
    lists (same rule as the C++ loader). Pass apply_overrides=False to read the
    regular packs only.
    """
    manifest = (borders_dir / "manifest.gsgbm").read_text(encoding="utf-8").splitlines()
    packs = []
    overrides = []
    base = borders_dir
    for line in manifest:
        if line.startswith("pack "):
            packs.append(base / line.split(None, 1)[1].strip())
        elif line.startswith("override ") and apply_overrides:
            overrides.append(base / line.split(None, 1)[1].strip())
    result = _read_adm1_packs(packs)
    for path in overrides:
        for iso, units in _read_adm1_packs([path]).items():
            result[iso] = units
    return result


def _read_adm1_packs(packs: list[Path]) -> dict[str, list[dict]]:
    by_iso: dict[str, dict[str, dict]] = defaultdict(dict)
    for pack in packs:
        print(f"reading {pack.name}", flush=True)
        buf = pack.read_bytes()
        if buf[:4] != b"GSGB":
            fail(f"bad magic in {pack}")
        pos = 4
        _version, flags = struct.unpack_from("<HH", buf, pos)
        pos += 4
        if flags & 1 == 0:
            fail(f"missing DELTA_E7 in {pack}")
        country_count = _u32(buf, pos)
        pos += 12  # country_count + region_count + string_bytes header start
        # Re-read properly.
        pos = 8
        country_count = _u32(buf, pos)
        pos += 4
        _region_count = _u32(buf, pos)
        pos += 4
        string_bytes = _u32(buf, pos)
        pos += 4
        table = buf[pos : pos + string_bytes]
        pos += string_bytes
        for _ci in range(country_count):
            iso = buf[pos : pos + 3].decode("ascii")
            pos += 3
            name_off = _u32(buf, pos)
            pos += 4
            _country_name = _string_at(table, name_off)
            ring_count = _u32(buf, pos)
            pos += 4
            adm1_count = _u32(buf, pos)
            pos += 4
            for _ri in range(ring_count):
                pos, _a, _lon, _lat, _simp = _ring(buf, pos)
            for _ai in range(adm1_count):
                id_off = _u32(buf, pos)
                pos += 4
                name_off = _u32(buf, pos)
                pos += 4
                rid = _string_at(table, id_off)
                rname = _string_at(table, name_off).replace("\n", " ").replace("#", "")
                region_rings = _u32(buf, pos)
                pos += 4
                area = 0.0
                # Area-weighted centroid from full-resolution rings.
                wlon = 0.0
                wlat = 0.0
                wsum = 0.0
                simple: list[list[list[float]]] = []
                for _rr in range(region_rings):
                    pos, ring_area, clon, clat, parts = _ring(buf, pos)
                    area += ring_area
                    if ring_area > 0.0:
                        # Unwrap relative to the running centroid.
                        if wsum == 0.0:
                            wlon = clon
                            wlat = clat
                            wsum = ring_area
                        else:
                            dlon = clon - wlon
                            while dlon > 180.0:
                                dlon -= 360.0
                            while dlon < -180.0:
                                dlon += 360.0
                            wlon = wrap_lon(wlon + dlon * ring_area / (wsum + ring_area))
                            wlat = (wlat * wsum + clat * ring_area) / (wsum + ring_area)
                            wsum += ring_area
                    simple.extend(parts)
                if wsum == 0.0 and simple:
                    wlon = simple[0][0][0]
                    wlat = simple[0][0][1]
                rec = by_iso[iso].get(rid)
                if rec is None:
                    by_iso[iso][rid] = {
                        "id": rid,
                        "name": rname,
                        "area": area,
                        "lon": wlon,
                        "lat": wlat,
                        "rings": simple,
                    }
                else:
                    rec["area"] += area
                    rec["rings"].extend(simple)
                    if area > 0.0 and rec["area"] > 0.0:
                        rec["lon"] = wlon
                        rec["lat"] = wlat
        if pos != len(buf):
            fail(f"trailing bytes in {pack} at {pos} of {len(buf)}")
    return {iso: list(units.values()) for iso, units in by_iso.items()}


# --- clustering -----------------------------------------------------------

# A unit may seed a region only when it holds at least this share of the
# country's gridded population. Tiny distant islands otherwise take every
# slot and the populous mainland collapses into the remaining seeds.
SEED_SHARE = 0.02


def cluster_country(units: list[dict], weight_of) -> list[dict]:
    """Farthest-point seeds among populous ADM1 units.

    The first seed is the unit with the greatest population weight.
    Each later seed is the eligible unit farthest from the seeds already
    chosen. A unit is eligible when its weight is at least SEED_SHARE of
    the country total. If fewer than k units qualify, the k heaviest units
    are eligible instead. Every remaining unit, including islands below the
    share, joins the nearest seed. Ties break on ADM1 id.
    """
    k = target_count(len(units), sum(unit["area"] for unit in units))
    ordered = sorted(units, key=lambda unit: unit["id"])
    if k >= len(ordered):
        return [
            {
                "members": [unit],
                "min_id": unit["id"],
                "area": unit["area"],
                "lon": unit["lon"],
                "lat": unit["lat"],
            }
            for unit in ordered
        ]

    def seed_key(unit: dict):
        return (-weight_of(unit), -unit["area"], unit["id"])

    total = sum(weight_of(unit) for unit in ordered)
    eligible = [unit for unit in ordered if total > 0.0 and weight_of(unit) >= SEED_SHARE * total]
    if len(eligible) < k:
        eligible = sorted(ordered, key=seed_key)[:k]

    centers = [min(eligible, key=seed_key)]
    chosen = {centers[0]["id"]}
    while len(centers) < k:
        def far_key(unit: dict) -> tuple:
            dist = min(
                hav(unit["lon"], unit["lat"], center["lon"], center["lat"]) for center in centers
            )
            return (-dist, unit["id"])

        nxt = min((unit for unit in eligible if unit["id"] not in chosen), key=far_key)
        centers.append(nxt)
        chosen.add(nxt["id"])

    buckets: dict[str, list[dict]] = {center["id"]: [] for center in centers}
    for unit in ordered:
        best_id = centers[0]["id"]
        best = None
        for center in centers:
            dist = hav(unit["lon"], unit["lat"], center["lon"], center["lat"])
            key = (dist, center["id"])
            if best is None or key < best:
                best = key
                best_id = center["id"]
        buckets[best_id].append(unit)

    groups = []
    for center in centers:
        members = buckets[center["id"]]
        groups.append(
            {
                "members": members,
                "min_id": min(member["id"] for member in members),
                "area": sum(member["area"] for member in members),
                "lon": center["lon"],
                "lat": center["lat"],
            }
        )
    return groups


# --- grids and point in polygon ------------------------------------------

def read_aai(path: Path) -> tuple[dict, list[float]]:
    text = path.read_text(encoding="utf-8").splitlines()
    header = {}
    start = 0
    for i, line in enumerate(text):
        parts = line.split()
        if len(parts) == 2 and parts[0].lower() in {
            "ncols",
            "nrows",
            "xllcorner",
            "yllcorner",
            "cellsize",
            "nodata_value",
        }:
            key = parts[0].lower()
            header[key] = float(parts[1]) if key != "ncols" and key != "nrows" else int(float(parts[1]))
            start = i + 1
        else:
            break
    ncols = int(header["ncols"])
    nrows = int(header["nrows"])
    values: list[float] = []
    for line in text[start:]:
        if not line.strip():
            continue
        values.extend(float(x) for x in line.split())
    if len(values) != ncols * nrows:
        fail(f"{path} has {len(values)} cells, expected {ncols * nrows}")
    return header, values


def write_aai_from_tif(tif: Path, asc: Path) -> None:
    if asc.exists() and asc.stat().st_mtime >= tif.stat().st_mtime:
        return
    subprocess.check_call(["gdal_translate", "-q", "-of", "AAIGrid", str(tif), str(asc)])


def pip(lon: float, lat: float, ring: list[list[float]]) -> bool:
    inside = False
    j = len(ring) - 1
    for i in range(len(ring)):
        xi, yi = ring[i]
        xj, yj = ring[j]
        if (yi > lat) != (yj > lat):
            denom = (yj - yi) or 1e-30
            xint = (xj - xi) * (lat - yi) / denom + xi
            if lon < xint:
                inside = not inside
        j = i
    return inside


def unit_contains(unit: dict, lon: float, lat: float) -> bool:
    for ring in unit["rings"]:
        if pip(lon, lat, ring):
            return True
    return False


def choose_capital_unit(groups: list[dict], lon: float, lat: float):
    """Return (member, method) for the ADM1 unit that holds the capital.

    A simplified ring can cover a neighbour, so a point-in-polygon hit is
    kept only when that unit is the nearest centroid or its centroid is
    within 100 km of the capital. Otherwise the nearest centroid is used.
    """
    nearest = None
    hits = []
    for group in groups:
        for member in group["members"]:
            candidates = [member, *member.get("absorbed", [])]
            for candidate in candidates:
                dist = hav(lon, lat, candidate["lon"], candidate["lat"])
                key = (dist, candidate["id"])
                if nearest is None or key < nearest[0]:
                    nearest = (key, member)
                if unit_contains(candidate, lon, lat):
                    hits.append((dist, candidate["id"], member))
    if nearest is None:
        return None, "none"
    if hits:
        hits.sort()
        hit_dist, _hit_id, hit_member = hits[0]
        near_dist = nearest[0][0]
        if hit_member["id"] == nearest[1]["id"] or hit_dist <= 100.0:
            return hit_member, "capital_polygon"
        if hit_dist <= near_dist + 100.0:
            return hit_member, "capital_polygon"
    return nearest[1], "nearest_centroid"


# --- statistics -----------------------------------------------------------

def load_roster_countries(path: Path) -> list[dict]:
    countries = []
    cur = None
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if line == "[country]":
            cur = {}
            countries.append(cur)
            continue
        if cur is None or "=" not in line:
            continue
        key, value = line.split("=", 1)
        cur[key.strip()] = value.strip()
    return countries


def wb_by_iso(path: Path, roster: set[str]) -> dict[str, dict[int, float]]:
    data = json.loads(path.read_text(encoding="utf-8"))
    rows = data[1]
    out: dict[str, dict[int, float]] = defaultdict(dict)
    for row in rows:
        iso = row.get("countryiso3code") or ""
        if iso not in roster:
            iso = (row.get("country") or {}).get("id") or ""
        if iso not in roster:
            continue
        if row.get("value") is None:
            continue
        year = int(row["date"])
        out[iso][year] = float(row["value"])
    return out


def latest_in(series: dict[int, float], lo: int, hi: int) -> tuple[int, float] | None:
    years = [y for y in series if lo <= y <= hi]
    if not years:
        return None
    year = max(years)
    return year, series[year]


def latest_pair(pop: dict[int, float], gdp: dict[int, float], lo: int, hi: int):
    years = [y for y in range(hi, lo - 1, -1) if y in pop and y in gdp and pop[y] > 0 and gdp[y] > 0]
    if not years:
        return None
    year = years[0]
    return year, pop[year], gdp[year]


def load_cpi(path: Path) -> dict[str, float]:
    with zipfile.ZipFile(path) as book:
        shared = []
        root = ET.fromstring(book.read("xl/sharedStrings.xml"))
        for si in root.findall("m:si", NS):
            texts = [t.text or "" for t in si.iter("{http://purl.oclc.org/ooxml/spreadsheetml/main}t")]
            shared.append("".join(texts))
        sheet = ET.fromstring(book.read("xl/worksheets/sheet1.xml"))
    scores = {}
    for row in sheet.findall("m:sheetData/m:row", NS):
        cells = {}
        for cell in row.findall("m:c", NS):
            ref = cell.get("r") or ""
            col = "".join(ch for ch in ref if ch.isalpha())
            node = cell.find("m:v", NS)
            if node is None or node.text is None:
                continue
            if cell.get("t") == "s":
                cells[col] = shared[int(node.text)]
            else:
                cells[col] = node.text
        iso = cells.get("B", "")
        score = cells.get("D", "")
        if len(iso) != 3 or not iso.isalpha():
            continue
        try:
            scores[iso.upper()] = float(score)
        except ValueError:
            continue
    return scores


def load_uhc(path: Path, year: int = 2023) -> dict[str, float]:
    data = json.loads(path.read_text(encoding="utf-8"))
    out = {}
    for row in data["value"]:
        if row.get("SpatialDimType") != "COUNTRY":
            continue
        if int(row.get("TimeDim") or 0) != year:
            continue
        iso = row.get("SpatialDim") or ""
        if len(iso) != 3:
            continue
        value = row.get("NumericValue")
        if value is None:
            continue
        out[iso.upper()] = float(value)
    return out


def load_capitals(zip_path: Path) -> dict[str, tuple[float, float, str]]:
    with zipfile.ZipFile(zip_path) as archive:
        dbf_name = next(name for name in archive.namelist() if name.endswith(".dbf"))
        blob = archive.read(dbf_name)
    nrec = struct.unpack_from("<I", blob, 4)[0]
    header_len = struct.unpack_from("<H", blob, 8)[0]
    rec_len = struct.unpack_from("<H", blob, 10)[0]
    fields = []
    pos = 32
    while blob[pos] != 0x0D:
        name = blob[pos : pos + 11].split(b"\x00", 1)[0].decode("ascii")
        flen = blob[pos + 16]
        fields.append((name, flen))
        pos += 32
    capitals = {}
    pos = header_len
    for _ in range(nrec):
        rec = blob[pos : pos + rec_len]
        pos += rec_len
        if rec[:1] == b"*":
            continue
        off = 1
        row = {}
        for name, flen in fields:
            row[name] = rec[off : off + flen].decode("latin1").strip()
            off += flen
        iso = row.get("ADM0_A3", "")
        if len(iso) != 3 or iso in {"-99", "XXX"}:
            continue
        try:
            is_cap = float(row.get("ADM0CAP") or "0") == 1.0
        except ValueError:
            is_cap = False
        if not is_cap and "admin-0 capital" not in row.get("FEATURECLA", "").lower():
            continue
        try:
            lat = float(row["LATITUDE"])
            lon = float(row["LONGITUDE"])
        except (KeyError, ValueError):
            continue
        try:
            pop = float(row.get("POP_MAX") or "0")
        except ValueError:
            pop = 0.0
        prev = capitals.get(iso)
        if prev is None or pop > prev[2]:
            capitals[iso] = (lon, lat, pop)
    return {iso: (lon, lat, "") for iso, (lon, lat, _pop) in capitals.items()}


def largest_remainder(total: int, weights: list[float], keys: list[str]) -> list[int]:
    if total < 0:
        total = 0
    wsum = sum(weights)
    if wsum <= 0.0 or not weights:
        if not weights:
            return []
        # Equal split, remainder to the lexicographically first keys.
        base = total // len(weights)
        out = [base] * len(weights)
        order = sorted(range(len(weights)), key=lambda i: keys[i])
        for i in order[: total - base * len(weights)]:
            out[i] += 1
        return out
    raw = [total * w / wsum for w in weights]
    floors = [int(math.floor(x)) for x in raw]
    left = total - sum(floors)
    order = sorted(range(len(weights)), key=lambda i: (-(raw[i] - floors[i]), keys[i]))
    for i in order[:left]:
        floors[i] += 1
    return floors


def fmt(value: float, digits: int) -> str:
    return f"{value:.{digits}f}"


# --- main -----------------------------------------------------------------

def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--src", type=Path, required=True)
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--reuse-cache", action="store_true")
    args = parser.parse_args()
    src: Path = args.src
    cache_path = src / "adm1_cache.pkl"

    countries = load_roster_countries(ROSTER / "countries.gsd")
    roster_ids = [c["id"] for c in countries]
    roster_set = set(roster_ids)
    if len(roster_ids) != 195 or len(roster_set) != 195:
        fail(f"expected 195 roster countries, found {len(roster_ids)}")

    if args.reuse_cache and cache_path.exists():
        print(f"reusing {cache_path}", flush=True)
        with cache_path.open("rb") as handle:
            adm1 = pickle.load(handle)
    else:
        adm1 = load_adm1(BORDERS)
        with cache_path.open("wb") as handle:
            pickle.dump(adm1, handle, protocol=pickle.HIGHEST_PROTOCOL)
        print(f"cached ADM1 in {cache_path}", flush=True)
    units_by_iso: dict[str, list[dict]] = {}
    features = []
    idx = 1
    for iso in roster_ids:
        units = sorted(adm1.get(iso, []), key=lambda u: u["id"])
        units_by_iso[iso] = units
        for unit in units:
            unit["idx"] = idx
            features.append((unit["area"], idx, iso, unit))
            idx += 1
    features.sort(key=lambda item: (-item[0], item[1]))

    zone_index = "".join(f"{unit['idx']}\t{iso}\t{unit['id']}\n" for iso, units in units_by_iso.items() for unit in units)
    zone_index_path = src / "zone_index.txt"
    zones_tif = src / "zones.tif"
    pop_tif = src / "pop_01.tif"
    reuse_zones = (
        zone_index_path.is_file()
        and zone_index_path.read_text(encoding="utf-8") == zone_index
        and zones_tif.exists()
        and pop_tif.exists()
        and (src / "zones.asc").exists()
        and (src / "pop_01.asc").exists()
    )
    if reuse_zones:
        print("reusing ADM1 zone grid", flush=True)
    else:
        geojson_path = src / "adm1.geojson"
        collection = {"type": "FeatureCollection", "features": []}
        for _area, feature_idx, iso, member in features:
            polygons = [ring for ring in member["rings"] if len(ring) >= 4]
            if not polygons:
                continue
            collection["features"].append(
                {
                    "type": "Feature",
                    "properties": {"idx": feature_idx, "iso": iso, "adm1": member["id"]},
                    "geometry": {"type": "MultiPolygon", "coordinates": [[ring] for ring in polygons]},
                }
            )
        print(f"writing {geojson_path} ({len(collection['features'])} features)", flush=True)
        geojson_path.write_text(json.dumps(collection), encoding="utf-8")

        zones_tif.unlink(missing_ok=True)
        print("rasterizing ADM1", flush=True)
        raster_env = os.environ.copy()
        # One FeatureCollection of every ADM1 ring exceeds GDAL's default GeoJSON cap.
        raster_env["OGR_GEOJSON_MAX_OBJ_SIZE"] = "0"
        subprocess.check_call(
            [
                "gdal_rasterize",
                "-q",
                "-a",
                "idx",
                "-te",
                "-180",
                "-90",
                "180",
                "90",
                "-tr",
                "0.1",
                "0.1",
                "-ot",
                "UInt16",
                "-a_nodata",
                "0",
                "-init",
                "0",
                str(geojson_path),
                str(zones_tif),
            ],
            env=raster_env,
        )
        if not pop_tif.exists():
            fail(f"missing {pop_tif}")
        write_aai_from_tif(pop_tif, src / "pop_01.asc")
        write_aai_from_tif(zones_tif, src / "zones.asc")
        zone_index_path.write_text(zone_index, encoding="utf-8")
    pop_header, pop_values = read_aai(src / "pop_01.asc")
    zone_header, zone_values = read_aai(src / "zones.asc")
    if pop_header["ncols"] != zone_header["ncols"] or pop_header["nrows"] != zone_header["nrows"]:
        fail("population and zone grids differ")
    weight_by_idx = defaultdict(float)
    pop_total = 0.0
    for pop, zone in zip(pop_values, zone_values):
        if pop > 0.0:
            pop_total += pop
        z = int(zone)
        if z > 0 and pop > 0.0:
            weight_by_idx[z] += pop
    print(f"GHSL 0.1-degree sum (people) = {pop_total:.0f}", flush=True)

    pop_series = wb_by_iso(src / "wb_SP.POP.TOTL.json", roster_set)
    gdp_series = wb_by_iso(src / "wb_NY.GDP.MKTP.CD.json", roster_set)
    uem_series = wb_by_iso(src / "wb_SL.UEM.TOTL.ZS.json", roster_set)
    cpi = load_cpi(src / "cpi_try.bin")
    uhc = load_uhc(src / "who_uhc.json", 2023)
    capitals = load_capitals(src / "ne_110m_populated_places.zip")

    # Reference GDP per capita from countries that have both series in one year.
    ref_pop = 0.0
    ref_gdp = 0.0
    national = {}
    for iso in roster_ids:
        pair = latest_pair(pop_series.get(iso, {}), gdp_series.get(iso, {}), 2018, 2026)
        pop_only = latest_in(pop_series.get(iso, {}), 2018, 2026)
        uem = latest_in(uem_series.get(iso, {}), 2018, 2026)
        rec = {
            "pair": pair,
            "pop_only": pop_only,
            "uem": uem,
            "uhc": uhc.get(iso),
            "cpi": cpi.get(iso),
        }
        national[iso] = rec
        if pair is not None:
            _year, pop, gdp = pair
            ref_pop += pop
            ref_gdp += gdp
    if ref_pop <= 0.0:
        fail("no GDP/population pairs")
    ref_gdppc = ref_gdp / ref_pop
    print(f"reference GDP per capita USD = {ref_gdppc:.6f}", flush=True)

    grouped: dict[str, list[dict]] = {}
    for iso in roster_ids:
        units = units_by_iso[iso]
        if not units:
            grouped[iso] = []
            continue
        # geoBoundaries occasionally ships a degenerate ring (Namibia's Cunene
        # is 0.0003 km²). Attach those units to the nearest real sibling so
        # they do not become an empty sim region. Membership is still recorded.
        keep = [unit for unit in units if unit["area"] >= 0.01]
        tiny = [unit for unit in units if unit["area"] < 0.01]
        if keep and tiny:
            for unit in tiny:
                host = min(
                    keep,
                    key=lambda other, unit=unit: (
                        hav(unit["lon"], unit["lat"], other["lon"], other["lat"]),
                        other["id"],
                    ),
                )
                host.setdefault("absorbed", []).append(unit)
            units = keep
        groups = cluster_country(units, lambda unit: weight_by_idx.get(unit["idx"], 0.0))
        groups.sort(key=lambda group: group["min_id"])
        grouped[iso] = groups

    # Build sim regions.
    sim_regions: dict[str, list[dict]] = {}
    member_rows = []
    capital_member: dict[str, str] = {}
    capital_method: dict[str, str] = {}
    no_adm1 = []
    area_fallback = []
    area_gap = []
    for iso in roster_ids:
        groups = grouped[iso]
        if not groups:
            no_adm1.append(iso)
            sim_regions[iso] = [
                {
                    "id": f"{iso}_main",
                    "name": next(c["name"] for c in countries if c["id"] == iso),
                    "members": [],
                    "weight": 1.0,
                    "allocation": "no_adm1",
                }
            ]
            continue
        point = capitals.get(iso)
        if point is not None:
            member, method = choose_capital_unit(groups, point[0], point[1])
            if member is not None:
                capital_member[iso] = member["id"]
                capital_method[iso] = method
        built = []
        for group in groups:
            weight = 0.0
            listed = []
            for member in group["members"]:
                listed.append(member)
                listed.extend(member.get("absorbed", []))
            for member in listed:
                weight += weight_by_idx.get(member["idx"], 0.0)
                member_rows.append(
                    {
                        "iso3": iso,
                        "adm1_id": member["id"],
                        "adm1_name": member["name"],
                        "area_km2": f"{member['area']:.3f}",
                        "pop_weight": f"{weight_by_idx.get(member['idx'], 0.0):.3f}",
                    }
                )
            # Name from the capital's own ADM1 when this group contains it,
            # otherwise the member with the largest grid weight.
            cap_id = capital_member.get(iso)
            named = sorted(
                group["members"],
                key=lambda m, cap_id=cap_id: (
                    0 if m["id"] == cap_id else 1,
                    -weight_by_idx.get(m["idx"], 0.0),
                    -m["area"],
                    m["id"],
                ),
            )
            built.append(
                {
                    "name": named[0]["name"],
                    "alt": named[1]["name"] if len(named) > 1 else "",
                    "members": group["members"],
                    "weight": weight,
                    "area": group["area"],
                    "min_id": group["min_id"],
                    "allocation": "ghsl",
                }
            )
        if sum(g["weight"] for g in built) <= 0.0:
            area_fallback.append(iso)
            for g in built:
                g["weight"] = g["area"] if g["area"] > 0.0 else 1.0
                g["allocation"] = "area"
        else:
            # A first-level polygon smaller than a 0.1° cell can miss every
            # cell center. Give those groups the country's observed density
            # times their area, then the national total is still the World
            # Bank figure (largest remainder below). This does not invent a
            # national population.
            missing = [g for g in built if g["weight"] <= 0.0 and g["area"] > 0.0]
            positive_area = sum(g["area"] for g in built if g["weight"] > 0.0)
            if missing and positive_area > 0.0:
                area_gap.append(iso)
                density = sum(g["weight"] for g in built) / positive_area
                for g in missing:
                    g["weight"] = density * g["area"]
                    g["allocation"] = "ghsl_area_gap"
        # Ids and duplicate names.
        used_ids = set()
        used_names: dict[str, int] = {}
        built.sort(key=lambda g: g["min_id"])
        for g in built:
            base = slugify(g["name"])
            rid = f"{iso}_{base}"
            n = 2
            while rid in used_ids:
                rid = f"{iso}_{base}_{n}"
                n += 1
            used_ids.add(rid)
            g["id"] = rid
            count = used_names.get(g["name"], 0) + 1
            used_names[g["name"]] = count
            if count > 1 and g["alt"]:
                g["name"] = f"{g['name']} / {g['alt']}"
        for row, g in zip(
            [r for r in member_rows if r["iso3"] == iso and "region_id" not in r],
            # member_rows were appended in group order before sort. Re-attach by adm1 id.
            [],
        ):
            pass
        id_of_member = {}
        for g in built:
            for member in g["members"]:
                id_of_member[member["id"]] = g["id"]
                for absorbed in member.get("absorbed", []):
                    id_of_member[absorbed["id"]] = g["id"]
        for row in member_rows:
            if row["iso3"] == iso:
                row["region_id"] = id_of_member[row["adm1_id"]]
        sim_regions[iso] = built

    # Capitals. The region id is the group that contains the capital's ADM1.
    capital_of = {}
    for iso in roster_ids:
        regions = sim_regions[iso]
        member_id = capital_member.get(iso)
        chosen = None
        if member_id is not None:
            for region in regions:
                if any(member["id"] == member_id for member in region["members"]):
                    chosen = region["id"]
                    break
        if chosen is None:
            chosen = regions[0]["id"]
            capital_method[iso] = "single_region" if len(regions) == 1 else "first_region"
        capital_of[iso] = chosen

    # Population allocation and game fields.
    gaps = {
        "population": [],
        "gdp": [],
        "unemployment": [],
        "healthcare": [],
        "corruption": [],
    }
    observed_rows = []
    region_out = []
    for iso in roster_ids:
        rec = national[iso]
        regions = sim_regions[iso]
        pair = rec["pair"]
        pop_only = rec["pop_only"]
        if pair is not None:
            pop_year, pop_value, gdp_value = pair
            gdppc = gdp_value / pop_value
            gdp_game = 1000.0 * (gdppc / ref_gdppc)
        else:
            pop_year = pop_value = gdp_value = gdppc = gdp_game = None
            if pop_only is not None:
                pop_year, pop_value = pop_only
            else:
                gaps["population"].append(iso)
        if gdp_game is None:
            gaps["gdp"].append(iso)
        uem = rec["uem"]
        uem_frac = None
        if uem is None:
            gaps["unemployment"].append(iso)
        else:
            uem_frac = uem[1] / 100.0
            if uem_frac < 0.0 or uem_frac > 1.0:
                gaps["unemployment"].append(f"{iso} (out of range {uem[1]})")
                uem_frac = None
        uhc_value = rec["uhc"]
        health = None
        if uhc_value is None:
            gaps["healthcare"].append(iso)
        else:
            health = uhc_value / 100.0
            if health < 0.0 or health > 1.0:
                gaps["healthcare"].append(f"{iso} (out of range {uhc_value})")
                health = None
        cpi_score = rec["cpi"]
        corruption = None
        if cpi_score is None:
            gaps["corruption"].append(iso)
        else:
            corruption = (100.0 - cpi_score) / 100.0
            if corruption < 0.0 or corruption > 1.0:
                gaps["corruption"].append(f"{iso} (out of range {cpi_score})")
                corruption = None

        if pop_value is not None:
            total_people = int(round(pop_value))
            shares = largest_remainder(
                total_people,
                [r["weight"] for r in regions],
                [r["id"] for r in regions],
            )
        else:
            total_people = None
            shares = [None] * len(regions)
        # Regional GDP apportions the country's game GDP (one copy of the
        # per-capita index per region, summed) by population share, so the
        # country total is unchanged and a secession moves its own share.
        # Equal shares when any region lacks a population.
        apportion = all(s is not None and s > 0 for s in shares)
        for region, people in zip(regions, shares):
            region["population"] = people
            if gdp_game is None:
                region["gdp_game"] = None
            elif apportion:
                region["gdp_game"] = gdp_game * len(regions) * people / sum(shares)
            else:
                region["gdp_game"] = gdp_game
            region["unemployment"] = uem_frac
            region["healthcare"] = health
            region_out.append(region | {"iso": iso})
        observed_rows.append(
            {
                "iso3": iso,
                "population": "" if pop_value is None else f"{pop_value:.0f}",
                "population_year": "" if pop_year is None else str(pop_year),
                "gdp_current_usd": "" if gdp_value is None else f"{gdp_value:.0f}",
                "gdp_year": "" if pair is None else str(pair[0]),
                "gdp_per_capita_usd": "" if gdppc is None else f"{gdppc:.6f}",
                "gdp_game": "" if gdp_game is None else f"{gdp_game:.6f}",
                "unemployment_percent": "" if uem is None or uem_frac is None else f"{uem[1]:.6f}",
                "unemployment_year": "" if uem is None or uem_frac is None else str(uem[0]),
                "uhc_index_2023": "" if health is None else f"{uhc_value:.4f}",
                "cpi_2025": "" if corruption is None else f"{cpi_score:.4f}",
                "corruption_game": "" if corruption is None else f"{corruption:.4f}",
                "capital_region": capital_of[iso],
                "capital_method": capital_method[iso],
                "region_count": str(len(regions)),
                "allocation": (
                    "area"
                    if any(r["allocation"] == "area" for r in regions)
                    else "ghsl_area_gap"
                    if any(r["allocation"] == "ghsl_area_gap" for r in regions)
                    else regions[0]["allocation"]
                ),
            }
        )
        # Stash corruption on the country via observed row only; rewrite countries below.
        rec["corruption"] = corruption

    region_count = sum(len(sim_regions[iso]) for iso in roster_ids)
    people_sum = sum(r["population"] or 0 for iso in roster_ids for r in sim_regions[iso])
    print(f"sim regions = {region_count}", flush=True)
    print(f"allocated people = {people_sum}", flush=True)
    print(f"no ADM1 = {len(no_adm1)} {', '.join(no_adm1)}", flush=True)
    print(f"area fallback = {len(area_fallback)} {', '.join(area_fallback)}", flush=True)
    print(f"area gap fill = {len(area_gap)} {', '.join(area_gap)}", flush=True)
    zero_pop = [
        f"{iso}:{r['id']}"
        for iso in roster_ids
        for r in sim_regions[iso]
        if r["population"] == 0
    ]
    print(f"zero population regions = {len(zero_pop)} {' '.join(zero_pop[:12])}", flush=True)
    for label, isos in gaps.items():
        print(f"gap {label} ({len(isos)}): {', '.join(isos)}", flush=True)

    # Show a few large countries.
    for iso in ("USA", "CHN", "IND", "BRA", "RUS", "FRA", "DEU", "NGA", "GBR", "JPN", "MEX", "IDN", "MLT", "TUR"):
        regs = sim_regions[iso]
        print(f"{iso} k={len(regs)} " + "; ".join(f"{r['name']}={r['population']}" for r in regs), flush=True)

    seen_ids: set[str] = set()
    for iso in roster_ids:
        ids = {region["id"] for region in sim_regions[iso]}
        if capital_of[iso] not in ids:
            fail(f"{iso} capital_region {capital_of[iso]} is not one of its regions")
        for region in sim_regions[iso]:
            if region["id"] in seen_ids:
                fail(f"duplicate region id {region['id']}")
            seen_ids.add(region["id"])
            if not region["id"].replace("_", "").isalnum():
                fail(f"invalid region id {region['id']}")
            if len(region["id"]) > 64:
                fail(f"region id too long {region['id']}")
            if "#" in region["name"] or "\n" in region["name"]:
                fail(f"region name breaks gsd comments: {region['name']}")

    if not args.write:
        print("dry run (pass --write to replace roster files)")
        return

    observed = ROSTER / "observed"
    observed.mkdir(exist_ok=True)
    scale = {
        "retrieval_date": "2026-12-16",
        "gdp_game_at_reference": 1000.0,
        "reference_gdp_per_capita_usd": ref_gdppc,
        "reference_definition": (
            "Sum of World Bank GDP (current US$) divided by sum of population, "
            "over roster countries that have both values in the same latest year "
            "from 2018 through 2026."
        ),
        "reference_population": ref_pop,
        "reference_gdp_current_usd": ref_gdp,
        "sim_region_count": region_count,
        "grouping_rule": (
            "Every country is grouped. k scales with log land area and sqrt(ADM1 count), "
            "capped at 12. Area under 500 km2 → 1; under 5,000 → at most 2; under 25,000 → at most 3. "
            "Seeds are farthest-point among populous units. Each other unit joins the nearest seed."
        ),
    }
    (observed / "scale.json").write_text(json.dumps(scale, indent=2) + "\n", encoding="utf-8")

    economy_path = observed / "economy.json"
    if economy_path.exists():
        economy = json.loads(economy_path.read_text(encoding="utf-8"))["countries"]
        econ_keys = (
            "debt_to_gdp_percent",
            "debt_to_gdp_year",
            "debt_to_gdp_source",
            "debt_basis",
            "debt_game",
            "inflation_percent",
            "inflation_year",
            "inflation_source",
            "inflation_game",
            "tax_revenue_percent",
            "tax_revenue_year",
            "tax_revenue_source",
            "tax_revenue_share",
        )
        for row in observed_rows:
            extra = economy.get(row["iso3"], {})
            for key in econ_keys:
                value = extra.get(key, "")
                row[key] = "" if value is None else value

    with (observed / "national_statistics.csv").open("w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(observed_rows[0].keys()))
        writer.writeheader()
        writer.writerows(observed_rows)

    member_rows.sort(key=lambda r: (r["iso3"], r["region_id"], r["adm1_id"]))
    with (observed / "region_members.csv").open("w", encoding="utf-8", newline="") as handle:
        fields = ["iso3", "region_id", "adm1_id", "adm1_name", "area_km2", "pop_weight"]
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for row in member_rows:
            writer.writerow({key: row[key] for key in fields})

    country_lines = [
        "# Real-country roster: 193 UN Member States + 2 UN observer States (195).",
        "# Identifiers are unchanged (UN membership + ISO 3166-1 alpha-2/alpha-3).",
        "# Numeric fields that are present are real statistics or a documented",
        "# conversion of them. See SOURCES.md.",
        "#",
        "# corruption = (100 - Transparency International CPI 2025 score) / 100.",
        "# CPI 100 is 'very clean'; this field rises as perceived corruption rises.",
        "# Countries with no CPI score omit corruption.",
        "#",
        "# debt, inflation, and tax_revenue_share are kept from the previous",
        "# countries.gsd. They are filled from observed/economy.json. See SOURCES.md.",
        "# government, leader, active_personnel, and military_gdp_share are kept",
        "# from the previous countries.gsd. See SOURCES.md and observed/politics.json.",
        "",
    ]
    for country in countries:
        iso = country["id"]
        country_lines.append("[country]")
        country_lines.append(f"id = {iso}")
        country_lines.append(f"name = {country['name']}")
        country_lines.append(f"iso2 = {country['iso2']}")
        country_lines.append(f"capital_region = {capital_of[iso]}")
        corruption = national[iso]["corruption"]
        if corruption is not None:
            country_lines.append(f"corruption = {fmt(corruption, 4)}")
        for key in (
            "debt",
            "inflation",
            "tax_revenue_share",
            "government",
            "leader",
            "active_personnel",
            "military_gdp_share",
        ):
            if country.get(key):
                country_lines.append(f"{key} = {country[key]}")
        country_lines.append("")
    (ROSTER / "countries.gsd").write_text("\n".join(country_lines).rstrip() + "\n", encoding="utf-8")

    region_lines = [
        "# Sim regions grouped from geoBoundaries ADM1 units in data/borders.",
        "# Grouping rule and licenses: SOURCES.md. Membership: observed/region_members.csv.",
        "#",
        "# unrest is NOT a statistic. No open global source exists for it. Every",
        "# region uses 0.10 so the required field is explicit and uniform.",
        "#",
        "# population is people (World Bank national total, latest year 2018-2026",
        "# shared with GDP when both exist, allocated by GHS-POP 2025 cell sums).",
        f"# gdp = 1000 * (national GDP per capita / {ref_gdppc:.6f}).",
        "# 1000 is the simulation's existing neutral GDP. A country's game GDP is",
        "# 1000 * region_count * (index), so its national total is the sum of its",
        "# regions. Each region's gdp is that total apportioned by population share",
        "# (equal shares when a region lacks population). Raw USD is in",
        "# observed/national_statistics.csv.",
        "# unemployment is the ILO modelled rate as a fraction (national, on each region).",
        "# healthcare is the WHO UHC service coverage index for 2023 divided by 100.",
        "# food, energy, materials, education, infrastructure, and crime are omitted",
        "# on purpose. See SOURCES.md.",
        "",
    ]
    for iso in roster_ids:
        for region in sim_regions[iso]:
            region_lines.append("[region]")
            region_lines.append(f"id = {region['id']}")
            region_lines.append(f"country = {iso}")
            # Display name only: ids stay derived from the raw upstream name
            # so saved games and capital_region references keep resolving.
            region_lines.append(f"name = {repair_mojibake(region['name'])}")
            region_lines.append("unrest = 0.10")
            if region["population"] is not None:
                region_lines.append(f"population = {region['population']}")
            if region["gdp_game"] is not None:
                region_lines.append(f"gdp = {fmt(region['gdp_game'], 6)}")
            if region["unemployment"] is not None:
                region_lines.append(f"unemployment = {fmt(region['unemployment'], 4)}")
            if region["healthcare"] is not None:
                region_lines.append(f"healthcare = {fmt(region['healthcare'], 4)}")
            region_lines.append("")
    (ROSTER / "regions.gsd").write_text("\n".join(region_lines).rstrip() + "\n", encoding="utf-8")

    # Machine-readable gap list for the README writer / review.
    # The economy block is maintained with observed/economy.json, not recomputed here.
    gaps_path = observed / "gaps.json"
    previous_economy = None
    if gaps_path.exists():
        previous_economy = json.loads(gaps_path.read_text(encoding="utf-8")).get("economy")
    gap_payload = {
        "no_adm1": no_adm1,
        "area_fallback": area_fallback,
        "area_gap": area_gap,
        "gaps": gaps,
        "region_count": region_count,
        "allocated_people": people_sum,
        "ghsl_cell_sum": pop_total,
    }
    if previous_economy is not None:
        gap_payload["economy"] = previous_economy
    (observed / "gaps.json").write_text(
        json.dumps(gap_payload, indent=2)
        + "\n",
        encoding="utf-8",
    )
    print("wrote roster", flush=True)


if __name__ == "__main__":
    main()
