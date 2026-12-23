# Roster sources

Retrieved **2026-12-16**. The roster is 193 UN member states plus the Holy See
and the State of Palestine (195). Identifiers are ISO 3166-1 alpha-2 / alpha-3.
Numeric fields below are copied from the named dataset or produced by the
stated conversion. Interest rate, approval, infrastructure, education, and
crime are still not filled in. Government type and the head of state or
government are display-only. Active personnel seeds army strength (10,000
people per point). Military spending as a share of GDP seeds the military
slider (0.02 of GDP is slider 0.25). The save format is GSGSAVE v48.

`tools/build_roster.py` is the conversion. It reads a local cache and the
border packs already in `data/borders/`. It does not download. The cache is
not committed. Observed inputs that the game does not need at runtime are in
`observed/`.

The save format is **GSGSAVE v48**. Older saves back to v2 still load.
v40 has no readiness and loads at 0.25. A save embeds the world it was
started from.
Two runs that load this roster with the same seed follow the same ticks.

## Fields that are real

| Field | What is stored | Source |
|-------|----------------|--------|
| `population` | People, integers. Regions of one country sum to the rounded national total. | World Bank `SP.POP.TOTL`, allocated with GHS-POP (below). |
| `gdp` | Same number on every region of a country: `1000 * (GDP per capita / 14356.303230)`. | World Bank `NY.GDP.MKTP.CD` divided by population in the same year. |
| `unemployment` | National ILO modelled rate as a fraction in `[0, 1]`, copied onto each region. | World Bank `SL.UEM.TOTL.ZS` (ILOEST). |
| `healthcare` | 2023 UHC service coverage index / 100. | WHO GHO `UHC_INDEX_REPORTED`. |
| `corruption` | `(100 − CPI 2025 score) / 100`. CPI 100 is “very clean”; this field rises as perceived corruption rises. | Transparency International CPI 2025. |
| `debt` | Government debt/GDP times the country’s game GDP. Game GDP is the sum of regional `gdp`. Where regional `gdp` is omitted (ERI, PRK, SSD, VAT), each region counts as the neutral `1000`, so the ratio against the simulation default still matches the published debt/GDP. | IMF WEO `GGXWDG_NGDP` (general government gross debt, % of GDP). World Bank `GC.DOD.TOTL.GD.ZS` (central government) only when it is the newer year or the IMF has no 2018–2026 value. |
| `inflation` | Yearly CPI inflation as a fraction. Clamped to the loader range `[-0.05, 1]`. | The newer of IMF WEO `PCPIPCH` and World Bank `FP.CPI.TOTL.ZG` in 2018–2026. The same year prefers the World Bank CPI. |
| `tax_revenue_share` | Central-government tax revenue / GDP, as a fraction in `[0, 1]`. This does not change the live `tax_rate` (still 0.5) and is not written into the save format. | World Bank `GC.TAX.TOTL.GD.ZS`. |
| `government` | One of `presidential_republic`, `parliamentary_republic`, `constitutional_monarchy`, `absolute_monarchy`, `one_party_state`. | Wikipedia, “List of countries by system of government”, de jure sections, retrieved 2026-12-16. Mapping is below. |
| `leader` | Head of state or government, `Name (office)`, as of that retrieval. | Wikipedia, “List of current heads of state and government”, retrieved 2026-12-16. |
| `active_personnel` | Active armed-forces personnel, including a published zero. | World Bank `MS.MIL.TOTL.P1` (IISS), latest year in 2018–2020. The series has no later year in this vintage. Fallbacks are below. |
| `military_gdp_share` | Military spending / GDP, as a fraction in `[0, 1]`. Seeds the live slider: 0.02 maps to 0.25. | World Bank `MS.MIL.XPND.GD.ZS` (SIPRI), latest year in 2018–2025, divided by 100. Fallbacks are below. |

Raw national figures, years, and the game conversion are in
`observed/national_statistics.csv`. The reference GDP per capita
(14356.303230 current US$) is the sum of GDP divided by the sum of population
over roster countries that have both series in the same latest year from 2018
through 2026 (`observed/scale.json`). 1000 is the simulation’s existing
neutral GDP. Storing that index on every region, rather than raw dollars,
keeps tax income proportional to real GDP per capita times population, and
keeps it independent of how many regions there are.

