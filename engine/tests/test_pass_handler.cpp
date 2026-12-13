#include <optional>
#include <gtest/gtest.h>
#include "test_support.h"
#include "bb/pass_handler.h"
#include "bb/ball_handler.h"
#include "bb/helpers.h"
#include "bb/rules_engine.h"

using namespace bb;
using bb::test::placePlayer;

static GameState makePassSetup() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    gs.homeTeam.rerolls = 3;
    gs.homeTeam.turnNumber = 1;
    return gs;
}

// ===== PASS TESTS =====

TEST(PassHandler, AccuratePassCaught) {
    auto gs = makePassSetup();
    // Passer at (5,7) AG3, Receiver at (8,7) = dist 3 = Quick Pass
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // Quick Pass: target = 7-3-1(QP) = 3
    // Roll 4 (pass succeeds), Roll 5 (catch: 7-3-1=3, success)
    FixedDiceRoller dice({4, 5});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

// ⚠️ VAKUOZNI TEST NAHRAZEN (24.08.2026). Puvodni `InaccuratePassScatters`
// asertoval `EXPECT_GE(result.turnover + result.success, 0)` -- vzdy pravda --
// a komentar to priznaval: "This test verifies the pass completes without
// crash." Prave pod nim lezela vada F8.

TEST(PassHandler, InaccuratePassScattersThreeTimesByOneSquare) {
    // BB2016 l. 735-737: "Roll for scatter THREE TIMES, ONE AFTER THE OTHER."
    // Do 24.08. se sem recyklovala vykopova sablona (D8 smer x D6 vzdalenost),
    // takze mic letel az 6 poli rovne.
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);   // tri kroky na vychod od cile
    gs.ball = BallState::carried({5, 7}, 1);

    // Quick Pass na (8,7), cil 3. Hod 2 => nepresna (a NENI fumble: 2+1 = 3).
    // Tri rozptyly D8=3 (vychod) => (9,7) -> (10,7) -> (11,7). Chyt: 4 (cil 4).
    FixedDiceRoller dice({2, 3, 3, 3, 4});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(gs.ball.position.x, 11);
    EXPECT_EQ(gs.ball.position.y, 7);
}

TEST(PassHandler, FumbleCountsTheMODIFIEDResultNotJustANatural1) {
    // F7, l. 1742-1744: "if the D6 roll for a pass is 1 OR LESS BEFORE OR AFTER
    // MODIFICATION, then the thrower has fumbled". Se dvema tackle zonami je
    // modifikator -2, takze hod 2 (+1 za Quick Pass) = 1 => FUMBLE.
    // Do 24.08. se fumblovalo jen na prirozenou 1 a tohle byla jen neprecna
    // prihravka.
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {5, 6}, TeamSide::AWAY);   // dve tackle zony na hazece
    placePlayer(gs, 13, {5, 8}, TeamSide::AWAY);
    gs.ball = BallState::carried({5, 7}, 1);

    // hod 2 => fumble; odraz od hazece D8=3 (vychod) na prazdne (6,7)
    FixedDiceRoller dice({2, 3, 4, 4, 4});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_TRUE(result.turnover);
    EXPECT_NE(gs.ball.carrierId, 2);   // k prijemci se to nedostalo
}

