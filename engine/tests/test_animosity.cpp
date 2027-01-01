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
#include "bb/coach_choice.h"
#include "bb/game_simulator.h"
#include "bb/helpers.h"
#include "bb/one_cage.h"
#include "bb/pass_handler.h"
#include "bb/roster.h"

using namespace bb;
using bb::test::placePlayer;

namespace {

// Domácí: 1 = Skaven s Animosity na (5,7) s míčem, 2 = Goblin na `goblinAt`. Hosté nikde (bez zachycení).
GameState animState(Position goblinAt) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    gs.homeTeam.rerolls = 0;
    gs.homeTeam.turnNumber = 1;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Animosity);
    gs.getPlayer(1).race = Race::SKAVEN;
    placePlayer(gs, 2, goblinAt, TeamSide::HOME);
    gs.getPlayer(2).race = Race::GOBLIN;
    gs.ball = BallState::carried({5, 7}, 1);
    return gs;
}

long animCount(int i) {
    long v[3];
    takeAnimosityCounts(v);
    return v[i];
}

}  // namespace

// A1: přihrávka spoluhráči TÉŽE rasy — žádný hod (kostky: přihrávka 4, chycení 5).
TEST(Animosity, A1_PassToSameRaceNoRoll) {
    auto gs = animState({8, 7});
    gs.getPlayer(2).race = Race::SKAVEN;
    FixedDiceRoller dice({4, 5});
    animCount(0);   // vynulovat
    auto r = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_EQ(animCount(0), 0);
}

// A2: jiná rasa, hod 2 — přihrávka proběhne (kostky: Animosity 2, přihrávka 4, chycení 5).
TEST(Animosity, A2_PassToOtherRaceRoll2Proceeds) {
    auto gs = animState({8, 7});
    FixedDiceRoller dice({2, 4, 5});
    std::vector<GameEvent> ev;
    auto r = resolvePass(gs, 1, {8, 7}, dice, &ev);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(dice.remaining(), 0u);
    ASSERT_FALSE(ev.empty());
    EXPECT_EQ(ev[0].type, GameEvent::Type::SKILL_USED);
    EXPECT_EQ(ev[0].roll, static_cast<int>(SkillName::Animosity));
    EXPECT_TRUE(ev[0].success);
}

// A3: jiná rasa, hod 1, AI — míč zůstane házeči, turnover není, přihrávka týmu spotřebovaná, další kostka se nehází.
TEST(Animosity, A3_PassRoll1BallStaysNoTurnover) {
    auto gs = animState({8, 7});
    long dummy[3];
    takeAnimosityCounts(dummy);
    FixedDiceRoller dice({1});
    auto r = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 1);
    EXPECT_TRUE(gs.homeTeam.passUsedThisTurn);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    long v[3];
    takeAnimosityCounts(v);
    EXPECT_EQ(v[0], 1);
    EXPECT_EQ(v[1], 1);
    EXPECT_EQ(v[2], 0);
}

// A4: předávka jiné rase, hod 1 — míč zůstane, turnover není, předávka týmu spotřebovaná (ř. 360-362: akce deklarovaná).
TEST(Animosity, A4_HandOffRoll1BallStays) {
    auto gs = animState({6, 7});
    FixedDiceRoller dice({1});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 1);
    EXPECT_TRUE(gs.homeTeam.handOffUsedThisTurn);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
}

// A5: předávka hvězdě — „never hate Star Players“: bez hodu (kostka: chycení 5).
TEST(Animosity, A5_HandOffToStarNoRoll) {
    auto gs = animState({6, 7});
    gs.getPlayer(2).race = Race::STAR;
    FixedDiceRoller dice({5});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(dice.remaining(), 0u);
}

// A6: házeč BEZ Animosity dává jiné rase — bez hodu (kostka: chycení 5).
TEST(Animosity, A6_GiverWithoutSkillNoRoll) {
    auto gs = animState({6, 7});
    gs.getPlayer(1).skills = SkillSet{};
    FixedDiceRoller dice({5});
    resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(dice.remaining(), 0u);
}

