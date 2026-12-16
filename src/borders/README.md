# Borders (`gsg::borders`)

C++20 loader for compact geoBoundaries gbOpen country/region packs stored under
`data/borders/`. Standard library only.

## Standalone build and test (Linux)

```bash
cmake -S src/borders -B build/borders \
  -DCMAKE_BUILD_TYPE=Release \
  -DGSG_BORDERS_DATA_DIR=$PWD/data/borders
cmake --build build/borders --parallel
ctest --test-dir build/borders --output-on-failure
```

## Data

See `data/borders/README.md` and `data/borders/ATTRIBUTION.md`.
Rebuild packs with `data/borders/tools/download_and_convert.py`.
