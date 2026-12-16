# Geopolitical strategy game

Phase 0 foundation: a **headless, deterministic simulation core**, **world data loader**, and a **small placeholder economy**. No renderer, window, globe, UI, politics, or battles yet.

## Requirements

- CMake 3.20+
- A C++20 compiler
  - **Windows:** MSVC with Visual Studio Community 2026 (CMake generator `Visual Studio 18 2026`)
  - **Linux / CI:** g++ 10+ or clang++ 12+ (standard library only; no game engines or media libraries)

## Layout

| Path | Role |
|------|------|
| `src/sim/` | Simulation library (`gsg::sim`) — clock, RNG, live world state, save/load |
| `src/data/` | World content loader (`gsg::data`) — `.gsd` countries/regions |
| `src/app/` | Headless executable: loads world data, advances day ticks |
| `data/world/roster/` | **Default** world: 195 real countries (UN members + observers); numeric fields are placeholders |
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
- **Headless report:** `--report ISO` prints date, treasury, debt, debt_interest (interest charged on the last economy day; 0 if debt was 0), trade_balance and per-resource export/import quantities from the last international trade day, aid_sent / aid_received, hostile_partners / friendly_partners (relation scores at/below −0.5 or at/above 0.5), allies, sanctioning / sanctioned_by, wars, seceded_from / breakaway_countries, GDP, population, food, energy, materials, unrest, rebelling_regions, rebelling_gdp_lost, unemployment, education, healthcare, approval, corruption, military, army_strength, army_tied_down, stability_spending (default 0), and current spending levels for a country (`id` or `iso2`) after the run; unknown ISO exits non-zero.
- **RNG:** `DeterministicRng` (xorshift64*) with an explicit seed and serializable 64-bit state. Same seed + same inputs ⇒ same results.
- **Live world state:** after loading a `.gsd` pack, `Simulation::load_world_data` copies country/region ids, ownership, and placeholder unrest into runtime state. Each day tick advances that state deterministically (tiny placeholder unrest churn, then economy).
- **Placeholder economy (not real statistics):**
  - Initial treasury per country: `100`; region production: `10`
  - Player **tax** `T` in `[0, 1]`, default `0.5` (`--tax COUNTRY RATE`)
  - Player **public spending** `S` in `[0, 1]`, default `0.5` (`--spend COUNTRY LEVEL`)
  - Player **military spending** `M` in `[0, 1]`, default `0.25` (`--military COUNTRY LEVEL`); army starts at `10`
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
    - `base = Σ production * (0.5 + infrastructure) * (population / 1_000_000) * (1 - unrest)` — population scale uses fixed default start (not a stored per-region baseline; avoids save bump)
    - `national_gdp = Σ gdp` over owned non-rebelling regions (derived; not stored); rebelling regions contribute 0 that day
    - `income = base * (T / 0.5)`; if `owned > 0`, multiply by `national_gdp / (1000 * owned)` — default gdp on every owned region leaves prior income unchanged
    - if `approval < 0.5`: `income -= income * 0.10 * (0.5 - approval)` (does not change spending; default approval leaves income unchanged)
    - `upkeep = 2 * owned`
    - `public_spend = 3 * S * owned`
    - `military_cost = 4 * M * owned`
    - `army_strength = max(0, army_strength + 0.5 * (M - 0.25) * owned)` (no combat)
    - `army_upkeep = army_strength * 0.1` (paid with other costs; unpaid → debt)
    - `invest_cost = 3 * I * owned`
    - `educate_cost = 3 * E * owned`
    - `healthcare_invest_cost = 3 * H * owned`
    - `anti_corruption_cost = 3 * A * owned`
    - `policing_cost = 3 * P * owned`
    - `welfare_cost = 3 * W * owned`
    - `research_cost = 3 * Rs * owned`
    - `stability_cost = 3 * St * owned`
    - `agriculture_cost = 3 * Ag * owned`
    - `energy_cost = 3 * En * owned`
    - `materials_cost = 3 * Mt * owned`
    - `costs = upkeep + public_spend + military_cost + invest_cost + educate_cost + healthcare_invest_cost + anti_corruption_cost + policing_cost + welfare_cost + research_cost + stability_cost + agriculture_cost + energy_cost + materials_cost + army_upkeep`
    - if `costs <= treasury + income`: `treasury = treasury + income - costs`; else unpaid → `debt`, `treasury = 0`
    - interest = `debt * interest_rate / 365` (single daily charge; also `last_debt_interest` / `--report debt_interest`); paid from treasury when possible, else unpaid interest → `debt`
    - after interest: `payment = min(debt, treasury, 10 * R)`; subtract from treasury and debt
    - owned regions: `infrastructure -= 0.0001`, then `infrastructure += 0.002 * I` (clamped to `[0, 1]`)
    - owned regions: `education += 0.002 * E + 0.001 * Rs` (clamped to `[0, 1]`)
    - owned regions: `healthcare += 0.002 * H` (clamped to `[0, 1]`)
    - country: `corruption -= 0.002 * A` (clamped to `[0, 1]`)
    - owned regions: `crime -= 0.002 * P` (clamped to `[0, 1]`)
    - owned regions: `unemployment -= 0.002 * W` (clamped to `[0, 1]`)
    - unrest `+= 0.004 * (T - 0.5)` (higher tax raises unrest; lower tax reduces it)
    - if `S > 0.5`: unrest `-= 0.004 * (S - 0.5)` (no spend relief at/below default)
    - owned regions: `unrest -= 0.002 * St` (clamped to `[0, 1]`)
    - owned regions: `unrest -= 0.002 * P` (clamped to `[0, 1]`)
    - owned regions: `food += 1.0 * Ag` (clamped to `≥ 0`; no upper cap)
    - owned regions: `energy += 1.0 * En` (clamped to `≥ 0`; no upper cap)
    - owned regions: `materials += 1.0 * Mt` (clamped to `≥ 0`; no upper cap)
