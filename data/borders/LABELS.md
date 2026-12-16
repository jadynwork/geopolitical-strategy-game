# Label points (`labels.txt`)

One latitude/longitude per ADM0 entity and ADM1 region for placing names.

## Method

`largest_polygon_scanline_midpoint`:

1. Group rings into polygon parts using GeoJSON winding (CCW exterior, CW holes).
2. Select the **largest** part by absolute exterior signed area.
3. Unwrap longitudes if the ring crosses the antimeridian.
4. Run **64** horizontal scanlines across the part’s latitude span.
5. On each scanline, take interior segments of the exterior minus holes; keep the
   **midpoint of the longest** interior segment.

That point lies inside the polygon. It is **not** a raw polygon centroid (which
can fall outside concave shapes, into holes, or into ocean for multipolygons).

## File format (`GSGBLABELS 1`)

Deterministic UTF-8 text, sorted ids:

```
GSGBLABELS 1
method largest_polygon_scanline_midpoint
note ...
adm0_count 233
adm1_count 3243
C USA 40.7197328354 -98.5816471909
...
R USA 70603926B98555229882405 47.0867717738 -120.6079068357
```

Rebuild with `gsg_borders_build_labels` from `src/borders`.
