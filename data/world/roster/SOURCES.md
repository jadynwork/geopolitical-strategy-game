# Roster sources

Retrieved **2026-12-16**. The roster is 193 UN member states plus the Holy See
and the State of Palestine (195). Identifiers are ISO 3166-1 alpha-2 / alpha-3.
Numeric fields below are copied from the named dataset or produced by the
stated conversion. Nothing else is filled in.

`tools/build_roster.py` is the conversion. It reads a local cache and the
border packs already in `data/borders/`. It does not download. The cache is
not committed. Observed inputs that the game does not need at runtime are in
`observed/`.

The save format stays **GSGSAVE v40**. A save embeds the world it was started
from, so a roster change does not bump the version and older saves still load.
Two runs that load this roster with the same seed follow the same ticks.

## Fields that are real

| Field | What is stored | Source |
|-------|----------------|--------|
| `population` | People, integers. Regions of one country sum to the rounded national total. | World Bank `SP.POP.TOTL`, allocated with GHS-POP (below). |
| `gdp` | Same number on every region of a country: `1000 * (GDP per capita / 14356.303230)`. | World Bank `NY.GDP.MKTP.CD` divided by population in the same year. |
| `unemployment` | National ILO modelled rate as a fraction in `[0, 1]`, copied onto each region. | World Bank `SL.UEM.TOTL.ZS` (ILOEST). |
| `healthcare` | 2023 UHC service coverage index / 100. | WHO GHO `UHC_INDEX_REPORTED`. |
| `corruption` | `(100 − CPI 2025 score) / 100`. CPI 100 is “very clean”; this field rises as perceived corruption rises. | Transparency International CPI 2025. |

Raw national figures, years, and the game conversion are in
`observed/national_statistics.csv`. The reference GDP per capita
(14356.303230 current US$) is the sum of GDP divided by the sum of population
over roster countries that have both series in the same latest year from 2018
through 2026 (`observed/scale.json`). 1000 is the simulation’s existing
neutral GDP. Storing that index on every region, rather than raw dollars,
keeps tax income proportional to real GDP per capita times population, and
keeps it independent of how many regions the grouping created.

Food, energy, and materials are omitted. The simulation already derives
starting stocks from population (`population * 0.0001 * 90` days). Putting a
second invented inventory on top of that would double-count.

`unrest` is required by the loader and has no open global source. Every
region is **0.10**. That is a uniform stand-in, not a measurement.

## Fields that stay at the simulation default

These were checked and not imported. Omitted keys keep the defaults in
`src/sim` (army 10, debt 0, approval 0.5, inflation 0.02, interest 0.04,
infrastructure 0.5, education 0.4, crime 0.3).

| Field | Why it is not filled |
|-------|----------------------|
| Army / military | World Bank `MS.MIL.TOTL.P1` is the IISS Military Balance, which is proprietary. SIPRI military expenditure allows only a small non-commercial excerpt; republishing the series is outside that. Correlates of War National Material Capabilities forbids commercial use and redistribution without permission. A partial list (for example NATO only) would leave other powers at the placeholder army of 10. |
| Inflation, interest rate, government debt | World Bank `FP.CPI.TOTL.ZG`, `FR.INR.LEND`, and `GC.DOD.TOTL.GD.ZS` are IMF IFS/GFS series. IMF allows redistribution with attribution, and commercial reuse needs permission from copyright@imf.org. Not imported. |
| Approval | No open global series of government approval. |
| Infrastructure | No current open global 0–1 capital stock. The World Bank Logistics Performance Index is a 1–5 score for a subset of countries and was not rescaled into this field. |
| Education | UNESCO UIS adult literacy (`SE.ADT.LITR.ZS`) is CC BY-SA 4.0, and it is systematically missing for high-income countries (the United States, Germany, Japan, the United Kingdom, France, Canada, and Australia have no recent value). Using it would leave those countries at the placeholder 0.4. |
| Crime | UNODC homicide rates are not a 0–1 index. Mapping them into `[0, 1]` would require an invented cap. |
| Production, treasury | Not `.gsd` fields. The simulation’s starting production (10) and treasury (100) are unchanged. |

## Countries missing a sourced value

The field is omitted for that country. The simulation default applies.
Counts are roster members only.

| Missing | Countries |
|---------|-----------|
| Population | VAT |
| GDP (and therefore the game `gdp` value) | ERI, PRK, SSD, VAT |
| Unemployment | AND, ATG, DMA, FSM, GRD, KIR, KNA, LIE, MCO, MHL, NRU, PLW, SMR, SYC, TUV, VAT |
| Healthcare | LIE, VAT |
| Corruption | AND, ATG, FSM, KIR, KNA, LIE, MCO, MHL, NRU, PLW, PSE, SMR, TON, TUV, VAT, WSM |