// A7: hod 1, kouč přesměruje přihrávku na Skavena 3 na (7,9) — nový cíl bez dalšího hodu Animosity
// (kostky: Animosity 1, přihrávka 4, chycení 5).
TEST(Animosity, A7_CoachRedirectsPass) {
    auto gs = animState({8, 7});
    placePlayer(gs, 3, {7, 9}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    {
        FixedDiceRoller dice({1, 4, 5});
        auto copy = gs;
        CoachChoiceScope scope(TeamSide::HOME, {});
        try {
            resolvePass(copy, 1, {8, 7}, dice, nullptr);
            FAIL() << "čekala se otázka ANIMOSITY_TARGET";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::ANIMOSITY_TARGET);
            EXPECT_EQ(q.playerId, 1);
            EXPECT_EQ(q.otherId, 2);
            EXPECT_EQ(q.roll, 1);
            ASSERT_EQ(q.squares.size(), 1u);
            EXPECT_EQ(q.squares[0], (Position{7, 9}));
        }
    }
    long dummy[3];
    takeAnimosityCounts(dummy);
    FixedDiceRoller dice({1, 4, 5});
    CoachChoiceScope scope(TeamSide::HOME, {1});
    auto r = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 3);
    EXPECT_EQ(dice.remaining(), 0u);
    long v[3];
    takeAnimosityCounts(v);
    EXPECT_EQ(v[2], 1);
}

// A8: hod 1, kouč odmítne přesměrovat (odpověď 0) — míč zůstane.
TEST(Animosity, A8_CoachDeclinesRedirect) {
    auto gs = animState({8, 7});
    placePlayer(gs, 3, {7, 9}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    FixedDiceRoller dice({1});
    CoachChoiceScope scope(TeamSide::HOME, {0});
    auto r = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 1);
}

// A9: hod 1, kouč přesměruje PŘEDÁVKU na sousedního Skavena 3 (kostky: Animosity 1, chycení 5). Skaven 4 na (8,7)
// není vedle ⇒ v nabídce není („no more movement is allowed“).
TEST(Animosity, A9_CoachRedirectsHandOffOnlyAdjacent) {
    auto gs = animState({6, 7});
    placePlayer(gs, 3, {5, 8}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    placePlayer(gs, 4, {8, 7}, TeamSide::HOME);
    gs.getPlayer(4).race = Race::SKAVEN;
    EXPECT_EQ(animosityTargets(gs, gs.getPlayer(1), true), (std::vector<int>{3}));
    EXPECT_EQ(animosityTargets(gs, gs.getPlayer(1), false), (std::vector<int>{3, 4}));
    FixedDiceRoller dice({1, 5});
    CoachChoiceScope scope(TeamSide::HOME, {1});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 3);
    EXPECT_EQ(dice.remaining(), 0u);
}

// A10: hod 1, kouč, ale spoluhráč téže rasy není — bez otázky, míč zůstane.
TEST(Animosity, A10_NoSameRaceMateNoQuestion) {
    auto gs = animState({8, 7});
    FixedDiceRoller dice({1});
    CoachChoiceScope scope(TeamSide::HOME, {});   // otázka by vyhodila CoachChoicePending
    auto r = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 1);
}

// A11: přihrávka na prázdné pole — není „to a team-mate“, bez hodu (kostky: přihrávka 4; míč dopadne a odrazí se D8 3).
TEST(Animosity, A11_PassToEmptySquareNoRoll) {
    auto gs = animState({12, 2});
    long dummy[3];
    takeAnimosityCounts(dummy);
    FixedDiceRoller dice({4, 3});
    resolvePass(gs, 1, {8, 7}, dice, nullptr);
    long v[3];
    takeAnimosityCounts(v);
    EXPECT_EQ(v[0], 0);
}

