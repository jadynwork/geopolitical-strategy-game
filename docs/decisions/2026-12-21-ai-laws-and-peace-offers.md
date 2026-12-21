# AI laws and peace offers

Closes two gaps the inertia plan (`docs/INERTIA_ARCHITECTURE.md` 2.6 and 2.8)
left open: D-028 deferred AI law adoption, and the player's "Offer peace"
always worked while AI countries fought until exhausted.

**AI laws** (`ai_law_to_enact`, `ai_law_to_repeal` in `laws.hpp`; run monthly
by `WorldState::apply_ai_laws`). A need comes first and may spend all political
capital: Conscription in a war (approval 40% or more), a Professional Army in a
war or beside a fast-rising neighbour, Strategic Reserves when 5% of trade is
newly blocked. Without a need, a government saves for the law its personality
favours, keeping 2 capital in reserve: Export Promotion (growth), Fiscal Rule
(austerity), Universal Healthcare (populist), Professional Army (militarist).
It repeals Conscription at peace, Strategic Reserves once trade recovers, and
costly laws when its risk premium reaches 5%, but never in a law's first year.
The player's country is left alone, and so is the country a proof scenario
scripts (`set_scripted_laws`). The five-year baseline still passes.

**Peace offers** (`peace_answer`, `offer_peace` in `forces.hpp`). The other
side accepts when its capital has fallen, its war exhaustion is 30%, it holds
its war goal, or the war is three years old. An aggressor otherwise wants its
goal. A country the player attacked fights on for 90 days, then accepts unless
its army is twice the player's. `declare_war` records the day a player's war
began, as a war goal with no regions, so no save change is needed.

**Revert:** drop the `apply_ai_laws` call in `apply_ai_governments`; make
`offer_peace` call `set_war(from, to, false)`.