Food, energy, and materials are omitted. The simulation already derives
starting stocks from population (`population * 0.0001 * 90` days). Putting a
second invented inventory on top of that would double-count.

`unrest` is required by the loader and has no open global source. Every
region is **0.10**. That is a uniform stand-in, not a measurement.

## Fields that stay at the simulation default

These were checked and not imported. Omitted keys keep the defaults in
`src/sim` (approval 0.5, interest 0.04, infrastructure 0.5, education 0.4,
crime 0.3). Army strength and the military slider are seeded from
`active_personnel` and `military_gdp_share`; a file that omits them keeps
army 10 and slider 0.25. Debt and inflation are seeded from the table above.
`tax_revenue_share` is stored on the country record only.

| Field | Why it is not filled |
|-------|----------------------|
| Interest rate | World Bank `FR.INR.LEND` is an IMF IFS lending rate and is a poor stand-in for the policy rate. Not imported. The simulation default 0.04 remains. |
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

## Debt, inflation, and tax revenue

Retrieved **2026-12-16**. The newest observation in **2018–2026** is used.
An older print (Japan’s tax revenue stops in 1993, Syria’s debt in 2010) is
treated as missing. A missing value is the median of the roster countries
that do have a 2018–2026 observation. Medians, and the country lists, are in
`observed/gaps.json` (`economy`) and `observed/economy.json`.

| Series | Sourced | Median fallback | Fallback countries |
|--------|---------|-----------------|--------------------|
| Inflation, percent | 191 | 3.9 | CUB, MCO, PRK, VAT |
| General-government debt, % of GDP | 188 | 53.0 | CUB, MCO, PRK, SYR, VAT, VEN, YEM |
| Central-government tax revenue, % of GDP | 142 | 16.805859 | 53 countries, listed in `observed/gaps.json` |

IMF code `WBG` (West Bank and Gaza) is stored on `PSE`. Venezuela’s 2026
WEO inflation is 467.9 percent. The loader accepts at most 1.0, so `VEN`
stores `inflation = 1.0000`. The unclamped percent stays in
`observed/national_statistics.csv` (`inflation_percent`). No other roster
inflation in this vintage falls outside `[-0.05, 1]`.

`debt` in `countries.gsd` is not dollars. It is `(debt/GDP) × Σ regional gdp`,
which keeps `debt / national game GDP` equal to the published ratio. The raw
percent, year, and source tag are the `debt_to_gdp_*` columns of
`observed/national_statistics.csv`.

## Government and military

Retrieved **2026-12-16**. Every roster country has all four fields. Years,
source tags, and the per-country notes are in `observed/politics.json`.
The CIA World Factbook site redirected to a farewell page on this retrieval,
so it was not used.

`government` follows the de jure Wikipedia section, then this map:

| Wikipedia section | Token |
|-------------------|-------|
| Parliamentary and semi-constitutional monarchies | `constitutional_monarchy` |
| Parliamentary republics, the directorial republic (Switzerland), and assembly-independent republics | `parliamentary_republic` |
| Presidential republics, semi-presidential systems, the theocratic presidential republic (Iran), provisional governments, and military juntas | `presidential_republic` |
| Absolute monarchies, including the Holy See | `absolute_monarchy` |
| One-party states, and the Islamic theocracy (Afghanistan) | `one_party_state` |

`leader` is the person Wikipedia marks as the de facto party general secretary
or crown prince when it marks one. Otherwise it is the person in the green
cell (the constitutional executive). Four rows are taken from the same page
when that cell is a collective body or no longer the person in office:
Bosnia and Herzegovina, Željka Cvijanović (chairwoman of the presidency);
San Marino, the two captains regent; Switzerland, Guy Parmelin (president of
the Federal Council); Venezuela, Delcy Rodríguez (acting president; the same
row says Nicolás Maduro was captured on 3 January 2026).

`active_personnel` is the latest World Bank `MS.MIL.TOTL.P1` value in
2018–2020. Catalog `lastupdated` is 2026-11-11. The indicator metadata names
IISS, *The Military Balance*. A published zero is kept (Antigua and Barbuda,
Iceland, Libya, Palestine, Seychelles). Where that series has no value:

