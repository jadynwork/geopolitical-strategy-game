# Fill meshes (triangulated country / region polygons)

Precomputed triangle meshes so the globe can fill countries and regions
(selection, ownership colors) without triangulating at runtime.

**Does not modify** GSGB packs, LOD packs, caps, neighbors, labels, segment
geometry, sides, or country/region segment indexes.

| Level | Manifest | Packs |
| --- | --- | --- |
| 0 (full) | `fill_meshes.gsbfm` | `fill_packs/fill_*.gsbf` |
| 1 | `lod1/fill_meshes.gsbfm` | `lod1/fill_packs/` |
| 2 | `lod2/fill_meshes.gsbfm` | `lod2/fill_packs/` |

Packs are delta+zigzag encoded and split under ~40 MiB.

## Geometry

- Polygon parts grouped by GeoJSON winding (CCW exterior, CW holes)
- Longitudes unwrapped for antimeridian continuity before triangulation
- Triangulated with an in-tree ear-clipper (hole bridges + ear clipping); holes
  respected
- Multi-part features (islands) → separate parts, concatenated into one mesh
- Triangle winding is **CCW** in the unwrapped lon/lat plane
- Vertices stored as degrees×1e7; lon may lie outside [-180, 180] within a part

## Loader

```cpp
#include "gsg/borders/fill_mesh.hpp"

auto fills = gsg::borders::FillMeshIndex::load_lod("data/borders", 2);
const auto& isl = fills.triangles_for("ISL");
const auto& wa = fills.triangles_for("USA", washington_id);
// isl.vertices[i].lon/lat, isl.indices[3*t + 0/1/2]
```

## Rebuild

```bash
cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release
cmake --build build/borders --target gsg_borders_build_fill_meshes
./build/borders/gsg_borders_build_fill_meshes data/borders
```

## File format (`GSBF` v1)

Little-endian pack magic `GSBF`. Each entity: kind (ADM0/ADM1), ISO, optional
region id, vertex count + delta-encoded int32 e7 lon/lat, index count + uint32
indices (triples). Manifest `GSBFILLMANIFEST 1` lists packs and triangle stats.

Triangulation is implemented in `src/borders/src/fill_mesh.cpp` (ear clipping
with hole elimination); no third-party geometry library.
