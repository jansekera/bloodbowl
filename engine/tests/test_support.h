#pragma once
// P344 (6.12.2026): sdílený pomocník testů — dřív 14 kopií `placePlayer` v jednotlivých test_*.cpp.
//   Strana hráče se bere z id (GameState ji určuje sám); `side` jen kontroluje, že test chtěl téhož hráče (R10 6.12.).
//   Varianty s jiným podpisem (test_coach_choice, test_diving_catch, test_hail_mary_ai, test_bomb_ttm_macros,
//   test_p310_piling_on) zůstávají ve svých souborech: jiné parametry, sloučení by změnilo význam volání.
#include <cstdint>
#include <gtest/gtest.h>
#include "bb/game_state.h"

namespace bb::test {

inline void placePlayer(GameState& gs, int id, Position pos, TeamSide side,
                        int ma = 6, int st = 3, int ag = 3, int av = 8) {
    Player& p = gs.getPlayer(id);
    EXPECT_EQ(p.teamSide, side) << "placePlayer: id " << id << " patří druhé straně (strana se bere z id, R10 6.12.)";
    p.state = PlayerState::STANDING;
    p.position = pos;
    p.stats = {static_cast<int8_t>(ma), static_cast<int8_t>(st),
               static_cast<int8_t>(ag), static_cast<int8_t>(av)};
    p.movementRemaining = static_cast<int8_t>(ma);
    p.cost = 50;   // P351: hodnota linemana (v zápase ji nastaví buildTeam ze soupisky)
}

}  // namespace bb::test
