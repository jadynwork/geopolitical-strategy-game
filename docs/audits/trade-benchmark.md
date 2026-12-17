# Trade benchmark (T-010 / KI-006)

Branch `audit/trade-benchmark`, cut from `integration/playable-build` at f491736.
Measurement only: no file under `src/` was changed.

## Method
- Executable `gsg_bench_trade` (`tests/bench_trade.cpp`, target in `tests/CMakeLists.txt`,
  built whenever `GSG_BUILD_TESTS=ON`; not registered with ctest).
- Loads the real roster world (`${GSG_DATA_ROOT}/world/roster`, 195 countries, 1,121
  regions) with the default seed 0xC0FFEE (12648430), the same default as `gsg_headless`.
- Pass 1 (reference): `Simulation::tick_one_day()` timed per day with `steady_clock`.
- Pass 2 (phases): the same days replayed through the public `WorldState::apply_*_day`
  functions in `advance_day` order (`src/sim/src/world_state.cpp:2672`), each phase
  timed. `apply_resources_day` is split: its steps 1-2 (production/consumption,
  domestic sharing) and step 4 (shortage unrest) are mirrored in the benchmark so the
  real `apply_international_trade_day` (`world_state.cpp:2411`) is called and timed
  alone, on the exact state it sees in the game.
- Fingerprint: FNV-1a 64 of `serialize_simulation(sim)` (hexfloat output, so every
  double is bit-exact), at day 30 and day N. Pass 2 must reproduce pass 1's fingerprints
  or the program exits 3; this proves the phase mirror is exact.
- Day 1-30 and day 1-365 statistics come from the same `--days 365` run.
- 5 process runs; table values are the median of the 5 per-run values.

Re-run: `build\tests\Release\gsg_bench_trade.exe --days 365` (about 5 minutes per run).

## Machine
AMD Ryzen 9 7940HS (8 cores / 16 threads, 4.0 GHz max), 13.7 GB RAM, Windows 11 Home
10.0.26300, MSVC 19.52.37032 (VS 18 2026), CMake 4.4.4, Release (`/O2`).
Laptop: runs 2 and 3 were 20-60% slower than the others (thermal or background load), so
treat single numbers as +/-30%.

## Results (median of 5 runs)
| window | whole day step, mean ms/day | trade step, mean ms/day | trade max ms/day |
|---|---|---|---|
| days 1-30 | 25.5 | 2.0 | 4.2 |
| days 1-365 | 429.8 | 4.9 | 25.6 |

Per-run day 1-365 means (day step / trade): 433.7/4.9, 429.8/6.9, 544.4/6.6, 417.2/4.6,
372.4/4.4. Day 1-365 median-of-days for the day step is 74-131 ms; the mean is pulled up
by late days of 2.3-3.9 s.

Phase breakdown, days 1-365 (median of 5 runs, ms/day):
| phase | ms/day | share |
|---|---|---|
| unemployment | 372.0 | ~88% |
| rebellion | 23.9 | ~5.6% |
| resources: production + domestic sharing | 5.1 | 1.2% |
| resources: international trade | 4.9 | 1.2% |
| everything else | < 5 each | < 1% each |

Days 1-30: unemployment 9.6 ms (40%), approval 3.0, resources prod+share 2.3,
trade 1.9 (8%), everything else below 1.3.

Needy (region, resource) pairs entering trade: 0 on every day 1-30 (domestic sharing
covers all shortages); mean 181.8 and max 891 over days 1-365.
Country count: 195 at day 30, **1,645 at day 365** (secession creates breakaway countries).

## Fingerprint (seed 12648430, roster world)
- day 30: `e85c5113de1451e2`
- day 365: `e215f47f43282839`

Identical in all 6 runs (5 timing runs plus one run after adding the country-count line).

## Where the time goes
**Trade (KI-006).** The measured cost is far below the feared "O(resources x countries x
regions) per needy region" worst case, because domestic sharing leaves few needy regions
and a needy region usually finds a seller early and `break`s. The dominant cost is the
*outer* scan, which runs even when nothing is needy: for each of 3 resources, for every
buyer country, every region is checked with a `std::string` compare
(`world_state.cpp:2450-2452`), i.e. 3 x countries x regions compares per day:
3 x 195 x 1,121 = 656k (about 2 ms) at start, 3 x 1,645 x 1,121 = 5.5M once secession
has multiplied the countries. The inner seller scan (`:2464-2467`) repeats the same
pattern per needy region and explains the 20-40 ms spikes on high-need days.

**Not trade: unemployment.** `apply_unemployment_day` (`world_state.cpp:1381`) builds
`at_war_flag` with a loop over all country pairs that calls `at_war(id, id)` (`:1386-1392`),
and `at_war` (`:918`) does two linear `find_country_index` string scans: O(n^3) string
compares. At n=195 that is ~4M compares (~9.6 ms); at n=1,645 it is ~2.2 billion, which is
the 2-4 s late-game days. This is 88% of all simulation time over a year and is the real
performance problem; it deserves its own known-issue entry.
`apply_rebellion_day` (`:2052`) has a regions x regions loop (`:2073-2077`) worth 24 ms/day.

The growth from 195 to 1,645 countries in one simulated year also looks like a
balance question for the secession rules; it is out of scope here and is only reported.

## Optimisation proposal (not implemented)
Trade: at the start of `apply_international_trade_day`, build once a
`std::vector<std::vector<std::size_t>> regions_of_country` (region indices in ascending
order, grouped by the country's index, resolved with one id lookup per region), and
replace both `for (ri / di : all regions) if (regions_[x].country != countries_[c].id)`
scans with iteration over `regions_of_country[c]`. Buyer, seller and region visiting
order is unchanged, so every floating-point operation happens in the same order and the
fingerprint must stay `e215f47f43282839`. Expected: the 656k-5.5M string compares per day
drop to ~1,121 lookups, taking trade from 2-5 ms to well under 1 ms. Index regions once
per call (not per resource) because trade does not change ownership or `rebelling`.

Higher value, separate task: in `apply_unemployment_day`, the pair loop already has the
indices `i, j`; reading `wars_[pair_index(i, j, n)]` directly instead of
`at_war(countries_[i].id, countries_[j].id)` turns O(n^3) string compares into O(n^2)
byte reads (expected: hundreds of ms to a few ms per late-game day). The per-region
owner lookups there (`find_country` plus a second linear scan) can share the same
country-index map. Both must keep the fingerprint identical.

## Commands and exit codes
| command | exit |
|---|---|
| `cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DGSG_BUILD_TESTS=ON` | 0 |
| `cmake --build build --config Release --parallel` | 0 |
| `build\tests\Release\gsg_bench_trade.exe --days 365` (x5, then x1 after adding the country count) | 0 each |
| `ctest --test-dir build -C Release --output-on-failure` | 8 (1 of 2 ctest tests failed) |

ctest: `gsg_data` loader tests passed; `gsg_tests` reported 436 passed, 1 failed. The one
failure is the known KI-017 `default_sliders_five_year_economy_stays_in_bounds`
("AFG year 1 treasury collapsed or ran away from GDP"); this branch changes no sim code.
Logs: `build/logs/*.log` (not committed).