TEST(PassHandler, PassSkillRerollsAnINACCURATEPassToo) {
    // F6, l. 8336-8337: "allowed to re-roll the D6 if he throws AN INACCURATE
    // PASS or fumbles". Do 24.08. se rerollovalo jen na fumble.
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;          // aby to nemohl zachranit tymovy reroll
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Pass);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // hod 2 => nepresna (cil 3); Pass reroll: 5 => presna; chyt 3 (cil 3 s +1)
    FixedDiceRoller dice({2, 5, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(gs.ball.position.x, 8);   // dopadlo na CIL, ne po rozptylu
}

// P247 (uživatel 6.11.2026: „přehoď i nepřesnou vždy“). Ř. 929-931: týmový přehoz smí přehodit kterýkoli hod
// kromě zbroje a zranění ⇒ i nepřesnou přihrávku. Dřív tu test hlídal opak (AI přehazovala jen fumble) a PHP
// přehazovala i nepřesnou — rozdíl volby AI z auditu parity 6.11. (evidence/audit_parity_20261106.md).
TEST(PassHandler, P247WithoutThePassSkillTheTeamRerollRerollsAnInaccuratePass) {
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 3;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // hod 2 => nepřesná (cíl 3); týmový přehoz: 5 => přesná; chytání 3 (cíl 3 s +1 za přesnou)
    FixedDiceRoller dice({2, 5, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_EQ(gs.homeTeam.rerolls, 2);   // týmový přehoz utracen
    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);     // dopadlo na cíl a chytil ji
}

TEST(PassHandler, P247ProRerollsAnInaccuratePassBeforeTheTeamReroll) {
    // Volba enginu: nejdřív Pro (nestojí týmový přehoz), týmový přehoz až po neúspěšném hodu Pro (ř. 8385-8387).
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 3;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Pro);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // hod 2 => nepřesná; Pro 4 => smí přehodit; nový hod 5 => přesná; chytání 3
    FixedDiceRoller dice({2, 4, 5, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_EQ(gs.homeTeam.rerolls, 3);   // týmový přehoz nesáhnut
    EXPECT_TRUE(gs.getPlayer(1).proUsedThisTurn);
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

TEST(PassHandler, P247TeamRerollAlreadyUsedThisTurnLeavesTheInaccuratePass) {
    // ř. 934-936: jeden týmový přehoz za tah — když už padl, nepřesná přihrávka se jen rozptýlí
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 3;
    gs.homeTeam.rerollUsedThisTurn = true;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    FixedDiceRoller dice({2, 3, 3, 3, 4});   // tytéž kostky jako bez přehozů ⇒ týž rozptyl
    resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_EQ(gs.homeTeam.rerolls, 3);
    EXPECT_EQ(gs.ball.position.x, 11);
}

// Ř. 8170-8171: „This skill may not be used in a blizzard“. Do 6.11.2026 C++ házel Hail Mary i ve vánici
// (PHP PassResolver ne) — nalezeno při review P247.
TEST(PassHandler, HailMaryIsNotUsedInABlizzardQuickPassIsANormalPass) {
    auto gs = makePassSetup();
    gs.weather = Weather::BLIZZARD;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // běžná rychlá přihrávka: hod 5 => přesná; chytání 3 => chycena na cíli (Hail Mary by se rozptýlila)
    FixedDiceRoller dice({5, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

// review P254: dlouhá přihrávka (7–13 polí) ve vánici se odmítne DŘÍV, než se pustí míč a hodí na zachycení —
// dřív se míč pustil, soupeř na dráze házel na zachycení a pak padl fail s volným míčem pod házečem.
TEST(PassHandler, BlizzardLongPassIsRefusedBeforeTheBallIsReleased) {
    auto gs = makePassSetup();
    gs.weather = Weather::BLIZZARD;
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 20, {8, 7}, TeamSide::AWAY);     // na dráze hodu — dřív by házel na zachycení
    gs.ball = BallState::carried({3, 7}, 1);

    FixedDiceRoller dice({});                       // žádná kostka se nesmí hodit
    auto result = resolvePass(gs, 1, {13, 7}, dice, nullptr);

    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 1);
    EXPECT_FALSE(gs.homeTeam.passUsedThisTurn);     // nelegální hod akci nespotřebuje
}

TEST(PassHandler, HailMaryIsNotUsedInABlizzardLongThrowIsRefused) {
    auto gs = makePassSetup();
    gs.weather = Weather::BLIZZARD;
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    gs.ball = BallState::carried({3, 7}, 1);

    FixedDiceRoller dice({});
    auto result = resolvePass(gs, 1, {20, 7}, dice, nullptr);

    EXPECT_FALSE(result.success);
    EXPECT_TRUE(gs.ball.isHeld);          // míč zůstal házeči, nic se nehodilo
    EXPECT_EQ(gs.ball.carrierId, 1);
}

TEST(PassHandler, P247WithoutRerollsAnInaccuratePassJustScatters) {
    // hranice: bez přehozů zůstane nepřesná a rozptýlí se (stejné kostky jako dřívější test)
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    FixedDiceRoller dice({2, 3, 3, 3, 4});
    resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_EQ(gs.ball.position.x, 11);   // prostě se rozptýlila
}

TEST(PassHandler, FumbleOnNatural1) {
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;  // No team rerolls to interfere
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // Roll 1 (natural fumble), no rerolls → bounce: D8=3(E) → (6,7)
    FixedDiceRoller dice({1, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_TRUE(result.turnover);
    EXPECT_FALSE(gs.ball.isHeld);
}

TEST(PassHandler, InterceptionByEnemy) {
    auto gs = makePassSetup();
    // Passer at (3,7), target at (9,7), enemy interceptor at (6,7)
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {9, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {6, 7}, TeamSide::AWAY, 6, 3, 4);  // AG4 enemy

    gs.ball = BallState::carried({3, 7}, 1);

    // Interception: AG4, target = 7-4+2=5. Roll 5 → success
    FixedDiceRoller dice({5});
    auto result = resolvePass(gs, 1, {9, 7}, dice, nullptr);

    EXPECT_TRUE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 12);
}

TEST(PassHandler, SafeThrowBlocksInterception) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::SafeThrow);
    placePlayer(gs, 2, {9, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {6, 7}, TeamSide::AWAY, 6, 3, 4);

    gs.ball = BallState::carried({3, 7}, 1);

    // Interception: roll 5 (success). Safe Throw = NEMODIFIKOVANY hod na
    // Obratnost HAZECE (r. Safe Throw): AG3 = 4+, hod 5 projde => zruseno.
    // (P78: test driv kodoval prehoz kostky zachycujiciho proti jeho cili 5.)
    // Pass continues: target = 7-3-0(SP for dist 6) = 4, roll 5 → accurate
    // Catch: target 4-1=3, roll 4 → success
    FixedDiceRoller dice({5, 5, 5, 4});
    auto result = resolvePass(gs, 1, {9, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

TEST(PassHandler, StrongArmReducesRange) {
    auto gs = makePassSetup();
    // Passer with StrongArm at (3,7), target at (10,7) = dist 7 = Long Pass normally
    // With StrongArm: reduced to Short Pass
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::StrongArm);
    placePlayer(gs, 2, {10, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({3, 7}, 1);

    // Long Pass → Short Pass with StrongArm: target = 7-3-0(SP) = 4
    // Roll 4 → accurate pass, catch roll 5 (target 3) → success
    FixedDiceRoller dice({4, 5});
    auto result = resolvePass(gs, 1, {10, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

TEST(PassHandler, AccurateSkillLowersTarget) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME, 6, 3, 2);  // AG2
    gs.getPlayer(1).skills.add(SkillName::Accurate);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // AG2 Quick Pass: target = 7-2-1(QP)-1(Accurate) = 3
    // Roll 3 → accurate, catch roll 5 → success
    FixedDiceRoller dice({3, 5});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

TEST(PassHandler, NervesOfSteelIgnoresTZ) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::NervesOfSteel);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    // Enemy adjacent to passer — adds TZ
    placePlayer(gs, 12, {5, 8}, TeamSide::AWAY);
    gs.ball = BallState::carried({5, 7}, 1);

    // QP target = 7-3-1(QP) = 3 (NervesOfSteel ignores TZ)
    // Roll 3 → accurate, catch roll 5 → success
    FixedDiceRoller dice({3, 5});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
}

TEST(PassHandler, DisturbingPresenceAddsPenalty) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    // Enemy with DisturbingPresence within 3 squares of passer — off the passing lane
    // (P100: na (7,7) stál v dráze přihrávky, takže první kostka šla na pokus o zachycení).
    placePlayer(gs, 12, {6, 9}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::DisturbingPresence);
    gs.ball = BallState::carried({5, 7}, 1);

    // QP target = 7-3-1(QP)+1(DP) = 4
    // Roll 3 → fail (inaccurate), scatter: D8=1(N),D6=1 → (8,6)
    // No one there, bounce: D8=5(S) → (8,7) where player 2 is → catch roll 6 → success
    // P100: dřív EXPECT_GE(turnover + success, 0) — součet dvou boolů je vždy ≥ 0, test neověřil nic.
    // Teď: s DP hod 3 nestačí (cíl 4), bez DP týž hod stačí (cíl 3) — pozitivní kontrola v témže testu.
    auto passAccurate = [](GameState g) {
        std::vector<GameEvent> events;
        FixedDiceRoller dice({3, 1, 1, 5, 6, 1, 1, 6, 6, 6});
        resolvePass(g, 1, {8, 7}, dice, &events);
        for (const auto& e : events)
            if (e.type == GameEvent::Type::PASS) return std::optional<bool>(e.success);
        return std::optional<bool>();
    };
    const auto withDp = passAccurate(gs);
    ASSERT_TRUE(withDp.has_value()) << "pass event missing";
    EXPECT_FALSE(*withDp) << "Disturbing Presence must turn a roll of 3 into a miss (target 4)";

    gs.getPlayer(12).skills = {};
    const auto withoutDp = passAccurate(gs);
    ASSERT_TRUE(withoutDp.has_value());
    EXPECT_TRUE(*withoutDp) << "without DP the same roll of 3 hits (target 3)";
}

TEST(PassHandler, WeatherModifier) {
    auto gs = makePassSetup();
    gs.weather = Weather::POURING_RAIN;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // QP target = 7-3-1(QP)+1(rain) = 4
    // Roll 4 → accurate, catch roll: AG3 target 4+1(rain)=5, roll 5 → success
    FixedDiceRoller dice({4, 5});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
}

TEST(PassHandler, HailMaryPassScatters3Times) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 2, {20, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({3, 7}, 1);

    // HMP: roll 4 (>=2, not fumble)
    // 3 scatters from target (20,7): D8=3(E),D8=1(N),D8=5(S)
    // → (21,7) → (21,6) → (21,7). Catch at (21,7)? No one there.
    // Bounce: D8=7(W) → (20,7) where player 2 is. Catch: roll 5 target 4 → success
    FixedDiceRoller dice({4, 3, 1, 5, 7, 5});
    auto result = resolvePass(gs, 1, {20, 7}, dice, nullptr);

    // ⚠️ 24.08.2026: puvodni aserce byla `EXPECT_GE(turnover + success, 0)`,
    // tedy vzdy pravda ("Just verify completes"). Hail Mary tri rozptyly
    // delal spravne uz driv -- ale nikdo to netvrdil.
    // (20,7) -> D8=3 (V) -> (21,7) -> D8=1 (S) -> (21,6) -> D8=5 (J) -> (21,7)
    EXPECT_EQ(gs.ball.position.x, 20);   // po odrazu zpet na hráče 2
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_FALSE(result.turnover);
}

// P255 (review dávky 7.11.2026): Hail Mary jen tam, kam pravítko nedosáhne — jako PHP (PassResolver: HMP jen
// mimo dosah). Dřív C++ hodil Hail Mary u KAŽDÉ přihrávky hráče s HMP (vždy nepřesná, 3 rozptyly), i rychlé.
// Ř. 8164-8171 „may throw the ball to any square … no matter what the range“ = smí, ne musí.
TEST(PassHandler, P255HailMaryPlayerThrowsANormalPassWithinTheRuler) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    FixedDiceRoller dice({5, 3});            // běžná rychlá: 5 = přesná; chytání 3 (Hail Mary by se rozptýlila)
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

TEST(PassHandler, P255WithoutHailMaryAThrowBeyondTheRulerIsRefused) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({3, 7}, 1);
    FixedDiceRoller dice({});
    auto result = resolvePass(gs, 1, {20, 7}, dice, nullptr);
    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.ball.carrierId, 1);
}

// ===== HAND-OFF TESTS =====

TEST(PassHandler, HandOffSuccess) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // Hand-off catch: AG3, +1 modifier → target = 7-3-1 = 3. Roll 4 → success
    FixedDiceRoller dice({4});
    auto result = resolveHandOff(gs, 1, 2, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(result.success);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

TEST(PassHandler, HandOffLeavesATraceOfItsOwn) {
    // A hand-off used to show up as a bare CATCH, which reads identically to
    // catching a bounce or a kick-off -- so a corpus could not be asked whether
    // any hand-off happened at all, and the check written for the pricing fix
    // read zero across 3000 games while the carriers had visibly changed.
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    std::vector<GameEvent> events;
    FixedDiceRoller dice({6});
    resolveHandOff(gs, 1, 2, dice, &events);

    int handOffs = 0;
    for (auto& e : events) {
        if (e.type == GameEvent::Type::HAND_OFF) {
            handOffs++;
            EXPECT_EQ(e.playerId, 1);
            EXPECT_EQ(e.targetId, 2);
        }
    }
    EXPECT_EQ(handOffs, 1) << "the hand-off has to be countable without guessing";
}

TEST(PassHandler, HandOffFailTurnover) {
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;  // No team rerolls
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    // Catch: target 3, roll 2 → fail, no rerolls. Bounce: D8=3(E) → (7,7)
    FixedDiceRoller dice({2, 3});
    auto result = resolveHandOff(gs, 1, 2, dice, nullptr);

    EXPECT_TRUE(result.turnover);
}

TEST(PassHandler, HandOffMustBeAdjacent) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);  // too far
    gs.ball = BallState::carried({5, 7}, 1);

    FixedDiceRoller dice({6});
    auto result = resolveHandOff(gs, 1, 2, dice, nullptr);

    EXPECT_FALSE(result.success);
}

// ===== RULES ENGINE PASS/HANDOFF GENERATION =====

TEST(PassHandler, PassActionsGeneratedForBallCarrier) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);

    bool hasPass = false;
    bool hasHandOff = false;
    for (const auto& a : actions) {
        if (a.type == ActionType::PASS && a.playerId == 1) hasPass = true;
        if (a.type == ActionType::HAND_OFF && a.playerId == 1) hasHandOff = true;
    }

    EXPECT_TRUE(hasPass);
    // Player 2 is not adjacent, so no hand-off
    EXPECT_FALSE(hasHandOff);
}

TEST(PassHandler, HandOffGeneratedForAdjacentTeammate) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);

    bool hasHandOff = false;
    for (const auto& a : actions) {
        if (a.type == ActionType::HAND_OFF && a.playerId == 1 && a.targetId == 2)
            hasHandOff = true;
    }

    EXPECT_TRUE(hasHandOff);
}

TEST(PassHandler, NoPassActionsWhenPassUsed) {
    auto gs = makePassSetup();
    gs.homeTeam.passUsedThisTurn = true;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);

    // The team-mate is three squares away, so no hand-off could be generated
    // here whatever the allowances say -- this test only ever covered PASS.
    // It used to assert HAND_OFF too and passed for that reason alone; the
    // hand-off cases are below, with an ADJACENT team-mate.
    for (const auto& a : actions) {
        EXPECT_NE(a.type, ActionType::PASS);
    }
}