Where population exists but GDP does not (Eritrea, DPRK, South Sudan),
population is still stored and `gdp` is omitted. Holy See has neither, so
`VAT_main` has no population and no `gdp`.

## Population allocation

National population is the latest World Bank value in 2018–2026 that shares a
year with GDP when both exist; otherwise the latest population alone.
GHS-POP epoch 2025, on a 30 arc-second grid, is summed to a 0.1° grid
(`gdalwarp -ovr NONE -r sum`). Each ADM1 polygon is burned at the same 0.1°
grid. Cell sums are the weights. Largest remainder turns those weights into
integers that add up to the rounded national total.

A polygon smaller than a cell can miss every cell center. If the rest of the
country has grid weight, those groups receive the country’s observed density
(grid people per km² of polygons that did hit a cell) times their area, and
largest remainder still forces the national total. If the whole country misses
the grid, weights are land area. That is Monaco and Nauru. It does not invent
a national total.

World Bank totals and these polygons do not cover the same ground. The United
States total is states plus the District of Columbia and excludes Puerto Rico
and the other territories, while the geoBoundaries ADM1 layer includes them.
The China total usually excludes Hong Kong, Macao, and Taiwan, while the
geoBoundaries layer includes them (Taiwan Province, Hong Kong, Macao, and the
name “Guangzhou Province” for Guangdong). The national total is kept. Shares
follow the polygons that exist, so a territory can draw people out of the
published national total. That mismatch is left as-is.

Namibia’s Cunene ring in this border snapshot has area 0.0003 km², which is
not the real province. Units under 0.01 km² are attached to the nearest other
unit in the same country (nearest centroid, then smaller id). Cunene is the
only such unit. It is listed in `observed/region_members.csv` under the host
region.

## Grouping rule

Sim regions are groups of the ADM1 units already stored in `data/borders/`
(geoBoundaries gbOpen, snapshot
`1c423398df24ddf6e730b116567d2181c9782778d0459c3f3b76ca2f9f12b6bc`).
Geometries are not copied into the roster. Membership is
`observed/region_members.csv`.

The world has **1756** sim regions.

1. A country with no ADM1 unit gets one region, `{ISO3}_main`, named for the
   country. Only the Holy See.
2. A country with **20 or fewer** ADM1 units keeps each unit as its own
   region. That covers layers that are already the large map: French régions
   (13), German Länder (16), Spanish communities (19), Canadian provinces,
   Australian states, the four UK countries, and the same kind of list
   elsewhere.
3. A country with more than 20 units is grouped into
   `k = min(12, max(4, round(sqrt(N) + 1/2)))` regions, where the round is
   half-up (not banker’s round). Examples: United States 56 → 7, China 34 → 6,
   India 36 → 6, Brazil 27 → 5, Russia 83 → 9, Japan 47 → 7, Turkey 81 → 9,
   Malta 68 → 8. Twenty units stay 20. Twenty-one becomes 5.
4. Seeds are farthest-point, weighted by the GHS-POP sums. The first seed is
   the unit with the greatest weight (tie: larger area, then smaller id).
   Each next seed is the eligible unit farthest from the seeds already chosen
   (haversine on centroids; tie: smaller id). A unit is eligible when its
   weight is at least 2% of the country total. If fewer than `k` units
   qualify, the `k` heaviest units are eligible instead. Every other unit
   joins the nearest seed (tie: smaller seed id). Distant islands with little
   population therefore join a populous region instead of using up a slot and
   collapsing the mainland into one region.
5. The region is named for the member with the greatest GHS-POP weight
   (tie: larger area, then smaller id), not necessarily the seed. If two
   groups in one country would show the same name, the second is
   `name / {next member}`. The id is `{ISO3}_{ascii slug}`.
6. The capital is the ADM1 polygon that contains the Natural Earth capital
   point, else the nearest ADM1 centroid, else the only region. The capital
   can sit in a region named for a larger neighbour. Beijing is inside the
   region named Henan Province; Delhi is inside the region named Punjab;
   Washington, D.C. is inside the region named North Carolina. `capital_region`
   is that region’s id.

## Licenses

Each dataset was checked before use. Share-alike boundary geometries stay in
`data/borders/` under the terms in `data/borders/ATTRIBUTION.md` and are not
copied here.

