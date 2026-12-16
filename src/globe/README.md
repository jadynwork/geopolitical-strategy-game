# Globe geometry (CPU)

UV sphere mesh + orbit camera + CPU wireframe preview. No country borders or
map data. Matrix math is hand-written (no GLM).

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

## Lat/lon polylines (border-ready)

`draw_lat_lon_polyline` projects a sequence of lat/lon vertices, hides the far
hemisphere, and **splits** segments that cross the silhouette horizon instead of
drawing through the globe. Use this for imported border arcs later; the bundled
`sample_test_polyline()` is a hand-written placeholder only.

## Orbit controls (no window wiring)

`apply_orbit_controls(camera, input)` takes plain `dx` / `dy` / `wheel_delta` /
`primary_down`. Drag right increases yaw; drag down decreases pitch (clamped).
Positive wheel zooms in (distance clamped to `[min_distance, max_distance]`).

## Shaded fill

`draw_shaded_globe` ray-marches each pixel, applies Lambert lighting from a
fixed directional light, and darkens the limb. Wireframe (`clear_background =
false`) and `draw_lat_lon_polyline` can draw on top.

## Sample images

| File | Contents |
|------|----------|
| `samples/globe_wireframe.ppm` | UV sphere wireframe |
| `samples/globe_polylines.ppm` | Wireframe + yellow test lat/lon polyline |
| `samples/globe_shaded.ppm` | Shaded globe + faint wireframe + test polyline |

```bash
cmake -S src/globe -B build/globe -DCMAKE_CXX_COMPILER=g++
cmake --build build/globe
ctest --test-dir build/globe --output-on-failure
./build/globe/gsg_globe_sample src/globe/samples/globe_shaded.ppm
```

## Later

Upload mesh buffers / replace wireframe with a DX12 shaded pass; drape
borders only after a licensed dataset is chosen. Not done here.

Out of scope: DirectX 12, input, Natural Earth, economy, battles, root CMake.
