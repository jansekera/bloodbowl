#pragma once

#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include <vector>

namespace bb {

ActionResult resolveMoveStep(GameState& state, int playerId, Position to,
                             DiceRollerBase& dice, std::vector<GameEvent>* events);

// P363 (12.12.2026): volný krok mimo akci (Pass Block, ř. 8338-8360) — bez pohybu a GFI, úhyb ze zón jako běžný krok
// (Tentacles, hod, Dodge, týmový přehoz jen tým na tahu — attemptRoll, pád = srážen na poli úhybu + brnění,
// Shadowing). Výsledek: FREE_STEP_OK, FREE_STEP_HELD (Tentacles — stojí), FREE_STEP_FELL.
enum FreeStepResult { FREE_STEP_OK, FREE_STEP_HELD, FREE_STEP_FELL };
FreeStepResult resolveFreeStep(GameState& state, int playerId, Position to, DiceRollerBase& dice,
                               std::vector<GameEvent>* events);
ActionResult resolveLeap(GameState& state, int playerId, Position to,
                         DiceRollerBase& dice, std::vector<GameEvent>* events);
// Q3 (30.08.2026): kolik vstání se v hledání skutečně provedlo, a kolik
// z toho vedle STOJÍCÍHO soupeře -- tedy v drahé větvi.
long takeStoodUpInSearch();
long takeStoodUpNextToEnemyInSearch();

ActionResult resolveStandUp(GameState& state, int playerId, DiceRollerBase& dice,
                            std::vector<GameEvent>* events);


// ⭐ Q3 (03.09.): proc pohyb skoncil turnoverem — vsechny tri priciny
//   z resolveMoveStep. [0] DODGE [1] GFI [2] PICKUP.
//   Jejich soucet MUSI sedet na celkovy pocet turnoveru pohybu.
void takeMoveTurnoverCause(long* out3);
void addBackMoveTurnoverCause(const long* in3);

} // namespace bb