// F2: kandidáti jen STOJÍCÍ — ležící (3) a omráčený (5) Skaven v nabídce předávky ani přihrávky není (volba ležícího
// by znamenala nechycený míč = turnover); stojící Skaven 4 je.
TEST(Animosity, A12_CandidatesOnlyStanding) {
    auto gs = animState({6, 7});
    placePlayer(gs, 3, {5, 8}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    gs.getPlayer(3).state = PlayerState::PRONE;
    placePlayer(gs, 4, {4, 7}, TeamSide::HOME);
    gs.getPlayer(4).race = Race::SKAVEN;
    placePlayer(gs, 5, {5, 6}, TeamSide::HOME);
    gs.getPlayer(5).race = Race::SKAVEN;
    gs.getPlayer(5).state = PlayerState::STUNNED;
    EXPECT_EQ(animosityTargets(gs, gs.getPlayer(1), true), (std::vector<int>{4}));
    EXPECT_EQ(animosityTargets(gs, gs.getPlayer(1), false), (std::vector<int>{4}));
}

// F2: jediný spoluhráč téže rasy leží — bez otázky (CoachChoiceScope by ji vyhodil), míč zůstane, turnover není.
TEST(Animosity, A13_OnlyProneMateNoQuestion) {
    auto gs = animState({6, 7});
    placePlayer(gs, 3, {5, 8}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    gs.getPlayer(3).state = PlayerState::PRONE;
    FixedDiceRoller dice({1});
    CoachChoiceScope scope(TeamSide::HOME, {});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 1);
}

// F4/C6: kandidáti přihrávky jen v dosahu pravítka — Skaven 5 na (20,7) je 15 polí daleko, v nabídce není.
TEST(Animosity, A14_PassCandidatesOnlyLegalTarget) {
    auto gs = animState({8, 7});
    placePlayer(gs, 3, {7, 9}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    placePlayer(gs, 5, {20, 7}, TeamSide::HOME);
    gs.getPlayer(5).race = Race::SKAVEN;
    EXPECT_EQ(animosityTargets(gs, gs.getPlayer(1), false), (std::vector<int>{3}));
}

// F4/C9: přihrávka SOUPEŘI (hosté 2 na (8,7), jiné rasy) — není „team-mate“, žádný hod Animosity.
TEST(Animosity, A15_PassToOpponentNoRoll) {
    auto gs = animState({12, 2});
    placePlayer(gs, 12, {8, 7}, TeamSide::AWAY);
    gs.getPlayer(12).race = Race::GOBLIN;
    long dummy[3];
    takeAnimosityCounts(dummy);
    FixedDiceRoller dice({4, 5, 5, 5});
    resolvePass(gs, 1, {8, 7}, dice, nullptr);
    long v[3];
    takeAnimosityCounts(v);
    EXPECT_EQ(v[0], 0);
}

// F4/C11: dva kandidáti (3 na (7,9), 4 na (6,9)), kouč zvolí DRUHÉHO — míč dostane 4 (kostky: 1, přihrávka 4, chycení 5).
TEST(Animosity, A16_CoachPicksSecondCandidate) {
    auto gs = animState({8, 7});
    placePlayer(gs, 3, {7, 9}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    placePlayer(gs, 4, {6, 9}, TeamSide::HOME);
    gs.getPlayer(4).race = Race::SKAVEN;
    FixedDiceRoller dice({1, 4, 5});
    CoachChoiceScope scope(TeamSide::HOME, {2});
    auto r = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 4);
    EXPECT_EQ(dice.remaining(), 0u);
}

// F-N1/S25: házeč s Hail Mary Pass, hod 1, kouč přesměruje na Skavena 3 na (20,7) mimo pravítko — legalita se po
// přesměrování přepočte (Hail Mary: vždy nepřesná, míč u Skavena 3 nezůstane). Bez přepočtu by šla přihrávka pásmem
// původního cíle a přesná by ho zasáhla (kostky: 1, pak samé 4).
TEST(Animosity, A17_RedirectRecomputesLegalityHailMary) {
    auto gs = animState({8, 7});
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 3, {20, 7}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    FixedDiceRoller dice({1, 4, 4, 4, 4, 4, 4, 4, 4});
    CoachChoiceScope scope(TeamSide::HOME, {1});
    resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_NE(gs.ball.carrierId, 3);
}

// F4/C7: rasy pozic podsvětí — Goblin, 3x Skaven (vč. Throwera, index 2), Troll.
TEST(Animosity, RosterUnderworldPositionRaces) {
    const TeamRoster& r = getUnderworldRoster();
    const Race expected[] = {Race::GOBLIN, Race::SKAVEN, Race::SKAVEN, Race::SKAVEN, Race::TROLL};
    ASSERT_EQ(r.positionalCount, 5);
    for (int i = 0; i < 5; ++i) EXPECT_EQ(r.positionals[i].race, expected[i]) << "pozice " << i;
}

// Odhad AI: 5/6 jen s hodem, jinak přesně 1.0 (soupisky bez Animosity beze změny rozhodnutí).
TEST(Animosity, GiveChanceForAi) {
    auto gs = animState({6, 7});
    const Player& sk = gs.getPlayer(1);
    Player gob = gs.getPlayer(2);
    EXPECT_DOUBLE_EQ(animosityGiveChance(sk, gob), 5.0 / 6.0);
    gob.race = Race::SKAVEN;
    EXPECT_EQ(animosityGiveChance(sk, gob), 1.0);
    gob.race = Race::STAR;
    EXPECT_EQ(animosityGiveChance(sk, gob), 1.0);
    EXPECT_EQ(animosityGiveChance(gs.getPlayer(2), sk), 1.0) << "goblin bez Animosity";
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
                if (a.id != b.id && animosityRollNeeded(a, b)) ++otherRace;
            });
        });
        EXPECT_GT(withSkill, 0) << roster->name;
        EXPECT_GT(otherRace, 0) << roster->name;
    }
}