// 2026-08-17 (P4/P26). CRP, HANDING-OFF: "The Hand-Off Action is added to the
// list of Actions like Move, Block, Blitz and Pass. A coach may only declare
// one Hand-Off Action per turn." Two separate declarations, two allowances.
// They shared passUsedThisTurn until now, in both directions, which made
// CHAIN_SCORE -- a pass followed by a hand-off -- unsatisfiable by construction:
// step one burned exactly what step two needed. Offered 270 times across 3000
// games, completed never.
TEST(PassHandler, PassUsedDoesNotBlockHandOff) {
    auto gs = makePassSetup();
    gs.homeTeam.passUsedThisTurn = true;
    gs.homeTeam.handOffUsedThisTurn = false;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);   // ADJACENT
    gs.ball = BallState::carried({5, 7}, 1);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);

    bool handOff = false;
    for (const auto& a : actions) {
        if (a.type == ActionType::HAND_OFF) handOff = true;
        EXPECT_NE(a.type, ActionType::PASS);
    }
    EXPECT_TRUE(handOff) << "a spent pass must not consume the hand-off";
}

TEST(PassHandler, HandOffUsedBlocksHandOffButNotPass) {
    auto gs = makePassSetup();
    gs.homeTeam.handOffUsedThisTurn = true;
    gs.homeTeam.passUsedThisTurn = false;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);   // adjacent: hand-off target
    placePlayer(gs, 3, {9, 7}, TeamSide::HOME);   // far: throw target
    gs.ball = BallState::carried({5, 7}, 1);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);

    bool pass = false;
    for (const auto& a : actions) {
        if (a.type == ActionType::PASS) pass = true;
        EXPECT_NE(a.type, ActionType::HAND_OFF);
    }
    EXPECT_TRUE(pass) << "a spent hand-off must not consume the pass";
}

