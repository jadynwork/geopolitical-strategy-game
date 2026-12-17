# GSGB compact border format

Little-endian. C++20 loader: `gsg::borders::load_manifest` / `load_pack`.

## Manifest (`manifest.gsgbm`)

Text, one record per line:

```
GSGBMANIFEST 1
snapshot <hex>
coord_scale 10000000
countries <N>
regions <N>
packs <N>
pack packs/borders_000.gsgb
...
```

An optional `override packs/<name>.gsgb` line names a pack whose records replace
the ADM1 regions of each ISO they list, after all `pack` files are read. Override
records carry no ADM0 rings. `regions` is the total after the override.

Pack paths are relative to the manifest directory. The same ISO may appear in
more than one pack (large countries are split); the loader merges by ISO.

## Pack (`*.gsgb`)

```
char magic[4] = "GSGB"
uint16 version = 1
uint16 flags   = 1   // bit0 = DELTA_E7
uint32 country_record_count
uint32 region_count_in_pack
uint32 string_table_bytes
u8     string_table[string_table_bytes]
CountryRecord records[country_record_count]
```

### String table entry

```
uint16 byte_length
u8 utf8[byte_length]
```

Offsets stored in records are byte offsets into the string table.

### CountryRecord

```
char iso[3]              // ASCII ISO-3166-1 alpha-3, no NUL
uint32 name_offset
uint32 adm0_ring_count
uint32 adm1_region_count
Ring adm0_rings[adm0_ring_count]
Region regions[adm1_region_count]
```

`adm0_ring_count` may be zero when a record only continues ADM1 data for an ISO
already started in an earlier pack.

### Region

```
uint32 id_offset         // typically geoBoundaries shapeID
uint32 name_offset
uint32 ring_count
Ring rings[ring_count]
```

### Ring (DELTA_E7)

```
uint32 point_count       // >= 2
int32  lon0_e7           // degrees * 1e7
int32  lat0_e7
// for each subsequent point:
uvarint zigzag(delta_lon_e7)
uvarint zigzag(delta_lat_e7)
```

`uvarint` is unsigned LEB128. Zigzag is the protobuf-style mapping of signed
integers to unsigned.

Ring orientation matters to the loader (`src/borders/src/lookup.cpp`). A ring with
non-negative shoelace area starts a new part (an outer ring, counter-clockwise in
lon/lat). A ring with negative area that follows a part is a hole of that part. A
hole must come after its outer ring and must be clockwise. `build_ne_adm1_overrides.py`
normalizes its input to this order, because Natural Earth writes the opposite.