// Odhad makro AI na chokepointu předávky do zóny (`handOffTdChance`, one_cage.cpp): stejně postavení příjemci, Goblin
// a Skaven — u Goblina přesně 5/6 šance Skavena (Animosity), u Skavena beze změny.
TEST(Animosity, MacroHandOffTdChanceCountsAnimosity) {
    auto gs = animState({21, 7});
    placePlayer(gs, 3, {21, 9}, TeamSide::HOME);
    gs.getPlayer(3).race = Race::SKAVEN;
    gs.getPlayer(1).position = {20, 8};
    gs.ball = BallState::carried({20, 8}, 1);
    const double gob = handOffTdChance(gs, gs.getPlayer(1), gs.getPlayer(2), nullptr, nullptr);
    const double sk = handOffTdChance(gs, gs.getPlayer(1), gs.getPlayer(3), nullptr, nullptr);
    ASSERT_GT(sk, 0.0);
    EXPECT_NEAR(gob, sk * 5.0 / 6.0, 1e-12);
}

// P427a (31.12.2026): hod Animosity je „any dice roll“ ve vlastním tahu (ř. 929-932) ⇒ Pro (ř. 8381-8386) nebo týmový
// přehoz (Loner 4+, ř. 8287-8290). Tytéž vektory R1-R5 jako PHP AnimosityTest. Ostatní testy mají rerolls = 0.

// R1: AI, hod 1, týmový přehoz 4 ⇒ přihrávka proběhne původnímu příjemci, přehoz spotřebovaný (kostky 1, 4, 4, 5).
TEST(Animosity, R1_AiTeamRerollProceeds) {
    auto gs = animState({8, 7});
    gs.homeTeam.rerolls = 1;
    FixedDiceRoller dice({1, 4, 4, 5});
    auto r = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_FALSE(canUseTeamReroll(gs, TeamSide::HOME));
}

// R2: AI s Pro: Pro 4, přehoz 3 ⇒ předávka proběhne, týmový přehoz zůstane (kostky 1, 4, 3, 5).
TEST(Animosity, R2_AiProProceeds) {
    auto gs = animState({6, 7});
    gs.homeTeam.rerolls = 1;
    gs.getPlayer(1).skills.add(SkillName::Pro);
    FixedDiceRoller dice({1, 4, 3, 5});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_TRUE(canUseTeamReroll(gs, TeamSide::HOME));
    EXPECT_TRUE(gs.getPlayer(1).proUsedThisTurn);
}

// R3: přehoz znovu 1 ⇒ míč zůstane, přehoz pryč, turnover není (kostky 1, 1).
TEST(Animosity, R3_RerollAgainOneBallStays) {
    auto gs = animState({6, 7});
    gs.homeTeam.rerolls = 1;
    FixedDiceRoller dice({1, 1});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 1);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_FALSE(canUseTeamReroll(gs, TeamSide::HOME));
}

// R4: Loner 3 ⇒ přehoz propadne a je spotřebovaný, výsledek 1 platí (kostky 1, 3).
TEST(Animosity, R4_LonerRerollLost) {
    auto gs = animState({6, 7});
    gs.homeTeam.rerolls = 1;
    gs.getPlayer(1).skills.add(SkillName::Loner);
    FixedDiceRoller dice({1, 3});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 1);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_FALSE(canUseTeamReroll(gs, TeamSide::HOME));
}

// R5: kouč-člověk dostane otázku na přehoz a vezme týmový; přehoz 2 ⇒ předávka proběhne (kostky 1, 2, 5).
TEST(Animosity, R5_CoachTakesTeamReroll) {
    auto gs = animState({6, 7});
    gs.homeTeam.rerolls = 1;
    FixedDiceRoller dice({1, 2, 5});
    CoachChoiceScope scope(TeamSide::HOME, {CoachAnswer::TEAM});
    auto r = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(dice.remaining(), 0u);
}
