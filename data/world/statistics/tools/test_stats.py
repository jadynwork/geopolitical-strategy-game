#!/usr/bin/env python3
"""Tests for the statistics pipeline. Standard library only.

    python -m unittest discover -s data/world/statistics/tools -p "test_*.py"

The fixture tests build a tiny cache in a temporary folder, so they need no
network. The last test validates the committed indicators.csv when present.
"""

from __future__ import annotations

import csv
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import build_stats  # noqa: E402
import fetch_stats  # noqa: E402
import roster_audit  # noqa: E402
import validate_stats  # noqa: E402

SOURCES = {
    "format": 1,
    "window": {"min_year": 2018, "max_year": 2026},
    "providers": {
        "worldbank_wdi": {"name": "WB", "url_template": "https://wb/{code}",
                          "metadata_template": "https://wb/meta/{code}",
                          "license": "CC-BY-4.0", "license_url": "x", "citation": "WB"},
        "imf_weo": {"name": "IMF", "url_template": "https://imf/{code}",
                    "license": "IMF-terms-attribution", "license_url": "y",
                    "citation": "IMF", "estimate_from_retrieval_year": True},
    },
    "licenses": {"CC-BY-4.0": {}, "IMF-terms-attribution": {}},
    "indicators": [
        {"id": "population", "category": "population", "provider": "worldbank_wdi",
         "code": "SP.POP.TOTL", "unit": "people", "min": 0, "max": 2e9},
        {"id": "gov_revenue_pct_gdp", "category": "government_finance", "provider": "imf_weo",
         "code": "GGR_NGDP", "unit": "percent of GDP", "min": 0, "max": 200},
    ],
}

ROSTER = "[country]\nid = AAA\nname = A\n\n[country]\nid = BBB\nname = B\n\n[country]\nid = PSE\nname = P\n\n[region]\nid = AAA_x\n"


def wb_body(rows):
    return json.dumps([{"page": 1, "pages": 1, "per_page": 20000, "total": len(rows)},
                       [{"countryiso3code": iso, "date": str(y), "value": v, "obs_status": f}
                        for iso, y, v, f in rows]]).encode()


def imf_body(code, values):
    return json.dumps({"values": {code: values}}).encode()


class Fixture:
    def __init__(self, tmp: Path, wb_rows, imf_values, retrieved="2026-12-17T00:00:00Z"):
        self.cache = tmp / "cache"
        self.cache.mkdir()
        self.roster = tmp / "countries.gsd"
        self.roster.write_text(ROSTER, encoding="utf-8")
        files = {
            "worldbank_wdi__SP.POP.TOTL__data.json": wb_body(wb_rows),
            "worldbank_wdi__SP.POP.TOTL__meta.json": json.dumps(
                [{}, [{"name": "Population", "source": {"value": "WDI"},
                       "sourceOrganization": "UN", "sourceNote": "def"}]]).encode(),
            "imf_weo__GGR_NGDP__data.json": imf_body("GGR_NGDP", imf_values),
        }
        manifest = {"files": {}}
        for name, body in files.items():
            (self.cache / name).write_bytes(body)
            manifest["files"][name] = {"url": "u", "sha256": hashlib.sha256(body).hexdigest(),
                                       "retrieved_utc": retrieved, "bytes": len(body)}
        (self.cache / "manifest.json").write_text(json.dumps(manifest))

    def build(self):
        ids = build_stats.read_roster(self.roster)
        rows, prov = build_stats.build(self.cache, ids, SOURCES)
        return ids, rows, prov


def by_key(rows):
    return {(r["iso3"], r["indicator"]): r for r in rows}


class BuildTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def default_fixture(self):
        return Fixture(
            self.tmp,
            wb_rows=[("AAA", 2024, 1000, ""), ("AAA", 2023, 900, ""),
                     ("BBB", 2015, 50, ""),             # too old -> missing
                     ("PSE", 2024, None, ""), ("PSE", 2022, 5000000, "E"),  # estimate flag
                     ("WLD", 2024, 8e9, "")],           # aggregate, not roster
            imf_values={"AAA": {"2025": 30.5, "2026": 31.0, "2030": 33.0},
                        "WBG": {"2026": 20.0},          # only a projection
                        "BBB": {}})

    def test_roster_reads_only_country_ids(self):
        f = self.default_fixture()
        self.assertEqual(build_stats.read_roster(f.roster), ["AAA", "BBB", "PSE"])

    def test_latest_observation_is_sourced(self):
        _, rows, _ = self.default_fixture().build()
        r = by_key(rows)[("AAA", "population")]
        self.assertEqual((r["value"], r["year"], r["status"]), ("1000", "2024", "sourced"))
        self.assertEqual(r["license"], "CC-BY-4.0")
        self.assertEqual(r["retrieved"], "2026-12-17")

    def test_old_value_is_missing_not_carried_forward(self):
        _, rows, _ = self.default_fixture().build()
        r = by_key(rows)[("BBB", "population")]
        self.assertEqual((r["value"], r["year"], r["status"]), ("", "", "missing"))
        self.assertIn("2015", r["note"])

    def test_provider_estimate_flag_is_estimated(self):
        _, rows, _ = self.default_fixture().build()
        r = by_key(rows)[("PSE", "population")]
        self.assertEqual((r["status"], r["year"]), ("estimated", "2022"))
        self.assertTrue(r["note"])

    def test_imf_prefers_observation_over_projection(self):
        _, rows, _ = self.default_fixture().build()
        r = by_key(rows)[("AAA", "gov_revenue_pct_gdp")]
        self.assertEqual((r["value"], r["year"], r["status"]), ("30.5", "2025", "sourced"))

    def test_imf_projection_only_is_estimated_and_wbg_maps_to_pse(self):
        _, rows, _ = self.default_fixture().build()
        r = by_key(rows)[("PSE", "gov_revenue_pct_gdp")]
        self.assertEqual((r["value"], r["year"], r["status"]), ("20", "2026", "estimated"))

    def test_every_country_indicator_pair_has_one_row(self):
        ids, rows, _ = self.default_fixture().build()
        self.assertEqual(len(rows), len(ids) * len(SOURCES["indicators"]))
        self.assertNotIn("WLD", {r["iso3"] for r in rows})

    def test_tampered_cache_is_refused(self):
        f = self.default_fixture()
        (f.cache / "imf_weo__GGR_NGDP__data.json").write_bytes(b"{}")
        with self.assertRaises(build_stats.BuildError):
            f.build()

    def test_non_finite_values_are_dropped(self):
        f = Fixture(self.tmp, wb_rows=[("AAA", 2024, "NaN", ""), ("BBB", 2024, "inf", "")],
                    imf_values={})
        _, rows, _ = f.build()
        k = by_key(rows)
        self.assertEqual(k[("AAA", "population")]["status"], "missing")
        self.assertEqual(k[("BBB", "population")]["status"], "missing")

    def test_out_of_range_value_is_rejected_as_missing(self):
        f = Fixture(self.tmp, wb_rows=[("AAA", 2024, -5, ""), ("BBB", 2024, 3e9, "")],
                    imf_values={})
        _, rows, _ = f.build()
        k = by_key(rows)
        for iso in ("AAA", "BBB"):
            r = k[(iso, "population")]
            self.assertEqual((r["value"], r["year"], r["status"]), ("", "", "missing"))
            self.assertIn("rejected", r["note"])
            self.assertIn("2024", r["note"])

    def test_values_round_trip_exactly(self):
        for v in (1385450123456.789, 0.941327123456789, -7.1, 30769700000000.0, 2.0, 1e-7):
            self.assertEqual(float(build_stats.fmt_value(v)), v)
        self.assertEqual(build_stats.fmt_value(30769700000000.0), "30769700000000")

    def test_build_output_validates(self):
        f = self.default_fixture()
        ids, rows, prov = f.build()
        build_stats.write_outputs(self.tmp / "out", rows, prov)
        with (self.tmp / "out" / "indicators.csv").open(encoding="utf-8") as h:
            reader = csv.DictReader(h)
            errors, _ = validate_stats.validate(list(reader), reader.fieldnames, SOURCES, ids)
        self.assertEqual(errors, [])
        self.assertEqual(prov["indicators"]["population"]["counts"],
                         {"sourced": 1, "estimated": 1, "missing": 1})


class ValidateTests(unittest.TestCase):
    ids = ["AAA", "BBB", "PSE"]

    def rows(self):
        base = {"unit": "people", "provider": "worldbank_wdi", "source_code": "SP.POP.TOTL",
                "license": "CC-BY-4.0", "retrieved": "2026-12-17", "note": ""}
        imf = {"unit": "percent of GDP", "provider": "imf_weo", "source_code": "GGR_NGDP",
               "license": "IMF-terms-attribution", "retrieved": "2026-12-17", "note": ""}
        out = []
        for iso in self.ids:
            out.append({"iso3": iso, "indicator": "population", "value": "10", "year": "2024",
                        "status": "sourced", **base})
            out.append({"iso3": iso, "indicator": "gov_revenue_pct_gdp", "value": "", "year": "",
                        "status": "missing", **{**imf, "note": "none"}})
        return out

    def check(self, rows):
        return validate_stats.validate(rows, build_stats.COLUMNS, SOURCES, self.ids)[0]

    def test_clean_rows_pass(self):
        self.assertEqual(self.check(self.rows()), [])

    def test_nan_and_inf_rejected(self):
        for bad in ("nan", "inf", "-infinity", "abc"):
            rows = self.rows()
            rows[0]["value"] = bad
            self.assertTrue(any("finite" in e for e in self.check(rows)), bad)

    def test_out_of_range_rejected(self):
        rows = self.rows()
        rows[0]["value"] = "-1"
        self.assertTrue(any("outside" in e for e in self.check(rows)))

    def test_missing_with_value_rejected(self):
        rows = self.rows()
        rows[1]["value"] = "12"
        self.assertTrue(any("carries a value" in e for e in self.check(rows)))

    def test_missing_without_note_rejected(self):
        rows = self.rows()
        rows[1]["note"] = ""
        self.assertTrue(any("no note" in e for e in self.check(rows)))

    def test_estimated_without_note_rejected(self):
        rows = self.rows()
        rows[0]["status"] = "estimated"
        self.assertTrue(any("estimated row" in e for e in self.check(rows)))

    def test_unknown_status_rejected(self):
        rows = self.rows()
        rows[0]["status"] = "guessed"
        self.assertTrue(any("status" in e for e in self.check(rows)))

    def test_duplicate_and_absent_rows_rejected(self):
        rows = self.rows()
        rows.append(dict(rows[0]))
        del rows[2]
        errs = self.check(rows)
        self.assertTrue(any("duplicate" in e for e in errs))
        self.assertTrue(any("no row" in e for e in errs))

    def test_non_roster_country_rejected(self):
        rows = self.rows()
        rows[0]["iso3"] = "ZZZ"
        self.assertTrue(any("not a roster country" in e for e in self.check(rows)))

    def test_license_and_source_must_match_catalog(self):
        rows = self.rows()
        rows[0]["license"] = "proprietary"
        rows[0]["source_code"] = "XX"
        errs = self.check(rows)
        self.assertTrue(any("license" in e for e in errs))
        self.assertTrue(any("source_code" in e for e in errs))

    def test_year_outside_window_rejected(self):
        rows = self.rows()
        rows[0]["year"] = "2010"
        self.assertTrue(any("window" in e for e in self.check(rows)))


