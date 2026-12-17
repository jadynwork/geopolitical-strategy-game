#!/usr/bin/env python3
"""Download the raw responses that build_stats.py turns into indicators.csv.

Every URL comes from ../sources.json. Each response is written unchanged to
the cache directory, and cache/manifest.json records the URL, the file name,
its SHA-256, its size, and the UTC time it was retrieved. build_stats.py
refuses a cache whose files do not match that manifest, so a build is always
traceable to the exact bytes that were downloaded.

Standard library only. Usage:

    python fetch_stats.py --out <cache-dir>
    python fetch_stats.py --out <cache-dir> --only SP.POP.TOTL,GGR_NGDP
    python fetch_stats.py --list-urls          # print URLs, download nothing
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import sys
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
SOURCES = HERE.parent / "sources.json"
USER_AGENT = "gsg-statistics-fetch/1 (+open data pipeline)"


def cache_name(provider: str, code: str, kind: str = "data") -> str:
    """File name for one response. Stable so that rebuilds find it."""
    safe = code.replace("/", "_")
    return f"{provider}__{safe}__{kind}.json"


def planned_requests(sources: dict, only: set[str] | None = None) -> list[dict]:
    """Every (url, file) pair the catalog needs, in catalog order."""
    out: list[dict] = []
    seen: set[str] = set()
    for ind in sources["indicators"]:
        if only and ind["code"] not in only and ind["id"] not in only:
            continue
        prov = sources["providers"][ind["provider"]]
        reqs = [("data", prov["url_template"])]
        if "metadata_template" in prov:
            reqs.append(("meta", prov["metadata_template"]))
        for kind, template in reqs:
            name = cache_name(ind["provider"], ind["code"], kind)
            if name in seen:
                continue
            seen.add(name)
            out.append({"url": template.format(code=ind["code"]), "file": name,
                        "provider": ind["provider"], "code": ind["code"], "kind": kind})
    return out


def download(url: str, attempts: int = 4) -> bytes:
    last: Exception | None = None
    for i in range(attempts):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT,
                                                       "Accept": "application/json"})
            with urllib.request.urlopen(req, timeout=60) as resp:
                body = resp.read()
            doc = json.loads(body)  # refuse HTML error pages and truncated bodies
            if isinstance(doc, dict) and "api" in doc and not doc.get("values"):
                # The IMF DataMapper answers an unknown code with an empty
                # document. Treat that as a failure, not as data.
                raise RuntimeError("IMF response has no values (unknown or retired code?)")
            return body
        except Exception as exc:  # noqa: BLE001 - retried, then reported
            last = exc
            if "no values" in str(exc):
                break
            time.sleep(2 * (i + 1))
    raise RuntimeError(f"{url}: {last}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path, help="cache directory")
    ap.add_argument("--only", help="comma-separated indicator ids or source codes")
    ap.add_argument("--list-urls", action="store_true")
    args = ap.parse_args(argv)

    sources = json.loads(SOURCES.read_text(encoding="utf-8"))
    only = set(args.only.split(",")) if args.only else None
    plan = planned_requests(sources, only)

    if args.list_urls:
        for req in plan:
            print(f"{req['file']}\t{req['url']}")
        return 0
    if not args.out:
        ap.error("--out is required unless --list-urls is given")

    args.out.mkdir(parents=True, exist_ok=True)
    manifest_path = args.out / "manifest.json"
    manifest = {"files": {}}
    if manifest_path.exists():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))

    failures = []
    for req in plan:
        try:
            body = download(req["url"])
        except RuntimeError as exc:
            failures.append(str(exc))
            print(f"FAIL {req['file']}: {exc}", file=sys.stderr)
            continue
        (args.out / req["file"]).write_bytes(body)
        manifest["files"][req["file"]] = {
            "url": req["url"],
            "provider": req["provider"],
            "code": req["code"],
            "kind": req["kind"],
            "sha256": hashlib.sha256(body).hexdigest(),
            "bytes": len(body),
            "retrieved_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        }
        # Write after every file so an interrupted run keeps what it fetched.
        with manifest_path.open("w", encoding="utf-8", newline="\n") as handle:
            handle.write(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
        print(f"ok   {req['file']} ({len(body)} bytes)", flush=True)
    if failures:
        print(f"{len(failures)} download(s) failed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
