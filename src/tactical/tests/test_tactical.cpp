#include "gsg/tactical/battle.hpp"
#include "gsg/tactical/engagement.hpp"

#include <cstdio>
#include <cstdlib>

using namespace gsg::tactical;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    if (!(cond)) {                                                      \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                   #cond);                                              \
      ++g_failures;                                                     \
    }                                                                   \
  } while (0)
}  // namespace

int main() {
  const auto setup = make_sample_setup(7);
  Battle b{setup};
  int squad = static_cast<int>(b.player_squad().size());
  std::printf("squad %d units %zu\n", squad, b.units().size());
  for (auto& u : b.units()) std::printf("%d %s %s %d,%d hp%d aim%d\n", u.id, u.name.c_str(), u.group.c_str(), u.pos.x, u.pos.y, u.hp, u.aim);
  auto r = auto_resolve(setup);
  std::printf("outcome %d turns %d att %d/%d def %d/%d veh %d/%d terr %.2f\n", (int)r.outcome, r.turns,
    r.attacker_killed, r.attacker_wounded, r.defender_killed, r.defender_wounded, r.attacker_vehicles_lost, r.defender_vehicles_lost, r.territory_secured01);
  return g_failures == 0 ? 0 : 1;
}