| Fallback | Countries |
|----------|-----------|
| 0, Wikipedia “List of sovereign states without armed forces” | AND, DMA, FSM, GRD, KIR, LCA, LIE, MHL, NRU, PLW, SLB, TUV, VAT, VCT, VUT, WSM |
| Figure stated on that country’s Wikipedia armed-forces article | BTN 16000, COM 500, KNA 300, MCO 124, MDV 9900, STP 300 (2009), SWZ 3000, TON 750 |
| No published active total (defence against an outside power is arranged with Italy) | SMR 0 |

A trailing “+” on a Wikipedia infobox is stored as that floor.

`military_gdp_share` is the latest World Bank `MS.MIL.XPND.GD.ZS` value in
2018–2025, divided by 100. The same catalog date. The indicator metadata
names the SIPRI Military Expenditure Database. Where the World Bank has no
2018–2025 value, the SIPRI workbook *Share of GDP* in
`SIPRI-Milex-data-1949-2024.xlsx` is used for 2018–2024 (Venezuela, 2023,
0.0050). San Marino uses the 1.1 percent of GDP (2010 estimate) on the
Wikipedia armed-forces infobox (0.0110). Countries on the no-armed-forces
list with no figure store 0. Everyone else uses the median of the sourced
shares, **0.0172** (1.718 percent): ARE, ATG, BHS, BRB, BTN, COM, DJI, ERI,
KNA, LAO, MCO, MDV, PRK, PSE, STP, SUR, SYR, TKM, TON, YEM.

