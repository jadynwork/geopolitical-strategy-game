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

## Sample image

`samples/globe_wireframe.ppm` — 16×24 segment sphere wireframe (320×240).

```bash
cmake -S src/globe -B build/globe -DCMAKE_CXX_COMPILER=g++
cmake --build build/globe
ctest --test-dir build/globe --output-on-failure
./build/globe/gsg_globe_sample src/globe/samples/globe_wireframe.ppm
```

## Later

Upload mesh buffers / replace wireframe with a DX12 shaded pass; drape
borders only after a licensed dataset is chosen. Not done here.

Out of scope: DirectX 12, input, Natural Earth, economy, battles, root CMake.