class FetchPlanTests(unittest.TestCase):
    def test_plan_covers_every_indicator_once(self):
        plan = fetch_stats.planned_requests(SOURCES)
        self.assertEqual([p["file"] for p in plan], [
            "worldbank_wdi__SP.POP.TOTL__data.json",
            "worldbank_wdi__SP.POP.TOTL__meta.json",
            "imf_weo__GGR_NGDP__data.json"])
        self.assertEqual(plan[0]["url"], "https://wb/SP.POP.TOTL")

    def test_real_catalog_is_consistent(self):
        sources = json.loads(build_stats.SOURCES.read_text(encoding="utf-8"))
        ids = [i["id"] for i in sources["indicators"]]
        self.assertEqual(len(ids), len(set(ids)))
        for ind in sources["indicators"]:
            self.assertIn(ind["provider"], sources["providers"])
            lic = ind.get("license", sources["providers"][ind["provider"]]["license"])
            self.assertIn(lic, sources["licenses"])
            self.assertLess(ind["min"], ind["max"])


class RosterAuditTests(unittest.TestCase):
    def stat(self, iso, ind, value, year, status="sourced"):
        return {(iso, ind): {"value": value, "year": year, "status": status}}

    def national(self, **kw):
        base = {"iso3": "AAA", "debt_to_gdp_percent": "50", "debt_to_gdp_year": "2025",
                "debt_to_gdp_source": "imf_weo_ggxwdg_ngdp", "inflation_percent": "3.9",
                "inflation_year": "2025", "inflation_source": "fallback_median",
                "tax_revenue_percent": "10", "tax_revenue_year": "2023",
                "tax_revenue_source": "wb_gc_tax_totl_gd_zs"}
        base.update(kw)
        return [base]

    def findings(self, stats, politics=None):
        rows = roster_audit.audit(stats, self.national(), politics or {})
        return {r["field"]: r["finding"] for r in rows}

    def test_findings(self):
        stats = {}
        stats.update(self.stat("AAA", "gov_gross_debt_pct_gdp", "50.2", "2025"))
        stats.update(self.stat("AAA", "inflation_cpi_pct", "", "", "missing"))
        stats.update(self.stat("AAA", "inflation_cpi_pct_imf", "4.1", "2025"))
        stats.update(self.stat("AAA", "tax_revenue_pct_gdp", "11", "2024"))
        f = self.findings(stats, {"military_gdp_share_median_countries": ["AAA"]})
        self.assertEqual(f["debt_to_gdp_percent"], "ok")
        self.assertEqual(f["inflation_percent"], "median_has_source")
        self.assertEqual(f["tax_revenue_percent"], "newer_value")
        self.assertEqual(f["military_gdp_share"], "median_no_source")

    def test_roster_projection_year_is_flagged(self):
        stats = self.stat("AAA", "gov_gross_debt_pct_gdp", "48", "2024")
        self.assertEqual(self.findings(stats)["debt_to_gdp_percent"], "roster_later_year")

    def test_same_year_disagreement(self):
        stats = self.stat("AAA", "gov_gross_debt_pct_gdp", "60", "2025")
        self.assertEqual(self.findings(stats)["debt_to_gdp_percent"], "differs")


class CommittedDatasetTest(unittest.TestCase):
    def test_committed_indicators_validate(self):
        path = build_stats.PACK / "indicators.csv"
        if not path.exists():
            self.skipTest("indicators.csv not generated yet")
        self.assertEqual(validate_stats.main(["--csv", str(path), "--quiet"]), 0)


if __name__ == "__main__":
    unittest.main()