TEST(PassHandler, HandOffBurnsItsOwnAllowance) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);

    FixedDiceRoller dice({4});
    resolveHandOff(gs, 1, 2, dice, nullptr);

    EXPECT_TRUE(gs.homeTeam.handOffUsedThisTurn);
    EXPECT_FALSE(gs.homeTeam.passUsedThisTurn)
        << "handing off must leave the pass action still available";
}

// --- L2 (09.09.2026): Disturbing Presence platí i na INTERCEPCI -------------
//
// r. 8054-8057: "any player must subtract 1 from the D6 when they pass,
// INTERCEPT or catch for each opposing player with Disturbing Presence that is
// within three squares of them, even if the Disturbing Presence player is
// Prone or Stunned." Engine to měl na přihrávce (`passMods`) i na chytání
// (`calculateCatchTarget`), na intercepci ne -- ze tří sloves v jedné větě
// chyběl jeden.
//
// ⭐ PÁROVÝ TEST: obě poloviny jedou na TÉŽE kostce (5). Bez DP musí 5 stačit
//   (cíl 7-4+2 = 5), s DP nesmí (cíl 6). Kdyby se opravou jen "zhoršila
//   intercepce", první polovina to okamžitě ukáže.
TEST(PassHandler, DisturbingPresenceRaisesTheInterceptionTarget) {
    auto withoutDP = makePassSetup();
    placePlayer(withoutDP, 1, {3, 7}, TeamSide::HOME);
    placePlayer(withoutDP, 2, {9, 7}, TeamSide::HOME);
    placePlayer(withoutDP, 12, {6, 7}, TeamSide::AWAY, 6, 3, 4);  // AG4
    withoutDP.ball = BallState::carried({3, 7}, 1);

    FixedDiceRoller diceA({5});
    resolvePass(withoutDP, 1, {9, 7}, diceA, nullptr);
    ASSERT_EQ(withoutDP.ball.carrierId, 12)
        << "kontrola: bez Disturbing Presence je cíl 5 a hod 5 intercepci "
           "MUSÍ dát -- jinak druhá polovina testu nic nedokazuje";

    auto withDP = makePassSetup();
    placePlayer(withDP, 1, {3, 7}, TeamSide::HOME);
    placePlayer(withDP, 2, {9, 7}, TeamSide::HOME);
    placePlayer(withDP, 12, {6, 7}, TeamSide::AWAY, 6, 3, 4);
    // ⭐ Nositel DP musí být SOUPEŘ INTERCEPTORA, tedy hráč HÁZEJÍCÍHO týmu
    //   (r. 8055-8056: "for each OPPOSING player with Disturbing Presence").
    //   Stojí 3 pole od interceptora, ale ne vedle něj -- ať přidá jen DP a
    //   ne tacklezónu, jinak by test nerozlišil, který modifikátor zabral.
    //   Na přihrávku ani chytání nedosáhne: obojí dělá HOME a hledá se DP
    //   u soupeře.
    placePlayer(withDP, 3, {6, 4}, TeamSide::HOME);
    withDP.getPlayer(3).skills.add(SkillName::DisturbingPresence);
    withDP.ball = BallState::carried({3, 7}, 1);

    FixedDiceRoller diceB({5, 5, 4});
    resolvePass(withDP, 1, {9, 7}, diceB, nullptr);
    EXPECT_NE(withDP.ball.carrierId, 12)
        << "s Disturbing Presence je cíl 6, hod 5 intercepci dát NESMÍ";
}

