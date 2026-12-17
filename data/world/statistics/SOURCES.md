# Statistics sources and licenses

Every value in `indicators.csv` comes from one of the providers below, through
the URL recorded in `provenance.json` with the SHA-256 of the response.
The per-indicator license is the `license` column, defined in `sources.json`.

## Providers

| Provider | Access | License id | Terms |
|----------|--------|------------|-------|
| World Bank, World Development Indicators | API v2, `https://api.worldbank.org/v2/country/all/indicator/{code}` | `CC-BY-4.0` | The [World Bank Data Catalog](https://datacatalog.worldbank.org/public-licenses) licenses its open datasets CC BY 4.0 unless a dataset says otherwise. Cite “World Bank, World Development Indicators” and the upstream source named in `provenance.json` (`metadata.source_organization`). |
| IMF, World Economic Outlook (DataMapper) | `https://www.imf.org/external/datamapper/api/v1/{code}` | `IMF-terms-attribution` | [IMF Copyright and Usage](https://www.imf.org/en/About/copyright-and-terms), *Special Terms for Statistical Data*: data may be copied, distributed, and used to create derivative works, with accurate attribution to the IMF and an explicit statement of any material transformation. **Commercial reuse requires permission from copyright@imf.org.** |

## Indicators with stricter upstream terms

| Indicator | License id | Why |
|-----------|-----------|-----|
| `military_expenditure_pct_gdp` (`MS.MIL.XPND.GD.ZS`) | `SIPRI-via-WB` | The World Bank redistributes SIPRI Military Expenditure Database shares. SIPRI asks for attribution and limits commercial reuse of its database. One latest share per country is stored, not the database. Cite the World Bank and SIPRI. |
| `military_personnel` (`MS.MIL.TOTL.P1`) | `CC-BY-4.0` | World Bank redistribution of IISS *The Military Balance* totals. One latest total per country; cite the World Bank and IISS. The series ends in 2020 in current vintages, so many rows are missing in the 2018–2026 window by design. |
| `rnd_expenditure_pct_gdp` (`GB.XPD.RSDV.GD.ZS`) | `CC-BY-SA-3.0-IGO` | Upstream is the UNESCO Institute for Statistics, published CC BY-SA 3.0 IGO. Derived game data built from this column inherits share-alike. |

## Commercial release checklist

Before a commercial release, either obtain permission or drop the
indicators whose license is `IMF-terms-attribution` or `SIPRI-via-WB`, and
decide whether share-alike (`CC-BY-SA-3.0-IGO`) is acceptable for anything
derived from `rnd_expenditure_pct_gdp`. `validate_stats.py` fails on any
license id not listed in `sources.json`, so a new source cannot be added
without recording its terms there.

## Coverage of the requested categories

| Category | Indicators |
|----------|-----------|
| Population | `population` (WB), `population_imf` |
| GDP and output | `gdp_usd`, `gdp_usd_imf`, `gdp_ppp_usd`, `gdp_per_capita_usd`, `gdp_growth_pct`, `gdp_growth_pct_imf`, `gross_capital_formation_pct_gdp`, sector value added (`agriculture_`, `industry_`, `manufacturing_`, `services_va_pct_gdp`) |
| Employment | `labor_force`, `employment_to_population_pct`, `unemployment_pct` (ILO modelled, via WB), `unemployment_pct_imf` |
| Government finances | `gov_revenue_pct_gdp`, `gov_expenditure_pct_gdp` (IMF Fiscal Monitor, general government), `gov_net_lending_pct_gdp` (IMF WEO, general government), `tax_revenue_pct_gdp` (WB, central government) |
| Debt | `gov_gross_debt_pct_gdp` (IMF, general government), `central_gov_debt_pct_gdp` (WB) |
| Inflation | `inflation_cpi_pct` (WB), `inflation_cpi_pct_imf` |
| Military expenditure | `military_expenditure_pct_gdp` |
| Military personnel | `military_personnel` |
| Natural resources | total, oil, gas, coal, mineral, and forest rents as % of GDP; `arable_land_pct`; `land_area_km2` |
| Trade and external | `exports_pct_gdp`, `imports_pct_gdp`, `current_account_pct_gdp`, `fx_lcu_per_usd`, `reserves_usd` |
| Monetary | `real_interest_rate_pct`, `lending_rate_pct` (a lending rate, not a policy rate) |
| Technology | `rnd_expenditure_pct_gdp` |

## Not included yet, and why

| Wanted | Status |
|--------|--------|
| Physical resource reserves and production (oil barrels, minerals by commodity) | USGS Minerals Yearbook country tables are public domain but published as per-country spreadsheets with no stable API. EIA international data is public domain but needs an API key. Neither is fetched yet. Rents as % of GDP are used as the value measure meanwhile. |
| Central bank policy rates | BIS publishes policy rates for about 40 economies. Not fetched yet; the lending and real rates above are not policy rates. |
| Military expenditure in US$ | Not stored. The share of GDP times `gdp_usd` gives it, and avoids copying a second SIPRI series. |
| Energy production and use | IEA data is not openly licensed. Not used. |
