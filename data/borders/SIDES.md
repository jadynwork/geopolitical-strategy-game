# Segment sides (adjacency sidecar)

For each unique border segment, which land entities (and ocean) lie on either
side. **Does not modify** GSGB packs, LOD packs, ring caps, neighbors, labels,
or segment geometry packs — only adds `segment_sides.gsbd` next to each
`border_segments.gsbsm`.

| Level | File |
| --- | --- |
| 0 (full) | `segment_sides.gsbd` |
| 1 | `lod1/segment_sides.gsbd` |
| 2 | `lod2/segment_sides.gsbd` |

Records are in the same order as `BorderSegmentIndex`.

## Semantics

| Segment kind | Left | Right |
| --- | --- | --- |
| Country land border | country A | country B |
| Country coastline | country | **ocean** |
| ADM1 internal (shared) | region + parent country | region + parent country |
| ADM1 unmatched / coast-like | region + parent country | **ocean** |

Ocean is an explicit flag (`is_ocean`), not a fake ISO.

## Loader

```cpp
#include "gsg/borders/segment_sides.hpp"

auto segs = gsg::borders::BorderSegmentIndex::load_lod("data/borders", 2);
auto sides = gsg::borders::SegmentSideIndex::load_lod("data/borders", 2);
assert(sides.size() == segs.size());
const auto& pair = sides.at(i);
// pair.left.iso / pair.right.is_ocean / pair.left.region_id …
```

## Rebuild

```bash
cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release
cmake --build build/borders --target gsg_borders_build_segment_sides
./build/borders/gsg_borders_build_segment_sides data/borders
```

## File format (`GSBD` v1)

Little-endian. Magic `GSBD`. Level, snapshot, ISO table, region-id string table,
then N records: flags (`left_ocean`, `right_ocean`), left/right ISO indices,
left/right region indices (`0xffffffff` = none).
