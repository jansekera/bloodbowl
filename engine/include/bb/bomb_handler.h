#pragma once

#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include <vector>

namespace bb {

// P264: strop řetězu chycení / zachycení: hod dál s pořadím hop > kMaxBombHops (první hod 0) bomba nepoletí a vybuchne
// v ruce držitele. Pravidla strop nemají; ping-pong mezi chytači s Catch ho ale dosáhne. Sdílí ho odhad
// (bomb_model.cpp BombModel) a PHP (BombThrowHandler::MAX_PRESKOKU).
inline constexpr int kMaxBombHops = 8;

ActionResult resolveBombThrow(GameState& state, int throwerId, Position target,
                              DiceRollerBase& dice, std::vector<GameEvent>* events);

} // namespace bb
