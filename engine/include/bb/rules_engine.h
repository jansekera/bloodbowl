#pragma once
#include <algorithm>

#include "bb/game_state.h"
#include "bb/helpers.h"
#include "bb/enums.h"
#include "bb/position.h"
#include <vector>

namespace bb {

struct Action {
    ActionType type = ActionType::END_TURN;
    int playerId = -1;
    int targetId = -1;
    Position target{-1, -1};
};

void getAvailableActions(const GameState& state, std::vector<Action>& out);

// Smí hráč, který smí jednat, TEĎ blokovat? Ne z lehu (ř. 674-676) a ne po pohybu, pokud nedeklaroval
// blitz (ř. 675: „you may not move when you take a Block Action“). P196 (15.10.2026): jediné místo pro
// primitivní BLOCK i pro makro BLOCK — nabídka makra hlídala jen `hasActed`, které se nastaví až
// aktivací JINÉHO hráče, takže hráč s rozehraným MOVE dostal BLOCK, který rozbalení nenašlo.
// Blitz smí blokovat jen jednou (ř. 347-350, `blitzBlockThrown`).
// P303: ležící s Jump Up smí ohlásit Block Action (ř. 8199-8203; resolver hází AG +2), ne však v blitzu.
// P305: jediné místo pravidla — nabídka BLOCK (mayBlockNow), nabídka Multiple Block i resolver (proneBlockGate).
inline bool mayBlockFromProne(const Player& p) {
    return p.state == PlayerState::PRONE && p.hasSkill(SkillName::JumpUp) && !p.usedBlitz;
}

// Hod Jump Up na blok z lehu: „Agility roll with a +2 modifier“ (ř. 8200-8201); ořez 1/6 v `agilityRollTarget`.
// P304 bod 2: jedno místo pro resolver (`proneBlockGate`) i odhad AI (`macroDirectRisk`).
inline int jumpUpBlockTarget(const Player& p) {
    return agilityRollTarget(p.stats.agility, 2);
}

inline bool mayBlockNow(const Player& p) {
    return (p.state == PlayerState::STANDING || mayBlockFromProne(p)) && !(p.hasMoved && !p.usedBlitz) &&
           !(p.usedBlitz && p.blitzBlockThrown);
}

} // namespace bb
