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

## Lat/lon polylines

`draw_lat_lon_polyline` projects a sequence of lat/lon vertices, hides the far
hemisphere, and **splits** segments that cross the silhouette horizon.

## ADM0 border overlay

`border_overlay.hpp` draws full-resolution country outlines from
`gsg::borders` (via lat/lon rings — no simplification):

1. `build_border_geometry` — lat/lon → sphere `Vec3` once (~19.5M ADM0 verts).
2. `ensure_border_overlay` / `project_border_overlay` — horizon-clipped
   projection into a transparent overlay image.
3. `blit_border_overlay` — copy opaque strokes onto the shaded framebuffer.

**Measured** (Linux Release, 1280×720, full ADM0, 4 threads): naïve
`draw_lat_lon_polyline` per ring ≈ **1400 ms**; world-point cache + parallel
project ≈ **290–350 ms**. Overlay blit of a cached frame ≈ **0.25 ms**. The
DX12 blank window therefore caches the projected overlay and rebuilds only
when the camera or size changes; mid-drag skips the rebuild so orbit stays
responsive, then refreshes borders on release.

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

```bash
cmake -S src/globe -B build/globe -DCMAKE_CXX_COMPILER=g++
cmake --build build/globe
ctest --test-dir build/globe --output-on-failure
./build/globe/gsg_globe_sample src/globe/samples/globe_borders.ppm
```

Requires `data/borders` (geoBoundaries packs) next to the repo root.

## Later

Upload mesh buffers / replace the CPU present path with a DX12 shaded pass.

Out of scope: DirectX 12 shaders, simulation, root CMake edits in this module.