// --- P67 (port PHP cd2f72fe, 29.09.2026): once the scattering ball leaves the
// pitch it scatters no further -- it is thrown in at once from the LAST square
// on the pitch (BB2016 l. 866-869). Before, all three steps were rolled even
// past the sideline and the throw-in started from the pass TARGET.
TEST(PassHandler, InaccuratePassStopsScatteringAtTheSideline) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 2, {20, 2}, TeamSide::HOME);
    gs.ball = BallState::carried({3, 7}, 1);

    // HMP 4 (inaccurate) · D8=1 (N): (20,0) -> (20,-1), OFF -- no more scatter
    // throw-in from (20,0), top edge: D6=3 -> S, 2D6 = 1+2 = 3, the first square
    // being (20,0) itself (FAQ l. 9307-9314) -> two squares on -> (20,2)
    // player 2 stands there and must catch: 6 succeeds
    FixedDiceRoller dice({4, 1, 3, 1, 2, 6});
    auto result = resolvePass(gs, 1, {20, 0}, dice, nullptr);

    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 2);
    EXPECT_EQ(gs.ball.position, (Position{20, 2}));
    // Turnover se tu netestuje: větev "míč mimo hřiště" vrací turnover i dřív
    // a P67 ji nemění (měří se jen, KAM míč dopadne).
    (void)result;
}

