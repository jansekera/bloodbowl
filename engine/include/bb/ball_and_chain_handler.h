#pragma once

#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include <vector>

namespace bb {

// Směry šablony B&C v pořadí odpovědí BNC_ORIENTATION (1..4): +x, −x, +y, −y. P385 A4.
extern const Position kBallAndChainDirections[4];

ActionResult resolveBallAndChain(GameState& state, int playerId,
                                 DiceRollerBase& dice, std::vector<GameEvent>* events);

} // namespace bb