- **Placeholder stability:** after the economy step,
  - player **stability spending** `St` in `[0, 1]`, default `0` (`--stability COUNTRY LEVEL`)
  - each day in economy: `stability_cost = 3 * St * owned`; owned regions `unrest -= 0.002 * St`
  - if `treasury == 0`: owned regions `unrest += 0.01`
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
  - scales effective production by `population / 1_000_000` (fixed reference = new-game default; no stored start population / no GSGSAVE bump)
- **Placeholder infrastructure:**
  - each region stores `infrastructure` in `[0, 1]`, default **`0.5`** (optional `.gsd` field)
  - effective production = `production * (0.5 + infrastructure) * (population / 1_000_000)` — defaults leave prior income unchanged
  - player **invest** `I` in `[0, 1]`, default `0` (`--invest COUNTRY LEVEL`)
  - each day after other costs: `invest_cost = 3 * I * owned`; `treasury = max(0, treasury - invest_cost)`
  - each owned region: `infrastructure -= 0.0001` (slow wear), then `infrastructure += 0.002 * I` (clamped to `[0, 1]`)
- **Placeholder unemployment:** after stability (before rebellion):
  - default `0.05` when `.gsd` omits `unemployment`
  - player **welfare** `W` in `[0, 1]`, default `0` (`--welfare COUNTRY LEVEL`)
  - each day in economy: `welfare_cost = 3 * W * owned`; owned regions `unemployment -= 0.002 * W`
  - target = `clamp(0.05 + 0.25 * unrest, 0, 1)`; unemployment moves toward it by ≤ `0.002`
  - if `unemployment > 0.05`: unrest `+= 0.002 * (unemployment - 0.05)` (clamped to `[0, 1]`)
- **Placeholder regional resources (not real statistics):** after population,
  - each region stores `food`, `energy`, `materials` ≥ `0` (optional `.gsd` fields)
  - new-game default when omitted: `population * 0.0001 * 90` (~90 days of daily use at spending 0)
  - player **agriculture** `Ag` in `[0, 1]`, default `0` (`--agriculture COUNTRY LEVEL`)
  - player **energy spending** `En` in `[0, 1]`, default `0` (`--energy COUNTRY LEVEL`)
  - player **materials spending** `Mt` in `[0, 1]`, default `0` (`--materials COUNTRY LEVEL`)
  - each day in economy: `agriculture_cost = 3 * Ag * owned`; owned regions `food += 1.0 * Ag` (clamped to `≥ 0`)
  - each day in economy: `energy_cost = 3 * En * owned`; owned regions `energy += 1.0 * En` (clamped to `≥ 0`)
  - each day in economy: `materials_cost = 3 * Mt * owned`; owned regions `materials += 1.0 * Mt` (clamped to `≥ 0`)
  - spending flat gains stay as above; each non-rebelling region also produces differentiated stocks:
    - `base = daily_use * (production / 10) * (0.5 + infrastructure) * (1 + 0.5 * research_level)`
    - defaults match daily use so stocks hold roughly steady; spending multiplies output (primary boost 1.0 on the matching slider, secondary 0.1 on the others)
  - after consumption, same-country non-rebelling regions share surplus above a one-day reserve with short regions (conserved; no cross-country / no rebelling)
  - after domestic sharing: international trade — short non-rebelling regions may buy surplus above reserve from other countries' non-rebelling regions (conserved; deterministic country/region order)
    - PLACEHOLDER prices: food `0.10`, energy `0.12`, materials `0.15` treasury per unit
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
  - each day moves toward `clamp(0.5 - 0.4 * avg unrest + 0.1 * (S - 0.5), 0, 1)` by at most `0.002` (unchanged if no owned regions)
  - if `approval < 0.3`: each owned region unrest `+= 0.001`
  - later in rebellion: `approval -= 0.001` per owned rebelling region (clamped to `[0, 1]`)
  - if `approval < 0.5`: that day's tax income `-= income * 0.10 * (0.5 - approval)` (spending unchanged)
  - does **not** change spending, corruption, education, healthcare, population, or resource stocks