// P70 (30.09.2026), port PHP 84f7dc46, r. 8385-8387: po neuspesnem hodu Pro
// "the original result stands and may not be re-rolled with a skill or team
// re-roll; however you can re-roll the Pro roll with a Team re-roll."
// C++ dal tymovy prehoz na HOD PRIHRAVKY (vzor bloku a attemptRoll to maji dobre).
TEST(PassHandler, P70AfterAFailedProTheTeamRerollGoesToTheProRoll) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);       // AG3, quick pass = 3+
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Pro);
    gs.ball = BallState::carried({5, 7}, 1);

    // 1 = fumble · 2 = Pro neprosel · tymovy prehoz: 3 = Pro znovu neprosel
    // ⇒ fumble plati. Stara cesta by 3 vzala jako prehozenou prihravku (3+ =
    // presna) a 6 jako chytani.
    FixedDiceRoller dice({1, 2, 3, 6, 3, 3, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);

    EXPECT_TRUE(result.turnover) << "tymovy prehoz prehodil prihravku misto hodu Pro";
    EXPECT_EQ(gs.homeTeam.rerolls, 2);
}

// P78 (30.09.2026), port PHP faef31f3, e81bb57d. Safe Throw: "the Safe Throw
// player may make an UNMODIFIED AGILITY ROLL. If this is successful then the
// interception is cancelled out" a "if this player fumbles a pass on any roll
// OTHER THAN A NATURAL 1 then he manages to keep hold of the ball ... and the
// team does not suffer a turnover".
TEST(PassHandler, P78SafeThrowIsTheThrowersAgilityRollNotTheInterceptorsReroll) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);              // AG3 => 4+
    gs.getPlayer(1).skills.add(SkillName::SafeThrow);
    placePlayer(gs, 2, {9, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {6, 7}, TeamSide::AWAY, 6, 3, 4);    // chyta na 5+
    gs.ball = BallState::carried({3, 7}, 1);

    // intercept 5 · Safe Throw 3 < 4 => intercepce PLATI. Stara mechanika
    // (3 < cil zachycujiciho 5) by ji zrusila.
    FixedDiceRoller dice({5, 3, 5, 4});
    auto result = resolvePass(gs, 1, {9, 7}, dice, nullptr);
    EXPECT_TRUE(result.turnover);
    EXPECT_EQ(gs.ball.carrierId, 12);
}

TEST(PassHandler, P78SafeThrowKeepsTheBallOnAModifiedFumble) {
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::SafeThrow);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {4, 6}, TeamSide::AWAY);             // dve zony na hazeci
    placePlayer(gs, 13, {4, 8}, TeamSide::AWAY);
    gs.ball = BallState::carried({5, 7}, 1);

    // quick +1, zony -2 => hod 2 je modifikovana 1 = fumble, ale ne prirozena
    FixedDiceRoller dice({2, 3, 3, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 1);
}

TEST(PassHandler, P78SafeThrowDoesNotSaveANaturalOne) {
    // Hlidaci test: prirozena 1 je fumble i se Safe Throw.
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::SafeThrow);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 7}, 1);
    FixedDiceRoller dice({1, 3, 3, 3});
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_TRUE(result.turnover);
}

// P80 (30.09.2026), port PHP 2f930279. r. 857-858: "Prone and Stunned players
// may never attempt to catch the ball." Predani lezicimu se KONA (je v
// sousednim poli), ale nechyta -- mic odskoci. Straz je primo v resolveCatch.
TEST(PassHandler, P80AStunnedReceiverOfAHandOffDoesNotCatch) {
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {6, 7}, TeamSide::HOME);
    gs.getPlayer(2).state = PlayerState::STUNNED;
    gs.ball = BallState::carried({5, 7}, 1);

    // stara cesta: chytani 6 = chyceno omracenym · nova: odraz D8 3 = E => (7,7)
    FixedDiceRoller dice({6, 3, 3, 3});
    auto result = resolveHandOff(gs, 1, 2, dice, nullptr);
    EXPECT_TRUE(result.turnover);
    EXPECT_FALSE(gs.ball.isHeld && gs.ball.carrierId == 2) << "omraceny chytil";
}

// P78-review (30.09.2026): modifikovany fumble, ktery Safe Throw zachrani,
// je zaroven pod cilem prihravky -- a Pass ho pak prehazoval jako neprecny.
// Novy hod mohl byt prirozena 1 = skutecny fumble a turnover.
TEST(PassHandler, P78SafeThrowKeptFumbleIsNotRerolledWithPass) {
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::SafeThrow);
    gs.getPlayer(1).skills.add(SkillName::Pass);
    placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {4, 6}, TeamSide::AWAY);
    placePlayer(gs, 13, {4, 8}, TeamSide::AWAY);
    gs.ball = BallState::carried({5, 7}, 1);

    FixedDiceRoller dice({2, 1, 3, 3, 3});   // 2 = zachraneny fumble; 1 by byl prehoz
    auto result = resolvePass(gs, 1, {8, 7}, dice, nullptr);
    EXPECT_FALSE(result.turnover) << "Pass prehodil zachraneny fumble";
    EXPECT_EQ(gs.ball.carrierId, 1);
}

