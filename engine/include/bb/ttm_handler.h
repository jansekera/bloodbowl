#pragma once

#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include <vector>

namespace bb {

ActionResult resolveThrowTeamMate(GameState& state, int throwerId, int projectileId,
                                  Position target, DiceRollerBase& dice,
                                  std::vector<GameEvent>* events);

// P418b1: jeden rozptyl hozeného z `from` kostkou `die` (bez Swoop D8 podle `scatterDirection`; se Swoop D6 šablony
//   vhazování natočené k `aim` — natočení volí engine, viz .cpp). Jedno místo pro resolver i odhad řetězu E
//   (`ttm_chain.cpp`), aby se rozptyl nerozešel. `ttmScatterDieSides` = 8 bez Swoop, 6 se Swoop.
Position ttmScatterStep(const Player& projectile, Position from, Position aim, int die);
int ttmScatterDieSides(const Player& projectile);

} // namespace bb
