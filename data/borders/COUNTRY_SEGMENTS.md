# Per-country ADM0 segment index

Sidecar mapping each country ISO to the unique **ADM0** border segments
(country land borders + coastlines) where that country is on either side.

**Does not modify** GSGB packs, LOD packs, caps, neighbors, labels, segment
geometry packs, or `segment_sides.gsbd`.

| Level | File |
| --- | --- |
| 0 (full) | `country_segments.gsbci` |
| 1 | `lod1/country_segments.gsbci` |
| 2 | `lod2/country_segments.gsbci` |

Indices refer into `BorderSegmentIndex` for the same LOD (same order as
`border_segments.gsbsm` / packs). Shared land borders appear in **both**
countries’ lists. Region-internal segments are not indexed here.

## Loader

```cpp
#include "gsg/borders/country_segments.hpp"

auto segs = gsg::borders::BorderSegmentIndex::load_lod("data/borders", 2);
auto by_iso = gsg::borders::CountrySegmentIndex::load_lod("data/borders", 2);
for (std::uint32_t i : by_iso.segments_for("CAN")) {
  const auto& seg = segs.at(i);  // CountryLand or CountryCoast
}
```

## Rebuild

```bash
cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release
cmake --build build/borders --target gsg_borders_build_country_segments
./build/borders/gsg_borders_build_country_segments data/borders
```

## File format (`GSBI` v1)

Little-endian. Magic `GSBI`. Level, snapshot, then sorted ISO table: each entry
is 3-char ISO + count + ascending unique `uint32` segment indices.