// P89 (08.10.2026, uživatel: „opravdu? i když diváci vhodí míč zpět a chytí jej náš? prověř“).
// Pravidla ř. 881-889: "The turnover does not take place until the ball finally comes to rest …
// The ball could even scatter or bounce out of bounds, be thrown back into an empty square, and
// as long as it was caught by a player from the moving team then the turnover would be avoided!"
// Engine po vhození vracel turnover VŽDY.
TEST(PassHandler, P89ThrowInCaughtByTheMovingTeamIsNoTurnover) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 2, {20, 2}, TeamSide::HOME);
    gs.ball = BallState::carried({3, 7}, 1);
    // HMP 4 (nepřesná) · rozptyl D8=1: (20,0) -> mimo · vhazování D6=3, 2D6 = 1+2 = 3,
    // první pole je (20,0) samo (FAQ ř. 9307-9314) -> (20,2)
    // tam stojí NÁŠ hráč 2 a chytí (6)
    FixedDiceRoller dice({4, 1, 3, 1, 2, 6});
    auto result = resolvePass(gs, 1, {20, 0}, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld);
    ASSERT_EQ(gs.ball.carrierId, 2);
    EXPECT_FALSE(result.turnover) << "míč po vhození chytil hráč týmu na tahu";
}

TEST(PassHandler, P89ThrowInCaughtByTheOpponentIsStillATurnover) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::HailMaryPass);
    placePlayer(gs, 13, {20, 2}, TeamSide::AWAY);
    gs.ball = BallState::carried({3, 7}, 1);
    FixedDiceRoller dice({4, 1, 3, 1, 2, 6});
    auto result = resolvePass(gs, 1, {20, 0}, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld);
    ASSERT_EQ(gs.ball.carrierId, 13);
    EXPECT_TRUE(result.turnover);
}

// P275 (audit goblinů 10.11.2026): Stunty „must subtract 1 from the roll when they pass“ (rules_bb2016.txt
// ř. 8533-8534). Dřív se Stunty při hodu nečetl ⇒ goblin házel jako AG3 bez postihu. Rychlá z (5,7) na (8,7):
// bez Stunty cíl 7-3-1 = 3, se Stunty 4 ⇒ hod 3 je nepřesná; hod 2 s −1 = 1 ⇒ fumble (ř. 1742-1744).
// R11 7.12.: ukazatel do vektoru — nad dočasným vektorem by visel (viz test_bomb_ttm_macros) ⇒ překlad odmítne.
static const GameEvent* passEvent(std::vector<GameEvent>&&) = delete;
static const GameEvent* passEvent(const std::vector<GameEvent>& ev) {
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::PASS) return &e;
    return nullptr;
}

TEST(PassHandler, P275StuntyPassesWithMinusOne) {
    for (bool stunty : {false, true}) {
        auto gs = makePassSetup();
        gs.homeTeam.rerolls = 0;
        placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
        placePlayer(gs, 2, {8, 7}, TeamSide::HOME);
        if (stunty) gs.getPlayer(1).skills.add(SkillName::Stunty);
        gs.ball = BallState::carried({5, 7}, 1);
        FixedDiceRoller dice({3, 6, 1, 1, 1, 6, 6, 6});
        std::vector<GameEvent> ev;
        resolvePass(gs, 1, {8, 7}, dice, &ev);
        const GameEvent* p = passEvent(ev);
        ASSERT_NE(p, nullptr);
        EXPECT_EQ(p->roll, stunty ? 4 : 3) << "cíl hodu";
        EXPECT_EQ(p->success, !stunty) << "hod 3";
    }
}

TEST(PassHandler, P275StuntyFumblesOnTwoAtShortRange) {
    auto gs = makePassSetup();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {10, 7}, TeamSide::HOME);   // 5 polí = krátká (0)
    gs.getPlayer(1).skills.add(SkillName::Stunty);
    gs.ball = BallState::carried({5, 7}, 1);
    FixedDiceRoller dice({2, 3, 4, 4, 4});          // 2 − 1 = 1 ⇒ fumble, odraz od házeče
    auto result = resolvePass(gs, 1, {10, 7}, dice, nullptr);
    EXPECT_TRUE(result.turnover);
    // fumble ⇒ odraz od HÁZEČE (D8 3 = východ) na (6,7); nepřesná by rozptýlila od cíle (10,7)
    EXPECT_EQ(gs.ball.position, (Position{6, 7}));
}

// ───────────── P363 (12.12.2026): Pass Block podle pravidel (ř. 8338-8360), převod PHP PassBlockPravidlaTest ─────────────
// Až 3 pole po změření a před zachycením, jen do legálního cíle (pozice k zachycení, prázdné cílové pole, zóna na házeči /
// chytajícím), úhyb ze zón; každý hráč s Pass Block. Dřív C++ Pass Block neměl. Házeč (5,5), chytající (11,5).
namespace {
GameState passBlockSetup(std::vector<std::pair<int, Position>> blockers) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 5}, TeamSide::HOME);
    gs.ball = BallState::carried({5, 5}, 1);
    for (const auto& [id, at] : blockers) {
        placePlayer(gs, id, at, TeamSide::AWAY);
        gs.getPlayer(id).skills.add(SkillName::PassBlock);
    }
    return gs;
}
}  // namespace

