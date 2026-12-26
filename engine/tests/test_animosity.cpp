// Animosity (rules_bb2016.txt ř. 7796-7811; uživatel 25.12.2026 „přidej animosity všude“):
// „If this player at the end of his Hand-off or Pass Action attempts to hand-off or pass the ball to a team-mate that is
// not the same race as the Animosity player, roll a D6. On a 2+, the pass/hand-off is carried out as normal. On a 1, the
// player refuses to try to give the ball to any team-mate except one of his own race. The coach may choose to change the
// target of the pass/hand-off to another team-mate of the same race as the Animosity player, however no more movement is
// allowed for the Animosity player, so the current Action may be lost for the turn.“
// FAQ ř. 9285-9290: „Players with Animosity never hate Star Players, regardless of their race.“
// Vektory A1-A11 jsou tytéž jako v PHP tests/Engine/AnimosityTest.php (tabulka v předávce úkolu).
#include <gtest/gtest.h>
#include "test_support.h"
#include "bb/game_simulator.h"
#include "bb/roster.h"

using namespace bb;

// F4/C7: rasy pozic podsvětí — Goblin, 3x Skaven (vč. Throwera, index 2), Troll.
TEST(Animosity, RosterUnderworldPositionRaces) {
    const TeamRoster& r = getUnderworldRoster();
    const Race expected[] = {Race::GOBLIN, Race::SKAVEN, Race::SKAVEN, Race::SKAVEN, Race::TROLL};
    ASSERT_EQ(r.positionalCount, 5);
    for (int i = 0; i < 5; ++i) EXPECT_EQ(r.positionals[i].race, expected[i]) << "pozice " << i;
}

// Rasa ze soupisky (ř. 9137-9146, 9175-9189): podsvětí — skaveni s Animosity, goblini a troll jiné rasy; Chaos Pact —
// každý renegát s Animosity jiné rasy než marauder.
TEST(Animosity, RosterRacesReachPlayers) {
    for (const TeamRoster* roster : {&getUnderworldRoster(), &getChaosPactRoster()}) {
        GameState s;
        setupHalf(s, *roster, *roster);
        int withSkill = 0, otherRace = 0;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            EXPECT_NE(p.race, Race::NONE) << roster->name << " hráč " << p.id;
            if (p.hasSkill(SkillName::Animosity)) ++withSkill;
        });
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& a) {
            if (!a.hasSkill(SkillName::Animosity)) return;
            s.forEachOnPitch(TeamSide::HOME, [&](const Player& b) {
                if (a.id != b.id && b.race != Race::STAR && b.race != a.race) ++otherRace;
            });
        });
        EXPECT_GT(withSkill, 0) << roster->name;
        EXPECT_GT(otherRace, 0) << roster->name;
    }
}

