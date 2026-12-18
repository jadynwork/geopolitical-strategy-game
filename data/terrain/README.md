# Terrain data (`data/terrain`)

Textures for the 3D world map: a whole-globe layer and high-detail
"theater" packs where the map zooms down to sector level.

| Path | Contents |
| --- | --- |
| `world/color.dds` | BC1, 8192x4096 equirectangular land colour (with mips) |
| `world/terrain.dds` | BC5, 4096x2048: R = elevation code, G = water fraction |
| `world/world.json` | Sizes, encodings, sources |
| `theaters/theaters.txt` | Index the game reads: `id\|name\|lat\|lon\|west\|south\|east\|north` |
| `theaters/<id>/color.dds` | BC1 Sentinel-2 true colour, 4096x4096 (~12 m/px), mips |
| `theaters/<id>/height.dds` | R16 metres + 32768, 1024x1024 |
| `theaters/<id>/theater.json` | Bounds, scenes used, attribution |

Elevation code (world): `h >= 0 -> 128 + 127*sqrt(h/8850)`,
`h < 0 -> 127 - 127*sqrt(-h/11000)` (see `gsg::terrain::decode_elevation`).

## Rebuilding

Tools need Python 3 with numpy, pillow, rasterio, scipy, shapely, pyproj and
mgrs (tool side only; the game reads the output with its own loader in
`src/terrain`). Downloads are cached in `tools/.cache/` (not committed).

```bash
python3 -I data/terrain/tools/build_world.py
python3 -I data/terrain/tools/build_theater.py --id gao --name "Gao, Mali" \
    --lat 16.27 --lon -0.04 --size-km 48
```

Adding a theater: run `build_theater.py` with a new id and centre. It picks
one clear Sentinel-2 date for the whole window (no seams), fills gaps from the
nearest clear dates, and appends the theater to `theaters/theaters.txt`.
Sectors (`A-1` ... `E-4`) are generated in code from the theater bounds
(`gsg::terrain::make_sectors`).

See `ATTRIBUTION.md` for sources and licences.

## Sector maps for any region

Only a few places have a real imagery pack in `theaters/`. Everywhere else the
game builds the sector map at run time (`src/terrain/src/synth.cpp`): the world
is cut into fixed cells (plates about 32 km across, packs 3x that), and the
cell under the camera is synthesized on a worker thread from the world colour
and elevation, the Natural Earth features in `world/features.bin` (rivers,
roads, lakes, urban areas, airports, towns) and procedural ground detail
(dunes, gravel plains, strip fields, forest canopy, ridged mountains, street
grids, runways). Sector subtitles ("Airport", a town name, "River Crossing",
"Ridge Line", ...) come from the same features, for real packs too.

Rebuild `world/features.bin`:

    pip install pyshp
    python data/terrain/tools/build_features.py --src <folder with the ne_10m_* shapefiles>

Preview a synthesized cell without the game (writes PPM images):

    cmake -S src/terrain -B build/terrain && cmake --build build/terrain
    build/terrain/gsg_terrain_synth_preview data/terrain 31.6 65.7 /tmp/kandahar