The World Bank API returns no `licenseType` for these two indicators. The
[World Bank Data Catalog](https://datacatalog.worldbank.org/public-licenses)
licenses its own open datasets CC BY 4.0 unless a dataset is labeled
otherwise. What is stored is one latest number per country from that
redistribution, not the SIPRI database and not the Military Balance. Cite
the World Bank, SIPRI for the expenditure share, and IISS for personnel.
SIPRI asks for attribution and limits commercial reuse of its own database.
The Wikipedia pages are CC BY-SA 4.0; the roster stores the classification
and the name and office, not the article text.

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

## Region rule (one region per ADM1 unit)

Sim regions are the ADM1 units stored in `data/borders/` (geoBoundaries gbOpen,
snapshot `1c423398df24ddf6e730b116567d2181c9782778d0459c3f3b76ca2f9f12b6bc`, with
the override packs above). Geometries are not copied into the roster. Membership is
`observed/region_members.csv`, one row per unit.

The world has **3360** sim regions for the 195 roster countries. Before the Natural Earth
stage it had 3329; that stage added 31 (Hungary 43, Oman 11, Niger 8, Kyrgyzstan 8, in
place of 19, 7, 6, 7).

1. A country with no ADM1 unit gets one region, `{ISO3}_main`. Only the Holy See.
2. Every other unit is a region of its own country. Its name is the unit name
   (mojibake repaired). Its id is `{ISO3}_{ascii slug}`, with `_2`, `_3` for repeats.
3. A unit under 0.01 km² (Namibia's Cunene ring) joins the nearest other unit of its
   country, as before.
4. Population: the national total split by GHS-POP weight (largest remainder). Units
   whose shape changed since the GHS-POP pass have a blank `pop_weight`, and their
   population is the old region's split by area (`tools/reshape_countries.py`).
5. `capital_region` is the unit whose shape contains the Natural Earth 1:110m admin-0
   capital point (even-odd, so a capital that lies in a hole of its surrounding unit
   still counts). Washington, D.C. is `USA_district_of_columbia`, Beijing is
   `CHN_beijing_municipality`, Delhi is `IND_delhi`, and Budapest, Niamey, Muscat and
   Bishkek are `HUN_budapest`, `NER_niamey`, `OMN_muscat`, `KGZ_bishkek`.

## ADM1 overrides (2026-12-17)

`data/borders` replaces the ADM1 layer of ETH, MKD, MMR, NIC (gbOpen ADM1) and
ITA, GRC, AZE, PSE, STP (gbOpen ADM2, their real first level) with an override pack (`data/borders/README.md`). `tools/apply_adm1_overrides.py` maps
each new unit to the sim region whose old shape contains its centroid (nearest
centroid when none does) and leaves every regional number unchanged.
`pop_weight` is blank for units whose shape changed, because GHS-POP was not
re-summed for them. A sim region whose name matched none of its units is renamed
for its largest unit when its old name is now the name of a unit in another region
(`ETH_afar`, `NIC_rio_san_juan`). Statistical group names (Italy's "Centro") stay.

## Natural Earth admin-1 (2026-12-17)

`data/borders/packs/ne_adm1_overrides.gsgb` replaces the ADM1 layer of HUN, KGZ, NER and
OMN, where gbOpen was missing real first-level units (Hungary's Budapest and 23 urban
counties, Niger's Niamey, Oman's governorates, Kyrgyzstan's Bishkek). Source: Natural
Earth 10m admin-1 states and provinces, public domain. The reshape is done by
`tools/reshape_countries.py`, not by the centroid rule above, because these countries
change their number of sim regions:

* each new unit gets an id `{ISO3}_{slug(name)}`, and its population is the old region's
  population split by area (largest remainder), so national population is unchanged;
* gdp, unemployment, healthcare, and unrest are copied from the old regions, the same
  convention as every other country (see AUDIT.md, open findings, on regional gdp);
* the capital is the unit whose ring (even-odd, so a capital that is a hole in its
  surrounding unit still counts) contains the Natural Earth capital point;
* debt keeps the published debt/GDP times the new sum of regional gdp.

Natural Earth layers that were tested and rejected: Slovenia (its "Statistical Region"
rows cover 10 percent of the country; the layer is municipalities).

## Licenses

Each dataset was checked before use. Share-alike boundary geometries stay in
`data/borders/` under the terms in `data/borders/ATTRIBUTION.md` and are not
copied here.

| Dataset | Use here | License and terms | Retrieved |
|---------|----------|-------------------|-----------|
| World Bank WDI `SP.POP.TOTL` | National population. Underlying series is UN World Population Prospects plus national statistical offices and Eurostat. | The [World Bank Data Catalog](https://datacatalog.worldbank.org/public-licenses) licenses its own open datasets CC BY 4.0 unless the dataset is labeled otherwise. These three indicators carry no stricter license in their metadata. UN WPP is CC BY 3.0 IGO. Cite the World Bank and the United Nations Population Division. API `date=2018:2026`, accessed 2026-12-16. | 2026-12-16 |
| World Bank WDI `NY.GDP.MKTP.CD` | National GDP, current US$. Indicator metadata: national statistical offices, OECD national accounts, and World Bank staff estimates. | CC BY 4.0, same catalog default. Same API window. | 2026-12-16 |
| World Bank WDI `SL.UEM.TOTL.ZS` | ILO modelled unemployment. Metadata: ILO ILOEST, accessed by the World Bank 17 January 2026. | ILOSTAT databases published on or after 3 May 2023 are [CC BY 4.0](https://www.ilo.org/rights-and-permissions). That access date is after the open-access start. Cite the International Labour Organization and the World Bank redistribution. | 2026-12-16 |
| World Bank WDI `FP.CPI.TOTL.ZG` | CPI inflation when it is newer than, or tied with, the WEO inflation print. | CC BY 4.0, same catalog default. Underlying source is IMF IFS. API `mrnev=1`, catalog `lastupdated` 2026-11-11, accessed 2026-12-16. | 2026-12-16 |
| World Bank WDI `GC.DOD.TOTL.GD.ZS` | Central-government debt, % of GDP, only where it is the debt observation actually stored (newer than WEO, or WEO has no 2018–2026 value). | CC BY 4.0, same catalog default. Underlying source is IMF GFS. Same API access. | 2026-12-16 |
| World Bank WDI `GC.TAX.TOTL.GD.ZS` | Central-government tax revenue, % of GDP. This is not general-government tax take (the United States is about 11 percent on this series, not the OECD total near 25 percent). | CC BY 4.0, same catalog default. Underlying source is IMF GFS. Same API access. | 2026-12-16 |
| IMF World Economic Outlook datamapper `GGXWDG_NGDP`, `PCPIPCH` | General-government gross debt, % of GDP, and average consumer-price inflation. Latest year ≤ 2026. `WBG` is mapped to `PSE`. | Published WEO figures, copied with attribution. Cite the International Monetary Fund, World Economic Outlook, accessed 2026-12-16. IMF copyright terms: https://www.imf.org/external/terms.htm | 2026-12-16 |
| WHO Global Health Observatory `UHC_INDEX_REPORTED`, year 2023 | UHC service coverage index, divided by 100. Direct WHO API (`https://ghoapi.azureedge.net/api/UHC_INDEX_REPORTED`). The World Bank indicator `SH.UHC.SRVS.CV.XD` is no longer published. | [CC BY 4.0](https://www.who.int/about/policies/publishing/copyright). Cite World Health Organization, 2023, data.who.int, UHC service coverage index, accessed 2026-12-16. No WHO endorsement is implied. | 2026-12-16 |
| European Commission JRC GHSL `GHS_POP_E2025_GLOBE_R2023A_4326_30ss` V1.0 | Weights only. The raster is not committed. | [CC BY 4.0](https://data.jrc.ec.europa.eu/collection/ghsl). Schiavina, Freire, Carioli, MacManus (2023), GHS-POP R2023A, doi:10.2905/2FF68A52-5B5B-4A22-8F40-C41DA8332CFE. Epoch 2025 is the release closest to the campaign start (2026-01-01). Derived from CIESIN GPWv4.11; the published GHSL product is CC BY 4.0. © European Union, 1995–2026. | 2026-12-16 |
| Transparency International Corruption Perceptions Index 2025 | Scores only, then inverted as above. Workbook `CPI2025_Results.xlsx` from transparencycdn.org. The workbook’s embargo date was 10 February 2026. | Transparency International’s general site content is CC BY-ND 4.0. The [copyright FAQ](https://www.transparency.org/en/copyright-enquiries) licenses the CPI and other datasets separately under CC BY 4.0, which allows a change if the change is indicated and does not make the data untrue. The change here is `(100 − score) / 100`. The published scores are unchanged in `observed/national_statistics.csv` (`cpi_2025`). Cite “Corruption Perceptions Index (2025) by Transparency International is licensed under CC BY 4.0”. | 2026-12-16 |
| Natural Earth 1:110m populated places | Capital longitude/latitude only (`ne_110m_populated_places`, admin-0 capital). | Public domain. https://www.naturalearthdata.com/about/terms-of-use/ | 2026-12-16 |
| Natural Earth 10m populated places (`ne_10m_populated_places`) | Town names and positions in `region_towns.csv`, taken from the copy packed in `data/terrain/world/features.bin`. | Public domain. https://www.naturalearthdata.com/about/terms-of-use/ | 2026-12-22 |
| Natural Earth 10m admin-1 states and provinces (`ne_10m_admin_1_states_provinces`) | ADM1 units for HUN, KGZ, NER, OMN, stored in `data/borders/packs/ne_adm1_overrides.gsgb`. The polygons are committed as a 63 KB pack. | Public domain. Credit: "Made with Natural Earth." https://www.naturalearthdata.com/about/terms-of-use/ | 2026-12-17 |
| geoBoundaries gbOpen ADM1 | Ids and names already stored in `data/borders/`. This roster groups those ids. It does not redistribute the polygons. | Per-country licenses in `data/borders/ATTRIBUTION.md` (CC BY, ODbL, CC BY-SA, public domain, and others). Runfola et al. 2020, PLOS ONE, doi:10.1371/journal.pone.0231866. GADM was not used. | Borders snapshot already in the repo |

## Not used, after the license check

| Series | Reason |
|--------|--------|
| IISS Military Balance via World Bank `MS.MIL.TOTL.P1` | Used, as one latest personnel total per country (2018–2020). The Military Balance book is not copied. See the military section below. |
| SIPRI military expenditure via World Bank `MS.MIL.XPND.CD` | Not used. The share of GDP (`MS.MIL.XPND.GD.ZS`) is used instead, one latest percentage per country. The current-dollar series is not copied. |
| Correlates of War NMC | No commercial use or redistribution without written permission. |
| IMF IFS lending rate via World Bank `FR.INR.LEND` | Not used. The policy rate and the lending rate are different, and the simulation interest rate stays 0.04. |
| IMF WEO debt and inflation | Used, with attribution, as the debt and inflation rows above. |
| UNESCO UIS literacy `SE.ADT.LITR.ZS` | CC BY-SA 4.0, and missing for most high-income countries. |
| World Bank UHC indicator `SH.UHC.SRVS.CV.XD` | The API reports the indicator was not found. WHO is used instead. |