| Dataset | Use here | License and terms | Retrieved |
|---------|----------|-------------------|-----------|
| World Bank WDI `SP.POP.TOTL` | National population. Underlying series is UN World Population Prospects plus national statistical offices and Eurostat. | The [World Bank Data Catalog](https://datacatalog.worldbank.org/public-licenses) licenses its own open datasets CC BY 4.0 unless the dataset is labeled otherwise. These three indicators carry no stricter license in their metadata. UN WPP is CC BY 3.0 IGO. Cite the World Bank and the United Nations Population Division. API `date=2018:2026`, accessed 2026-12-16. | 2026-12-16 |
| World Bank WDI `NY.GDP.MKTP.CD` | National GDP, current US$. Indicator metadata: national statistical offices, OECD national accounts, and World Bank staff estimates. | CC BY 4.0, same catalog default. Same API window. | 2026-12-16 |
| World Bank WDI `SL.UEM.TOTL.ZS` | ILO modelled unemployment. Metadata: ILO ILOEST, accessed by the World Bank 17 January 2026. | ILOSTAT databases published on or after 3 May 2023 are [CC BY 4.0](https://www.ilo.org/rights-and-permissions). That access date is after the open-access start. Cite the International Labour Organization and the World Bank redistribution. | 2026-12-16 |
| WHO Global Health Observatory `UHC_INDEX_REPORTED`, year 2023 | UHC service coverage index, divided by 100. Direct WHO API (`https://ghoapi.azureedge.net/api/UHC_INDEX_REPORTED`). The World Bank indicator `SH.UHC.SRVS.CV.XD` is no longer published. | [CC BY 4.0](https://www.who.int/about/policies/publishing/copyright). Cite World Health Organization, 2023, data.who.int, UHC service coverage index, accessed 2026-12-16. No WHO endorsement is implied. | 2026-12-16 |
| European Commission JRC GHSL `GHS_POP_E2025_GLOBE_R2023A_4326_30ss` V1.0 | Weights only. The raster is not committed. | [CC BY 4.0](https://data.jrc.ec.europa.eu/collection/ghsl). Schiavina, Freire, Carioli, MacManus (2023), GHS-POP R2023A, doi:10.2905/2FF68A52-5B5B-4A22-8F40-C41DA8332CFE. Epoch 2025 is the release closest to the campaign start (2026-01-01). Derived from CIESIN GPWv4.11; the published GHSL product is CC BY 4.0. © European Union, 1995–2026. | 2026-12-16 |
| Transparency International Corruption Perceptions Index 2025 | Scores only, then inverted as above. Workbook `CPI2025_Results.xlsx` from transparencycdn.org. The workbook’s embargo date was 10 February 2026. | Transparency International’s general site content is CC BY-ND 4.0. The [copyright FAQ](https://www.transparency.org/en/copyright-enquiries) licenses the CPI and other datasets separately under CC BY 4.0, which allows a change if the change is indicated and does not make the data untrue. The change here is `(100 − score) / 100`. The published scores are unchanged in `observed/national_statistics.csv` (`cpi_2025`). Cite “Corruption Perceptions Index (2025) by Transparency International is licensed under CC BY 4.0”. | 2026-12-16 |
| Natural Earth 1:110m populated places | Capital longitude/latitude only (`ne_110m_populated_places`, admin-0 capital). | Public domain. https://www.naturalearthdata.com/about/terms-of-use/ | 2026-12-16 |
| geoBoundaries gbOpen ADM1 | Ids and names already stored in `data/borders/`. This roster groups those ids. It does not redistribute the polygons. | Per-country licenses in `data/borders/ATTRIBUTION.md` (CC BY, ODbL, CC BY-SA, public domain, and others). Runfola et al. 2020, PLOS ONE, doi:10.1371/journal.pone.0231866. GADM was not used. | Borders snapshot already in the repo |

## Not used, after the license check

| Series | Reason |
|--------|--------|
| IISS Military Balance via World Bank `MS.MIL.TOTL.P1` | Proprietary. No redistribution. |
| SIPRI military expenditure via World Bank `MS.MIL.XPND.CD` | Non-commercial excerpt only. A full national table for this game is not that excerpt. |
| Correlates of War NMC | No commercial use or redistribution without written permission. |
| IMF IFS / GFS (inflation, lending rate, central-government debt) | Commercial reuse requires IMF permission. |
| UNESCO UIS literacy `SE.ADT.LITR.ZS` | CC BY-SA 4.0, and missing for most high-income countries. |
| World Bank UHC indicator `SH.UHC.SRVS.CV.XD` | The API reports the indicator was not found. WHO is used instead. |
