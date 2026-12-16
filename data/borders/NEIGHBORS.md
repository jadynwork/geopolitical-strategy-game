# Neighbor graph (`neighbors.txt`)

Land-adjacency for ADM0 entities and ADM1 regions, derived from the
full-resolution GSGB packs (no simplification of source rings).

## Touch rule

1. Walk every ring edge and sample points into **square lon/lat cells** of
   **0.001°** (~111 m at the equator).
2. Two entities are land neighbors if they **co-occupy ≥ 2** such cells.

That cell size is the tolerance when gbOpen single-country files do not share
exact vertices (exact `1e-7` matches are rare). It is not a geodesic buffer:
water gaps wider than roughly the cell size do not create an edge
(e.g. Iceland has none; Singapore–Malaysia typically none).

Rebuild with `gsg_borders_build_neighbors` (see `tools/build_neighbors.py`).

## File format (`GSGBNEIGHBORS 1`)

Deterministic text, UTF-8, adjacency lists sorted by id:

```
GSGBNEIGHBORS 1
cell_degrees 0.001
min_shared_cells 2
touch_rule ...
adm0_count N
adm0_undirected_edges E0
adm1_count M
adm1_undirected_edges E1
C USA
N CAN
N MEX
...
R USA 70603926B98555229882405
N CAN 82249235B24619009834807
N USA ...
```

- `C <ISO>` starts an ADM0 node; following `N <ISO>` lines are neighbors.
- `R <ISO> <region_id>` starts an ADM1 node; following `N <ISO> <region_id>`
  lines are neighbors (may cross country borders).
- Country blocks are sorted by ISO; region blocks by `(ISO, region_id)`.
  Neighbor lists are sorted the same way.
