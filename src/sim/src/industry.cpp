#include "gsg/sim/industry.hpp"

#include <algorithm>

namespace gsg {

SectorArray sector_shares(double agriculture_pct, double industry_pct, double manufacturing_pct,
                          double resource_rents_pct) noexcept {
  SectorArray out{};
  if (!(agriculture_pct >= 0.0) || !(industry_pct >= 0.0) ||
      agriculture_pct + industry_pct > 100.0) {
    return out;
  }
  const double manufacturing =
      manufacturing_pct >= 0.0 ? std::min(manufacturing_pct, industry_pct) : 0.0;
  const double rest = industry_pct - manufacturing;
  const double extraction =
      resource_rents_pct >= 0.0 ? std::min(resource_rents_pct, rest) : 0.0;
  out[static_cast<std::size_t>(Sector::agriculture)] = agriculture_pct;
  out[static_cast<std::size_t>(Sector::extraction)] = extraction;
  out[static_cast<std::size_t>(Sector::manufacturing)] = manufacturing;
  out[static_cast<std::size_t>(Sector::other_industry)] = rest - extraction;
  out[static_cast<std::size_t>(Sector::services)] = 100.0 - agriculture_pct - industry_pct;
  double sum = 0.0;
  for (const double v : out) {
    sum += v;
  }
  if (!(sum > 0.0)) {
    return SectorArray{};
  }
  for (double& v : out) {
    v /= sum;
  }
  return out;
}

double import_penetration(double export_share, double import_share) noexcept {
  if (!(export_share > 0.0) || !(import_share > 0.0)) {
    return -1.0;
  }
  const double use = 1.0 - export_share + import_share;
  if (!(use > 0.0)) {
    return 1.0;
  }
  return std::clamp(import_share / use, 0.0, 1.0);
}

SectorArray supply_losses(double import_penetration, double missing) noexcept {
  using P = IndustryParams;
  SectorArray loss{};
  if (!(import_penetration > 0.0) || !(missing > 0.0)) {
    return loss;
  }
  const double p = std::clamp(import_penetration, 0.0, 1.0);
  const double gone = std::clamp(missing, 0.0, 1.0);
  SectorArray direct{};
  for (std::size_t j = 0; j < k_sector_count; ++j) {
    direct[j] = P::k_intermediate_share[j] * p * gone;
    loss[j] = direct[j];
  }
  for (int round = 0; round < P::k_propagation_rounds; ++round) {
    SectorArray next{};
    for (std::size_t j = 0; j < k_sector_count; ++j) {
      double downstream = 0.0;
      for (std::size_t i = 0; i < k_sector_count; ++i) {
        downstream += P::k_input_mix[i][j] * loss[i];
      }
      next[j] = std::min(1.0, direct[j] + P::k_intermediate_share[j] * (1.0 - p) * downstream);
    }
    loss = next;
  }
  return loss;
}

double supply_factor(const SectorArray& shares, const SectorArray& losses) noexcept {
  double lost = 0.0;
  for (std::size_t j = 0; j < k_sector_count; ++j) {
    lost += shares[j] * std::clamp(losses[j], 0.0, 1.0);
  }
  return std::max(0.0, 1.0 - lost);
}

double adapt(double adapted, double shock, double dt_years) noexcept {
  const double step = std::clamp(IndustryParams::k_adaptation_rate * dt_years, 0.0, 1.0);
  return adapted + step * (shock - adapted);
}

} // namespace gsg
