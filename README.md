# Geopolitical strategy game

**Build 1.0** combines the DX12 globe window, border overlay, in-house UI/text, and the Phase 0 simulation (economy, trade, relations, saves) behind a basic menu: New Game, Load Game, Quit.

## Requirements

- CMake 3.20+
- A C++20 compiler
  - **Windows:** MSVC with Visual Studio Community 2026 (CMake generator `Visual Studio 18 2026`) for the playable `gsg_blank.exe`
  - **Linux / CI:** g++ 10+ or clang++ 12+ for headless sim/data tests (no DirectX)

## Playable Windows build (1.0)

```powershell
cmake -S src/platform -B build/platform -G "Visual Studio 18 2026" -A x64
cmake --build build/platform --config Release --parallel
.\build\platform\Release\gsg_blank.exe
```

Executable path: `build/platform/Release/gsg_blank.exe`

Menu: **New Game** (pick a country), then the globe and live simulation. **Load Game** reads `gsg_save.txt` (GSGSAVE v42, including `player_country`, `readiness`, and each region's `baseline_gdp`). **Quit** closes the game. In-game the top bar shows the date, pause, and the 1 / 7 / 30 day speeds, plus **Save** / **Menu** (`S` / `Esc`).

The left column is a geospatial inspector for the selected country (name, ISO, region, coordinates, treasury, GDP, debt, unrest, army). Population reads unavailable until that data lands. Anything the simulation does not have reads unavailable. **National policy** lists the player spending rows; plus and minus change agriculture, energy, materials, research, military, tax rate, stability, education, and healthcare by 0.05, each kept in [0, 1], and the change applies immediately. **Diplomatic actions** on the selected country can sanction, lift a sanction, send aid, declare war, or make peace. Policy and diplomacy start open; **Policy** or `D` hides them.

## Layout

| Path | Role |
|------|------|
| `src/platform/` | Win32 + DX12 blank window / build 1.0 executable (`gsg_blank`) |
| `src/globe/`, `src/render/` | Globe camera, borders overlay, space backdrop, DX12 present |
| `src/ui/`, `src/text/`, `src/draw/` | In-house UI + bitmap text + CPU paint |
| `src/borders/`, `data/borders/` | Country/region border packs used by the globe |
| `src/sim/` | Simulation library (`gsg::sim`) — clock, RNG, live world state, save/load |
| `src/data/` | World content loader (`gsg::data`) — `.gsd` countries/regions |
| `src/app/` | Headless executable: loads world data, advances day ticks |
| `data/world/roster/` | **Default** world: 195 real countries and 1121 regions. Population, GDP, unemployment, healthcare, corruption, debt, inflation, and tax revenue share are sourced; see `data/world/roster/SOURCES.md` |
| `data/world/example/` | Small **placeholder** sample world (kept for tests / `--world`) |
| `tests/` | Sim tests (home-grown harness + CTest) |
| `tests/data/` | Data loader tests |

## Configure, build, and test (combined root project)

### Windows / MSVC

From a **x64 Native Tools** / Developer PowerShell for VS 2026, in the repo root:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DGSG_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build --output-on-failure -C Release
```

Headless runner (loads `data/world/roster` by default):

```powershell
.\build\src\app\Release\gsg_headless.exe --days 30 --speed 1 --seed 1
.\build\src\app\Release\gsg_headless.exe --world data\world\example --days 10
.\build\src\app\Release\gsg_headless.exe --world data\world\example --days 10 --report US
.\build\src\app\Release\gsg_headless.exe --days 10 --save save.txt
.\build\src\app\Release\gsg_headless.exe --load save.txt --days 10
```

### Linux

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DGSG_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/src/app/gsg_headless --days 30 --speed 1 --seed 1
./build/src/app/gsg_headless --world data/world/example --days 10 --report US
```

Root `ctest` runs both simulation tests (`gsg_tests`) and the data loader tests (`gsg_data_loader`).

### CMake options

| Option | Default | Meaning |
|--------|---------|---------|
| `GSG_BUILD_TESTS` | `ON` | Register sim + data tests with CTest |
| `GSG_BUILD_DATA` | `ON` | Build `gsg_data` |
| `GSG_BUILD_APP` | `ON` | Build `gsg_headless` (requires `GSG_BUILD_DATA`) |

## Standalone data library build

The loader can still be built without the root project:

```bash
cmake -S src/data -B build/data -DCMAKE_CXX_COMPILER=g++
cmake --build build/data
ctest --test-dir build/data --output-on-failure
```

See `src/data/README.md` for the `.gsd` format and field notes.

## Simulation notes

- **Time:** continuous calendar dates are advanced as discrete **day ticks**. Default start is **2026-01-01** (saves keep their stored date). `pause` and `speed` are inputs to how many ticks run per step (`GameClock::advance_step`).
- **Headless report:** `--report ISO` prints date, treasury, debt, debt_interest (interest charged on the last economy day; 0 if debt was 0), income_tax / production_tax / consumption_tax (the revenue split of that day's statutory tax; ephemeral), budget_balance (cash revenue − costs − interest charged; ephemeral), trade_balance and per-resource export/import quantities from the last international trade day, goods_exports / goods_imports / net_exports (country goods trade from sector output and stock gaps; ephemeral), aid_sent / aid_received, hostile_partners / friendly_partners (relation scores at/below −0.5 or at/above 0.5), allies, sanctioning / sanctioned_by, wars, seceded_from / breakaway_countries, GDP, agriculture_output, industry_output, services_output (the sector split of that GDP; ephemeral), population, food, energy, materials, unrest, rebelling_regions, rebelling_gdp_lost, unemployment, education, healthcare, approval, corruption, military, army_strength, army_tied_down, stability_spending (default 0), and current spending levels for a country (`id` or `iso2`) after the run; unknown ISO exits non-zero.
- **RNG:** `DeterministicRng` (xorshift64*) with an explicit seed and serializable 64-bit state. Same seed + same inputs ⇒ same results.
- **Live world state:** after loading a `.gsd` pack, `Simulation::load_world_data` copies country/region ids, ownership, and placeholder unrest into runtime state. Each day tick advances that state deterministically (tiny placeholder unrest churn, then economy).
- **Placeholder economy (not real statistics):**
  - Initial treasury per country: `100`; region production: `10`
  - Player **tax** `T` in `[0, 1]`, default `0.5` (`--tax COUNTRY RATE`)
  - Player **public spending** `S` in `[0, 1]`, default `0.5` (`--spend COUNTRY LEVEL`)
  - Player **military spending** `M` in `[0, 1]`, default `0.25` (`--military COUNTRY LEVEL`). Roster `military_gdp_share` seeds it (0.02 of GDP → 0.25). Army starts at `10`, or at `active_personnel / 10000` when that field is present. **Readiness** starts at `M` and moves 0.01/day toward `clamp(M * (1 + 0.5 * research_level), 0, 1)`
  - Player **infrastructure investment** `I` in `[0, 1]`, default `0` (`--invest COUNTRY LEVEL`)
  - Player **education investment** `E` in `[0, 1]`, default `0` (`--educate COUNTRY LEVEL`)
  - Player **healthcare investment** `H` in `[0, 1]`, default `0` (`--healthcare COUNTRY LEVEL`)
  - Player **anti-corruption spending** `A` in `[0, 1]`, default `0` (`--anticorrupt COUNTRY LEVEL`)
  - Player **policing spending** `P` in `[0, 1]`, default `0` (`--police COUNTRY LEVEL`)
  - Player **welfare spending** `W` in `[0, 1]`, default `0` (`--welfare COUNTRY LEVEL`)
  - Player **research spending** `Rs` in `[0, 1]`, default `0` (`--research COUNTRY LEVEL`; distinct from `--educate`)
  - Player **stability spending** `St` in `[0, 1]`, default `0` (`--stability COUNTRY LEVEL`)
  - Player **agriculture spending** `Ag` in `[0, 1]`, default `0` (`--agriculture COUNTRY LEVEL`)
  - Player **energy spending** `En` in `[0, 1]`, default `0` (`--energy COUNTRY LEVEL`)
  - Player **materials spending** `Mt` in `[0, 1]`, default `0` (`--materials COUNTRY LEVEL`)
  - National **debt** ≥ `0`, default `0` (optional `.gsd` `debt`); daily interest = `debt * interest_rate / 365` (charged once)
  - Player **debt repayment** `R` in `[0, 1]`, default `0` (`--repay COUNTRY LEVEL`)
  - Each day, after RNG unrest churn, for each country in stable order:
    - `base = Σ production * (0.5 + infrastructure) * (1 - unrest)` — population is not a second multiplier on tax income
    - `national_gdp = Σ gdp` over owned non-rebelling regions (derived; not stored); rebelling regions contribute 0 that day
    - `income = base * (T / 0.5)`; if `owned > 0`, multiply by `national_gdp / (1000 * owned)` — default gdp on every owned region leaves prior income unchanged
    - if `approval < 0.5`: `income -= income * 0.10 * (0.5 - approval)` (does not change spending; default approval leaves income unchanged)
    - revenue split (ephemeral; not saved; save version stays **v40**), after approval and before the inflation haircut. Statutory income splits into income tax `0.50`, consumption tax `0.25`, and production tax the residual `0.25`. At yield 1 the three parts sum to that income. Income-tax yield is `1 - 0.5 * max(0, mean owned unemployment - 0.05)` (clamped at 0; the mean is before welfare). Consumption-tax yield is `1 - 0.5 * max(0, domestic price index - 1)` (clamped at 0; the index is the previous resource day's mean domestic price, and is `1` before any resource day). Production yield stays `1`. The uncollected gap is a `tax_base` treasury contribution. `--report` prints `income_tax`, `production_tax`, and `consumption_tax`
    - `budget_balance = cash revenue - costs - interest charged` (cash revenue is statutory income after `tax_base` and the inflation haircut). Debt repayment, borrowing, trade, and goods exports are not part of it. The balance does not add a second inflation or unrest rule. `--report` prints `budget_balance`
    - `budget_scale = national_gdp / (1000 * owned)` when `owned > 0`, else `1`. Income uses the same scale. Population is not multiplied again, so a real-sized GDP keeps spending on the same order as tax income. Reference GDP keeps the placeholder day-1 budget
    - each cost below is the old per-region amount times `budget_scale` (`upkeep = 2 * owned * budget_scale`, and the same for public, military, investment, education, healthcare, anti-corruption, policing, welfare, research, stability, agriculture, energy, materials)
    - With no player set, or for the player: `army_strength = max(0, army_strength + 0.5 * (M - 0.25) * owned)` (no combat). A positive change also stops at `40 * M * owned` (upkeep matches the military line) and at 20% of population, and at the strength today's cash can upkeep. The roster seed is cut to that same ceiling. AI countries (everyone else, once a player is set) step 0.5 per owned region toward `40 * M * owned`, with the same caps
    - `readiness` moves 0.01 toward `clamp(M * (1 + 0.5 * research_level), 0, 1)`. `deterrence = army * readiness`. `power_projection = deterrence * (0.25 + research_level)`. Unrest drops by the part of either score above army 10 at readiness 0.25, capped at 0.01. That placeholder cuts nothing
    - `army_upkeep = army_strength * 0.1 * budget_scale` (paid with other costs; unpaid → debt)
    - `costs = upkeep + public_spend + military_cost + invest_cost + educate_cost + healthcare_invest_cost + anti_corruption_cost + policing_cost + welfare_cost + research_cost + stability_cost + agriculture_cost + energy_cost + materials_cost + army_upkeep`
    - if `costs <= treasury + income`: `treasury = treasury + income - costs`; else unpaid → `debt`, `treasury = 0`
    - interest = `debt * interest_rate / 365` (single daily charge; also `last_debt_interest` / `--report debt_interest`); paid from treasury when possible, else unpaid interest → `debt`
    - a primary surplus `max(0, income - costs - interest paid)` pays debt and is part of the `debt_repayment` contribution. The treasury that was already on hand stays, unless the player repayment slider spends it
    - after interest: `payment = min(debt, treasury, 10 * R * budget_scale)`; subtract from treasury and debt
    - `make_period_contributions` exposes the current period's treasury, debt, and GDP flows (tax, tax_base, each spend, interest, repayment, borrowing, trade, net_exports, and GDP drivers, including `sectors`). Ephemeral; not saved; save version stays **v40**
    - owned regions: `infrastructure -= 0.00001`, then `infrastructure += 0.002 * I` (clamped to `[0, 1]`)
    - owned regions: `education += 0.002 * E + 0.001 * Rs` (clamped to `[0, 1]`)
    - owned regions: `healthcare += 0.002 * H` (clamped to `[0, 1]`)
    - country: `corruption -= 0.002 * A` (clamped to `[0, 1]`)
    - owned regions: `crime -= 0.002 * P` (clamped to `[0, 1]`)
    - owned regions: `unemployment -= 0.002 * W` (clamped to `[0, 1]`)
    - unrest `+= 0.004 * (T - 0.5)` (higher tax raises unrest; lower tax reduces it)
    - if `S > 0.5`: unrest `-= 0.004 * (S - 0.5)` (no spend relief at/below default)
    - owned regions: `unrest -= 0.002 * St` (clamped to `[0, 1]`)
    - owned regions: `unrest -= 0.002 * P` (clamped to `[0, 1]`)
    - owned regions: food, energy, and materials spending gains scale with population, production, and infrastructure (reference inputs keep the old `+1 * level` gain)
    - owned regions: `energy += 1.0 * En` (clamped to `≥ 0`; no upper cap)
    - owned regions: `materials += 1.0 * Mt` (clamped to `≥ 0`; no upper cap)
- **Placeholder stability:** after the economy step,
  - player **stability spending** `St` in `[0, 1]`, default `0` (`--stability COUNTRY LEVEL`)
  - each day in economy: `stability_cost = 3 * St * owned`; owned regions `unrest -= 0.002 * St`
  - if `treasury == 0`: owned regions `unrest += 0.01`
  - debt pressure: `unrest += min(0.02, 0.01 * debt / national_gdp)` (0 when debt is 0)
  - approval target also drops when `treasury == 0` or debt is large relative to GDP; the existing rebellion rules are unchanged
  - if `treasury > 0`: unrest drifts toward `baseline_unrest` by at most `0.0005` (rebelling regions do not drift unrest downward)
  - unrest always clamped to **`[0, 1]`**
- **Placeholder rebellion / secession (no battles):** after GDP, using final unrest:
  - if `unrest >= 0.75`: `high_unrest_days += 1`; else `high_unrest_days = 0`
  - if `high_unrest_days >= 30`: `rebelling = true`
  - if `unrest < 0.40`: `rebelling = false` and `rebelling_days = 0`; else while rebelling: `rebelling_days += 1`
  - while rebelling: region GDP is excluded from `national_gdp` that day; unrest does not drift down in the stability step
  - after flags update: each rebelling region adds `0.002` unrest to every other region with the same country (clamped to `[0, 1]`; no cross-country spread)
  - each day: country `approval -= 0.001 * (owned rebelling region count)` (clamped to `[0, 1]`; no rebelling regions → unchanged)
  - each owned rebelling region ties down `0.05` army that day (before secession; clamp ≥ 0); `--report` `army_tied_down`
  - if `rebelling_days >= 60`: region secedes into a new country (`id` = `s_` + region id; unique `iso2` like `X0`)
    - ownership moves; parent treasury/debt/army split by `region.gdp / sum(parent owned gdp)` (conserved)
    - breakaway uses default spending/tax; army is only its GDP share (no default starting army on top)
    - inherits region stocks/population/unrest/gdp; `seceded_from` = parent
    - relation(parent, breakaway) = `−0.5` (hostile; no trade by default)
    - completed secession is not reversed if unrest later falls
  - default new game has no rebellions → no secession
  - saved since GSGSAVE v36 (`rebelling_days`, `seceded_from`); older saves load with no secessions
- **Placeholder population (not real statistics):** after rebellion, using final unrest:
  - default start `1_000_000` when `.gsd` omits `population`
  - `population += population * 0.00005 * (1 - unrest)`; clamp at **`≥ 0`**
  - does **not** rescale tax income or the budget; national GDP is the treasury size
- **Placeholder infrastructure:**
  - each region stores `infrastructure` in `[0, 1]`, default **`0.5`** (optional `.gsd` field)
  - effective production = `production * (0.5 + infrastructure)` — defaults leave prior income unchanged
  - player **invest** `I` in `[0, 1]`, default `0` (`--invest COUNTRY LEVEL`)
  - each day after other costs: `invest_cost = 3 * I * owned`; `treasury = max(0, treasury - invest_cost)`
  - each owned region: `infrastructure -= 0.00001` (slow wear), then `infrastructure += 0.002 * I` (clamped to `[0, 1]`)
- **Placeholder unemployment:** after stability (before rebellion). One regional rate, not a second jobless statistic and not a measured unemployment rate:
  - default `0.05` when `.gsd` omits `unemployment`
  - player **welfare** `W` in `[0, 1]`, default `0` (`--welfare COUNTRY LEVEL`)
  - each day in economy: `welfare_cost = 3 * W * owned`; owned regions `unemployment -= 0.002 * W`
  - target starts at `0.05 + 0.25 * unrest`, then rises with the previous day's fractional GDP fall (capped), with food/energy/materials short of a one-day reserve, and while the owner is at war or has a rebelling region
  - the same target falls with education above `0.4`, infrastructure investment, and public spending above `0.5`
  - unemployment moves toward that target by at most `0.002` per day, then clamps to `[0, 1]`
  - if `unemployment > 0.05`: unrest `+= 0.002 * (unemployment - 0.05)` (clamped to `[0, 1]`), and approval's target falls with that excess
  - rebellion is still the existing unrest timer; unemployment does not start a rebellion by itself
  - a shortage also cuts that day's food, energy, and materials output (empty inputs cut it in half; a one-day reserve leaves output unchanged)
- **Placeholder regional resources (not real statistics):** after population,
  - each region stores `food`, `energy`, `materials` ≥ `0` (optional `.gsd` fields)
  - new-game default when omitted: `population * 0.0001 * 90` (~90 days of daily use at spending 0)
  - player **agriculture** `Ag` in `[0, 1]`, default `0` (`--agriculture COUNTRY LEVEL`)
  - player **energy spending** `En` in `[0, 1]`, default `0` (`--energy COUNTRY LEVEL`)
  - player **materials spending** `Mt` in `[0, 1]`, default `0` (`--materials COUNTRY LEVEL`)
  - each day in economy: `agriculture_cost = 3 * Ag * owned * budget_scale`; food gain is `1.0 * Ag` at reference population, production, and infrastructure, and scales with those three (and research)
  - energy and materials spending gains use the same scale (`1.0 * En` / `1.0 * Mt` at the reference)
  - each non-rebelling region also produces differentiated stocks:
    - `base = daily_use * (production / 10) * (0.5 + infrastructure) * (1 + 0.5 * research_level)`
    - defaults match daily use so stocks hold roughly steady; spending multiplies output (primary boost 1.0 on the matching slider, secondary 0.1 on the others)
  - after consumption, same-country non-rebelling regions share surplus above a one-day reserve with short regions (conserved; no cross-country / no rebelling)
  - after domestic sharing: international trade — short non-rebelling regions may buy surplus above reserve from other countries' non-rebelling regions (conserved; deterministic country/region order)
    - anchor prices (not real-world quotes): food `0.10`, energy `0.12`, materials `0.15` treasury per unit, then scaled per deal
    - a deeper shortage, and a buyer that cannot produce the good, raises the price paid
    - a larger surplus, and a seller that can replace the stock, lowers the price earned
    - a friendlier relation lowers the price; a cold relation that is still above the hostile cutoff raises it
    - sanctions, war, and a hostile relation still block the deal
    - the cash flow and any unpaid import are period contributions under `trade`
    - buyer pays from treasury, else unpaid → debt; seller treasury gains the payment
    - no trade when bilateral relation ≤ `−0.5` (hostile); default relation `0` still allows trade
    - default new game (steady production + ~90-day stocks) does not trade on day 1
    - ephemeral `last_trade_balance` and per-resource import/export quantities for `--report` (not saved)
- **Placeholder bilateral relations:** after population,
  - unordered pair score in `[-1, 1]`, default **`0`** (neutral); directed stance per ordered pair, default **`0`**
  - player **stance** `FROM TO L` in `[-1, 1]` (`--stance FROM TO LEVEL`)
  - each day: target = average of both directed stances; if either stance ≠ 0, relation moves toward target by `0.002`, else drifts toward `0` by `0.0005`; clamp to `[-1, 1]`
  - **alliances:** mutual unordered; form when both stances ≥ `0.5` and relation is not hostile (`> −0.5`); end when either stance drops below `0.5` or relation becomes hostile; while allied and relation `< 0.5`, relation also moves toward `0.5` by `0.001` (still clamped; does not pull down); no separate trade rule (allies are never hostile)
  - default new game has no alliances; breakaways start hostile to parent → not allied
  - does **not** change treasury by itself; hostile pairs skip international trade
  - relations/stances since GSGSAVE v35; alliances since **v37** (older saves load with no alliances)
  - `--report` lists `allies=`
  - **foreign aid:** `--aid FROM TO AMOUNT` sends treasury (conserved; capped by donor treasury; no debt); rejects self-aid and negative amounts; relation `+= amount * 0.001` (clamped); does not form alliances by itself; hostile pairs may still receive aid; `--report` `aid_sent=` / `aid_received=` (ephemeral; no save bump)
  - **sanctions:** directed (`--sanction FROM TO` / `--unsanction FROM TO`); while either side sanctions, no trade between them (plus the hostile trade block); each day relation `-= 0.001` (clamped; not an instant hostile jump); imposing ends any alliance; lifting does not auto-restore it; reject self-sanction; default new game has none; saved since GSGSAVE **v38**; `--report` `sanctioning=` / `sanctioned_by=`
  - **war / peace** (political only; `--war FROM TO` / `--peace FROM TO`): mutual; declare sets relation to ≤ `−0.5`, ends alliance, leaves sanctions unchanged; while at war, no trade and relation cannot drift above hostile; peace clears war only (no alliance restore; hostility may still block trade); reject self-war; default new game has none; saved since GSGSAVE **v39**; `--report` `wars=`
  - each day: `food -= population * 0.0001`, clamp at **`≥ 0`**
  - if `food == 0` after sharing+trade: unrest `+= 0.001`; else if `food < daily_use`: unrest `+= 0.0005 * (1 - food/daily_use)` (partial < empty)
  - each day: `energy -= population * 0.0001`, clamp at **`≥ 0`**
  - each day: `materials -= population * 0.0001`, clamp at **`≥ 0`**
  - empty/shortage energy and materials GDP penalties apply after sharing+trade (same rates as before; same-day stocks)
  - domestic prices are separate from the international unit price and are not saved. A stock below a one-day reserve raises that good's price above 1 and cuts real GDP; a surplus eases the price below 1 and supports real GDP. Exact reserve is price 1. An import that refills the reserve removes that pressure the same day. The GDP change is a period contribution (`food_price`, `energy_price`, `materials_price`)
  - does **not** change income
- **Placeholder education:** after unemployment,
  - each region stores `education` in `[0, 1]`, default **`0.4`** (optional `.gsd` field)
  - player **educate** `E` in `[0, 1]`, default `0` (`--educate COUNTRY LEVEL`)
  - player **research** `Rs` in `[0, 1]`, default `0` (`--research COUNTRY LEVEL`; distinct from educate)
  - each day in economy: `educate_cost = 3 * E * owned`; owned regions `education += 0.002 * E`
  - each day in economy: `research_cost = 3 * Rs * owned`; owned regions `education += 0.001 * Rs` (smaller than educate)
  - country `research_level` ≥ 0, default **0** (saved since GSGSAVE v34); each day `research_level += 0.002 * Rs - 0.0001` (clamp ≥ 0)
  - effective production uses `production * (1 + 0.5 * research_level)` for income and resource output; Rs=0 leaves level/production unchanged on day 1
  - each day after unemployment: `education -= 0.00005`, then `education += 0.0004 * S * (0.5 + infrastructure)` (clamped to `[0, 1]`)
  - if `education < 0.3`: unrest `+= 0.001`
  - does **not** change income, population growth, or resource stocks beyond the research_level production multiplier
- **Placeholder healthcare:** after education,
  - each region stores `healthcare` in `[0, 1]`, default **`0.4`** (optional `.gsd` field)
  - player **healthcare** `H` in `[0, 1]`, default `0` (`--healthcare COUNTRY LEVEL`)
  - each day in economy: `healthcare_invest_cost = 3 * H * owned`; owned regions `healthcare += 0.002 * H`
  - each day after education: `healthcare -= 0.00005`, then `healthcare += 0.0004 * S * (0.5 + infrastructure)` (clamped to `[0, 1]`)
  - if `healthcare < 0.3`: unrest `+= 0.001` and that day's population growth is **halved**
  - does **not** change income, education, or resource stocks
- **Placeholder corruption:** after healthcare,
  - each country stores `corruption` in `[0, 1]`, default **`0.3`** (optional `.gsd` field)
  - player **anti-corruption** `A` in `[0, 1]`, default `0` (`--anticorrupt COUNTRY LEVEL`)
  - each day in economy: `anti_corruption_cost = 3 * A * owned`; `corruption -= 0.002 * A`
  - if `S > 0.5`: `corruption -= 0.0003 * (S - 0.5)`; if `S < 0.5`: `corruption += 0.0003 * (0.5 - S)` (clamped to `[0, 1]`)
  - if `corruption > 0.6`: each owned region unrest `+= 0.001`
  - does **not** change income, education, healthcare, population, or resource stocks
- **Placeholder approval:** after corruption,
  - each country stores `approval` in `[0, 1]`, default **`0.5`** (optional `.gsd` field)
  - each day moves toward `clamp(0.5 - 0.4 * avg unrest + 0.1 * (S - 0.5) - fiscal - unemployment penalty - inflation penalty + living, 0, 1)` by at most `0.002` (unchanged if no owned regions)
  - living standard (derived; not saved; save version stays **v40**): owned non-rebelling `national GDP / population`, divided by the reference `1000 / 1_000_000`. The gap from 1 shifts the target by `0.20` per unit, capped at `±0.15`. The reference leaves the target unchanged. Population 0 adds nothing. Rebelling regions stay on the existing rebellion penalty and are left out of this ratio
  - if `approval < 0.3`: each owned region unrest `+= 0.001`
  - later in rebellion: `approval -= 0.001` per owned rebelling region (clamped to `[0, 1]`)
  - if `approval < 0.5`: that day's tax income `-= income * 0.10 * (0.5 - approval)` (spending unchanged)
  - does **not** change spending, corruption, education, healthcare, population, or resource stocks
- **Placeholder inflation:** after approval. Uses the domestic food, energy, and materials prices already computed (no second index). Those prices are from the previous resource day, so a shortage raises inflation the next morning:
  - each country stores yearly `inflation` in `[-0.05, 1.0]`, default **`0.02`** (optional `.gsd` field; already saved, no new version)
  - price term is `0.04 * max(0, mean(domestic prices) - 1)`. Prices at or below 1 add nothing, so easing pulls the target back toward the `0.02` baseline (plus any debt or spending pressure)
  - each day moves toward `clamp(0.02 + 0.04 * max(0, debt/national GDP) + 0.02 * max(0, S - 0.5) + price term, -0.05, 1.0)` by at most `0.0002`
  - if `inflation > 0.10`: each owned region unrest `+= 0.001` (the existing unrest rule; rebellion is unchanged)
  - if `inflation > 0.02`: approval target drops by `min(0.20, 0.5 * (inflation - 0.02))`, and tax income loses `0.5 * (inflation - 0.02)` of itself (a `purchasing_power` treasury contribution, applied after the revenue split). Baseline inflation leaves both unchanged
  - GDP still falls when inflation is above `0.02` (real output). The rate does not change debt, corruption, or population
- **Placeholder interest rate:** after inflation,
  - each country stores yearly `interest_rate` in `[0, 1]`, default **`0.04`** (optional `.gsd` field)
  - each day moves toward `clamp(0.02 + inflation + 0.02 * debt/national GDP, 0, 1)` by at most `0.0002`. Debt of 0 and inflation of `0.02` leave the target at the default `0.04`. When both ease, the extra terms drop and the rate steps back toward that baseline. Very high debt still raises unrest only through the existing stability cap (`min(0.02, 0.01 * debt/GDP)`)
  - does **not** accrue debt here (interest is charged once in the economy step)
  - does **not** change inflation, income, treasury, debt, approval, corruption, or population
- **Placeholder crime:** after interest rate,
  - each region stores `crime` in `[0, 1]`, default **`0.3`** (optional `.gsd` field)
  - player **policing** `P` in `[0, 1]`, default `0` (`--police COUNTRY LEVEL`)
  - each day in economy: `policing_cost = 3 * P * owned`; owned regions `crime -= 0.002 * P` and `unrest -= 0.002 * P` (clamped to `[0, 1]`)
  - each day moves toward `clamp(0.2 + 0.5 * unemployment, 0, 1)` by at most `0.0003`
  - if `crime > 0.6`: unrest `+= 0.001`
  - does **not** change unemployment, income, treasury, debt, interest, inflation, approval, corruption, or population
- **Placeholder GDP:** after crime,
  - each region stores `gdp` ≥ 0, default **`1000`** (optional `.gsd` field)
  - each day: `gdp += gdp * (0.0001 * infrastructure + 0.00005 * education - 0.0002 * unemployment - 0.0001 * unrest)`
  - if owner `inflation > 0.02`: also `gdp -= gdp * 0.0005 * (inflation - 0.02)`
  - if owner `corruption > 0.3`: also `gdp -= gdp * 0.0002 * (corruption - 0.3)`
  - if `healthcare < 0.5`: also `gdp -= gdp * 0.0002 * (0.5 - healthcare)`
  - if `education < 0.5`: also `gdp -= gdp * 0.0002 * (0.5 - education)`
  - if `crime > 0.3`: also `gdp -= gdp * 0.0002 * (crime - 0.3)`
  - if `unrest > 0.5`: also `gdp -= gdp * 0.0003 * (unrest - 0.5)` (in addition to the base unrest term)
  - energy/materials empty+shortage GDP penalties apply later in the resources step (after produce/consume/share/trade) using same-day stocks: empty `gdp -= gdp * 0.0002`; partial `gdp -= gdp * 0.0001 * severity`; clamp at **`≥ 0`**
  - sector output (ephemeral; not saved; save version stays **v40**): each region's GDP splits into agriculture, industry, and services. Anchor shares are `0.20` / `0.30` / `0.50` when agriculture, energy, materials, education, healthcare, and research spending are `0` and food, energy, and materials cover a one-day reserve. Agriculture spending and a food shortage move the agriculture share; energy and materials spending and those stocks move industry; education, healthcare, and research investment move services. The three outputs sum to regional GDP. Real GDP also gains `gdp * 0.0002 * (spend_index - 1)`, where `spend_index` is 1 at those default sliders (stock shortages change the mix only; the existing energy and materials penalties still change the level). `--report` sums the three outputs
  - country goods trade (ephemeral; not saved; save version stays **v40**), in the resource step after domestic prices, on post-trade stocks. A stock on a one-day reserve has position `0`; a surplus approaches `+1`; a shortage is `-(1 - coverage)`. Exports are agriculture output times a food surplus, and half of industry output for an energy or materials surplus. Imports are the anchor share of GDP (agriculture `0.20`, and `0.15` each for energy and materials) times the shortage. Services are not traded. At default sector sliders with stocks on the reserve, exports and imports are `0`. Otherwise `net = exports − imports`, then GDP and the treasury each change by `0.00005 * net` (unpaid imports become debt). `--report` prints `goods_exports`, `goods_imports`, and `net_exports`
  - national GDP (sum of owned regional GDP) scales tax income; does **not** change unrest, crime, education, healthcare, corruption, inflation, treasury rules, debt, unemployment, energy, or materials
- **Save format:** `GSGSAVE` **v42** (adds region `baseline_gdp`, D-006). **v2–v41 still load**; v41 and older load baseline_gdp at 1000. v41 added `readiness`; v40 has no readiness and loads at 0.25. v40+ also stores `player_country` (older saves load with none). **v1 is not supported.**
- **Player country:** optional controlled country id (`--player ID`); empty = none (default new game / older saves). Persisted in saves.
- **Country summary:** compact read-only view (`--summary [ISO]`, defaults to `--player`): date, treasury, debt, gdp, unrest, rebelling_regions, allies, wars, sanctioning, sanctioned_by.
- **World data:** default pack is `data/world/roster/` (195 UN members + observers; 1121 regions; ISO alpha-3 ids). Population, a GDP-per-capita index, unemployment, healthcare, corruption, debt (debt-to-GDP times game GDP), inflation, and central-government tax revenue share are open-data values where a source exists. Army strength is `active_personnel / 10000` and the military slider is seeded from `military_gdp_share` (0.02 of GDP → 0.25). Interest, approval, infrastructure, education, and crime stay at the simulation defaults; the reasons are in `data/world/roster/SOURCES.md`. Tax revenue share does not change the tax-rate slider. `data/world/example/` remains a small placeholder pack (army 10, military slider 0.25). Save format is `GSGSAVE` v42.

## CI

GitHub Actions builds and runs all tests on Linux (g++) and Windows (MSVC, generator `Visual Studio 18 2026`).
