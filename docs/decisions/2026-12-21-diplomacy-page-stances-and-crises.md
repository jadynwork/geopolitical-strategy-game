# Diplomacy page: stance reasons, crises and war goals (P3d)

Phase P3d of `docs/INERTIA_ARCHITECTURE.md` (section 3). UI only; no sim or
save change. The coordinator folds this into `DECISIONS.md` (as D-032).

Three lines join the Diplomacy card under the target and its status:

- **Their stance** toward the player, in words (aligning, warming, neutral,
  wary, hostile at ±0.05 and ±0.3) with the reason from the AI's assessment
  (trade, security, trust, threat, rising power). The reason is recomputed with
  `assess_pair` and cached for the pair and the day, since it walks the region
  map.
- **Crisis**: a crisis between the target and the player first, else any
  crisis the target is in, as "Ruritania threatens Borduria over a hostile
  border, 42 d left" in the warning colour; "No crisis" otherwise.
- **War**: while at war, whose war goal it is and how many regions, both
  sides' war exhaustion, and the 30% at which AI countries make peace.

The action buttons move down to make room. Deter or negotiate buttons and
settlement offers wait for P4: the existing aid, alliance, sanctions and peace
actions already change the grievance and the war, and the page now says so.