TEST(PassBlock, MovesToLegalDestinationAndTriesToIntercept) {
    auto gs = passBlockSetup({{12, {8, 8}}});
    FixedDiceRoller dice({1, 4, 4, 4, 4, 4, 4});   // zachycení 1 (nevyjde), přesnost 4, chycení 4
    std::vector<GameEvent> ev;
    resolvePass(gs, 1, {11, 5}, dice, &ev);
    const Player& p = gs.getPlayer(12);
    EXPECT_NE(p.position, (Position{8, 8}));
    EXPECT_LE(p.position.distanceTo({8, 8}), 3);
    EXPECT_TRUE(canInterceptAt(p, p.position, {5, 5}, {11, 5}));
    EXPECT_EQ(pickInterceptor(gs, gs.getPlayer(1), {11, 5}), 12) << "zachytávat zkoušel on";
}

TEST(PassBlock, EveryPassBlockPlayerMayMove) {
    auto gs = passBlockSetup({{12, {8, 8}}, {13, {8, 2}}});
    FixedDiceRoller dice({1, 4, 4, 4, 4, 4, 4});
    resolvePass(gs, 1, {11, 5}, dice, nullptr);
    EXPECT_NE(gs.getPlayer(12).position, (Position{8, 8}));
    EXPECT_NE(gs.getPlayer(13).position, (Position{8, 2}));
}

TEST(PassBlock, NoLegalDestinationWithinThreeSquares) {
    auto gs = passBlockSetup({{12, {8, 10}}});
    FixedDiceRoller dice({4, 4, 4, 4});
    resolvePass(gs, 1, {11, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{8, 10}));
}

// Úhyb ze zóny domácího (9,9): hod 1 ⇒ srážen na poli úhybu, brnění 1+1; v tahu soupeře bez týmového přehozu.
TEST(PassBlock, DodgeOutOfTackleZoneFallsWithoutTeamReroll) {
    auto gs = passBlockSetup({{12, {8, 8}}});
    placePlayer(gs, 3, {9, 9}, TeamSide::HOME);
    gs.awayTeam.rerolls = 3;
    FixedDiceRoller dice({1, 1, 1, 4, 4, 4, 4});
    auto result = resolvePass(gs, 1, {11, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE);
    EXPECT_EQ(gs.getPlayer(12).position.distanceTo({8, 8}), 1);
    EXPECT_EQ(gs.awayTeam.rerolls, 3);
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

TEST(PassBlock, TackleZoneOnCatcherWhenNoInterceptionSquareInReach) {
    auto gs = passBlockSetup({{12, {14, 8}}});
    FixedDiceRoller dice({4, 4, 4, 4});
    resolvePass(gs, 1, {11, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position.distanceTo({11, 5}), 1);
}

// P365 (12.12.2026): ř. 7832-7834 „A Ball & Chain player may never use the Diving Tackle, Frenzy, Kick-Off Return,
// Leap, Pass Block or Shadowing skills“ — dřív nikde. Jedno místo Player::canUseSkill; tady jeho použití.
TEST(BallAndChainBannedSkills, CanUseSkill) {
    auto gs = makePassSetup();
    Player& p = gs.getPlayer(12);
    p.skills.add(SkillName::PassBlock);
    p.skills.add(SkillName::Block);
    EXPECT_TRUE(p.canUseSkill(SkillName::PassBlock));
    p.skills.add(SkillName::BallAndChain);
    EXPECT_FALSE(p.canUseSkill(SkillName::PassBlock));
    EXPECT_TRUE(p.canUseSkill(SkillName::Block));
}

TEST(BallAndChainBannedSkills, NoPassBlock) {
    auto gs = passBlockSetup({{12, {8, 8}}});
    gs.getPlayer(12).skills.add(SkillName::BallAndChain);
    FixedDiceRoller dice({4, 4, 4, 4, 4, 4});
    resolvePass(gs, 1, {11, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{8, 8}));
}

TEST(BallAndChainBannedSkills, NoDivingTackleOnDodgeTarget) {
    auto gs = makePassSetup();
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::DivingTackle);
    const int withDt = calculateDodgeTarget(gs, gs.getPlayer(1), {4, 5}, {5, 5});
    gs.getPlayer(12).skills.add(SkillName::BallAndChain);
    EXPECT_EQ(calculateDodgeTarget(gs, gs.getPlayer(1), {4, 5}, {5, 5}), withDt - 2);
}

// Review 12.12.2026 (M2): zakořeněný (ř. 8578-8579) ani hráč po Bone Head / Hypnotic Gaze bez zón (ř. 7984-7986,
// 8186-8187) Pass Block nepoužije — z (8,8) by jinak šel do legálního cíle.
TEST(PassBlock, RootedOrNoTackleZonesDoesNotMove) {
    for (int variant = 0; variant < 2; ++variant) {
        auto gs = passBlockSetup({{12, {8, 8}}});
        if (variant == 0) gs.getPlayer(12).rooted = true;
        else gs.getPlayer(12).lostTacklezones = true;
        FixedDiceRoller dice({4, 4, 4, 4});
        resolvePass(gs, 1, {11, 5}, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(12).position, (Position{8, 8})) << (variant == 0 ? "zakořeněný" : "bez zón");
    }
}