- **Placeholder inflation:** after approval,
  - each country stores yearly `inflation` in `[-0.05, 1.0]`, default **`0.02`** (optional `.gsd` field)
  - each day moves toward `clamp(0.02 + 0.04 * max(0, debt / 1000) + 0.02 * max(0, S - 0.5), -0.05, 1.0)` by at most `0.0002`
  - if `inflation > 0.10`: each owned region unrest `+= 0.001`
  - does **not** change income, treasury, debt, approval, corruption, or population
- **Placeholder interest rate:** after inflation,
  - each country stores yearly `interest_rate` in `[0, 1]`, default **`0.04`** (optional `.gsd` field)
  - each day moves toward `clamp(0.02 + inflation, 0, 1)` by at most `0.0002`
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
  - national GDP (sum of owned regional GDP) scales tax income; does **not** change unrest, crime, education, healthcare, corruption, inflation, treasury rules, debt, unemployment, energy, or materials
- **Save format:** `GSGSAVE` **v40** (adds `player_country`). **v2–v39 still load** with no player country. **v1 is not supported.**
- **Player country:** optional controlled country id (`--player ID`); empty = none (default new game / older saves). New games may set it; persisted in saves.
- **Player actions:** `apply_player_action` from the player country toward a target — `impose_sanction`, `lift_sanction`, `send_aid`, `declare_war`, `make_peace` (reuses existing helpers; rejects no player / missing target / self). Headless: `--player-action ACTION TARGET [AMOUNT]`.
- **Domestic budget:** `apply_player_domestic_budget` (`set_domestic_budget`) sets the player country's agriculture, energy, materials, research, and military spending in `[0, 1]` via existing levers (atomic; rejects no player / out-of-range). No save-format bump (fields already persisted). Headless: `--player-budget AG EN MAT RS MIL`.
- **Player tax / stability:** `apply_player_tax_rate` / `apply_player_stability_spending` set existing `tax_rate` and `stability_spending` in `[0, 1]` for the player country (reject no player / out-of-range; no change on reject). Headless: `--player-tax RATE`, `--player-stability LEVEL`. Already persisted (no save bump).
- **Player education / healthcare:** `apply_player_education_investment` / `apply_player_healthcare_investment` set existing investment levers in `[0, 1]` (same reject rules). Headless: `--player-education LEVEL`, `--player-healthcare LEVEL`. Already persisted (no save bump).
- **Player stance:** `apply_player_stance(target, stance)` sets the player country's directed stance toward a target in `[-1, 1]` via existing `set_stance` (reject no player / missing or self target / out-of-range; no change on reject). Relation drift and alliance rules unchanged. Headless: `--player-stance TARGET VALUE`. Already persisted (no save bump).
- **Player decision state:** `make_player_decision_state` returns a compact read-only snapshot for the player country (domestic spend levels, tax, stability, education/healthcare investment, treasury, debt, gdp, unrest, non-default outgoing stances). Empty when no player country is set. Not saved; no save bump.
- **Budget readout:** `make_player_budget_readout` / `--budget-readout [ISO]` shows tax_rate, stability_spending, education_investment, healthcare_investment, domestic spend levels, plus PLACEHOLDER daily effects from the last economy day: `food_delta`, `energy_delta`, `materials_delta`, `research_level_delta`, `army_strength_delta`, `budget_treasury_cost` (ephemeral; not saved).
- **Country summary:** compact read-only view (`--summary [ISO]`, defaults to `--player`): date, treasury, debt, gdp, unrest, rebelling_regions, tax_rate, stability_spending, education_investment, healthcare_investment, non-default outgoing stances, allies, wars, sanctioning, sanctioned_by.
- **World data:** default pack is `data/world/roster/` (195 UN members + observers; ISO alpha-3 ids). `data/world/example/` remains a small placeholder pack. Numeric gameplay fields are PLACEHOLDER defaults — not real statistics.

## CI

GitHub Actions builds and runs all tests on Linux (g++) and Windows (MSVC, generator `Visual Studio 18 2026`).
