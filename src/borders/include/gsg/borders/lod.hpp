#pragma once

#include "gsg/borders/borders.hpp"

#include <string>

namespace gsg::borders {

// LOD levels under a borders data directory:
//   0 — full resolution (`manifest.gsgbm`)
//   1 — ~1/4 vertices (`lod1/manifest.gsgbm`)
//   2 — ~1/16 vertices (`lod2/manifest.gsgbm`)
// Throws std::runtime_error on invalid level or missing manifest.
Dataset load_lod(const std::string& data_dir, int level);

// Visvalingam–Whyatt toward ~1/keep_divisor of vertices.
// Never drops a ring; tiny rings stay intact (min 3 unique vertices + closure).
// Closed rings (first≈last) stay closed. Deterministic.
Ring simplify_ring(const Ring& ring, int keep_divisor);

// In-place: every ADM0/ADM1 ring simplified with the same keep_divisor.
void simplify_dataset(Dataset& dataset, int keep_divisor);

// Write dataset as GSGB v1 packs + manifest under out_dir (creates packs/).
// Packs are bin-packed under max_pack_bytes. Returns number of packs written.
std::size_t write_dataset_packs(const Dataset& dataset,
                                const std::string& out_dir,
                                std::size_t max_pack_bytes = 45ull * 1024 *
                                                            1024);

}  // namespace gsg::borders
