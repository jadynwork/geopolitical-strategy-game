# Ring bounding caps (visibility sidecar)

Sidecar files next to each LOD’s packs. **Existing GSGB packs are not
modified.**

| Level | Caps file |
| --- | --- |
| 0 (full) | `ring_caps.gsbc` |
| 1 | `lod1/ring_caps.gsbc` |
| 2 | `lod2/ring_caps.gsbc` |

## Purpose

Each ring gets a unit-sphere **bounding cap**: axis direction + angular half-radius
that contains every vertex. A renderer can skip rings whose caps lie entirely on
the far side of the globe.

No per-vertex XYZ cache is stored (that would dwarf the packs). Caps alone are
enough for conservative visibility.

## Sphere convention

Matches the globe UV sphere:

- `x = cos(lat)·cos(lon)`, `y = sin(lat)`, `z = cos(lat)·sin(lon)`
- View direction = unit vector from sphere center toward the camera
- Horizon half-angle `H = acos(radius / eye_distance)` for a centered unit globe

A cap with center `C` and angle `α` **may be visible** iff
`angle(view, C) ≤ H + α` (intersects the visible cone; horizon-crossing included;
far-side-only excluded).

## Cap construction

Normalized mean of ring vertices (closing duplicate skipped). Angular radius =
max angle from that axis to any vertex, plus a tiny float32 slack. If the mean
is near zero (antipodal spread), the cap is the full sphere (`α = π`).

## File format (`GSBC` v1)

Little-endian binary:

```
char     magic[4] = "GSBC"
uint16   version = 1
uint16   flags = 0
uint32   level
uint16   snapshot_len + utf8 snapshot
uint32   country_count
uint32   region_count
uint32   ring_count
uint32   string_table_bytes
u8       string_table[...]
Country  countries[country_count]
Region   regions[region_count]     # flat, country order
float32  caps[ring_count][4]       # cx, cy, cz, angle_rad
```

`Country`: `char iso[3]`, `u8 pad`, `uint32 adm0_ring_count`, `uint32 region_count`  
`Region`: `uint32 id_string_offset`, `uint32 ring_count`

Ring order matches a Dataset walk: each country’s ADM0 rings, then each region’s
rings in order.

## Rebuild

```bash
cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release
cmake --build build/borders --target gsg_borders_build_caps
./build/borders/gsg_borders_build_caps data/borders
```

## Loader

```cpp
#include "gsg/borders/caps.hpp"

auto caps = gsg::borders::RingCapIndex::load_lod("data/borders", /*level=*/2);
auto view = gsg::borders::lat_lon_to_unit(/*lat=*/40.0, /*lon=*/-98.0);
const double H = std::acos(1.0 / 3.0);  // eye distance 3 on unit sphere
auto visible = caps.query_visible(view, H);
```
