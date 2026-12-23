# Globe geometry (CPU)

UV sphere mesh + orbit camera + CPU shaded preview with imported ADM0 country
borders. Matrix math is hand-written (no GLM).

## Mesh

`make_uv_sphere(lat_segments, lon_segments, radius)`:

| Count | Formula |
|-------|---------|
| vertices | `(lat_segments + 1) * (lon_segments + 1)` (longitude seam duplicated) |
| triangles | `lat_segments * lon_segments * 2` |
| indices | `triangles * 3` |

Latitude stacks run north→south pole; longitude slices around +Y.

## Camera

`OrbitCamera`: yaw, pitch, distance around `target`. Produces right-handed
view + perspective matrices (`view_projection_matrix`).

Defaults look from **+X** so the image-center ray hits near lat 0° / lon 0°.

## Picking

`pick_globe(camera, pixel_x, pixel_y, width, height, radius)` casts a ray and
intersects the sphere at `camera.target`. Miss → empty optional.

**Lat/lon convention** (also in `pick.hpp`):

| Axis / range | Meaning |
|--------------|---------|
| +Y / −Y | North pole (+90°) / south pole (−90°) |
| Latitude | `asin(n_y)` degrees, **[-90, 90]** |
| Longitude 0° | Along **+X** from the sphere center |
| Longitude + | Toward **+Z** (right-hand around +Y), matches UV θ |
| Longitude range | `atan2(n_z, n_x)` degrees, **(-180, 180]** |

Increasing yaw from the default moves the center-hit longitude **negative**.

`OutlineIndex` (`outline_index.hpp`) tells which countries or regions such a point
is in, from the outlines the map draws. It takes about 7 µs on land and 20 µs among
Ontario's 37,000 islets, so it can be asked on every frame.

## Lat/lon polylines

`draw_lat_lon_polyline` projects a sequence of lat/lon vertices, hides the far
hemisphere, and **splits** segments that cross the silhouette horizon.

## ADM0 / ADM1 border overlays

The border data has a point every few metres of coast, far more than a globe can
show. `thin_outline` (`thin_outline.hpp`) leaves out the points that a straight
line passes within a given distance of. Within 200 m, 1 in 18 is enough for the
countries, and a 1920×1080 picture of the globe has the same border pixels but
for a few islets.

`border_overlay.hpp` draws outlines from `gsg::borders` (via lat/lon rings):

1. `build_border_geometry` — lat/lon → sphere `Vec3` once.
2. `ensure_border_overlay` / `project_border_overlay` — horizon-clipped
   projection into a transparent overlay (`stroke_width` 2 for countries,
   1 for regions; regions use a lighter color).
3. `blit_border_overlay` — copy opaque strokes onto the shaded framebuffer.

ADM1 is drawn under ADM0 so country borders stay readable. The DX12 window
toggles ADM1 with **R** / **1**.

**Measured** (Linux Release, 4 threads, 640×480, cached world points):

| Layer | Points, project | Within 200 m, project |
|-------|-----------------|-----------------------|
| ADM0  | 19.5M, 304 ms   | 1.06M, 15 ms          |
| ADM1  | 63.7M, 1122 ms  | 2.04M, 28 ms          |

Overlay blit ≈ **0.25 ms**. Rebuild only when camera/size changes; mid-drag skips
rebuild so orbit stays responsive.

## Orbit controls (no window wiring)

`apply_orbit_controls(camera, input)` takes plain `dx` / `dy` / `wheel_delta` /
`primary_down`. Drag right increases yaw; drag down decreases pitch (clamped).
Positive wheel zooms in (distance clamped to `[min_distance, max_distance]`).

## Shaded fill

`draw_shaded_globe` ray-marches each pixel, applies Lambert lighting from a
fixed directional light, and darkens the limb. Wireframe (`clear_background =
false`) and the border overlay draw on top.

## Sample images

| File | Contents |
|------|----------|
| `samples/globe_wireframe.ppm` | UV sphere wireframe |
| `samples/globe_polylines.ppm` | Wireframe + yellow test lat/lon polyline |
| `samples/globe_shaded.ppm` | Shaded globe + faint wireframe + test polyline |
| `samples/globe_borders.ppm` | Shaded globe + full-res ADM0 country borders |
| `samples/globe_adm1.ppm` | Shaded globe + ADM1 regions under ADM0 |
| `samples/globe_highlight.ppm` | ADM0 + amber highlight on USA |
| `samples/globe_region_highlight.ppm` | Amber USA + cyan Kansas region |

```bash
cmake -S src/globe -B build/globe -DCMAKE_CXX_COMPILER=g++
cmake --build build/globe
ctest --test-dir build/globe --output-on-failure
./build/globe/gsg_globe_sample src/globe/samples/globe_region_highlight.ppm
./build/globe/gsg_globe_sample src/globe/samples/globe_highlight.ppm
./build/globe/gsg_globe_sample src/globe/samples/globe_adm1.ppm
./build/globe/gsg_globe_sample src/globe/samples/globe_borders.ppm
```

Requires `data/borders` (geoBoundaries packs) next to the repo root.

## Later

Upload mesh buffers / replace the CPU present path with a DX12 shaded pass.

Out of scope: DirectX 12 shaders, simulation, root CMake edits in this module.
