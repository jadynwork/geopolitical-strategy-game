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
