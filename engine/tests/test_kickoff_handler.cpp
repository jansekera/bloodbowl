#include <gtest/gtest.h>
#include "bb/kickoff_handler.h"
#include "bb/game_simulator.h"
#include "bb/roster.h"
#include "bb/policies.h"
#include "bb/helpers.h"
#include "bb/action_resolver.h"
#include "bb/rules_engine.h"
#include "bb/turn_handler.h"
#include "bb/macro_actions.h"
#include <stdexcept>

using namespace bb;

// P407a (23.12.2026): rozestavení už Kick zdarma nedává (ř. 8205-8213: jen hráč, který ho má). Fixtury výkopu ho dřív
//   měly od enginu — teď ho výslovně dostane nejhlubší hráč kopajících (týž výběr jako zrušený kód), aby testy ověřovaly
//   totéž co dřív.
static void giveKickToDeepest(GameState& gs, TeamSide kicking) {
    const int losX = (kicking == TeamSide::HOME) ? 12 : 13;
    int best = -1, depth = -1;
    gs.forEachOnPitch(kicking, [&](const Player& p) {
        const int d = std::abs(p.position.x - losX);
        if (d > depth) { depth = d; best = p.id; }
    });
    if (best >= 0) gs.getPlayer(best).skills.add(SkillName::Kick);
}

// P407c (23.12.2026): s Kick míří AI 5 polí od zadní lajny (dřív 3). Testy mechaniky dopadu, psané na cíl (3,7), si ho
//   zadají předem (`setManualKickTarget`, jednorázové — spotřebuje ho nejbližší `resolveKickoff`).
static void aimAtThreeSeven() { setManualKickTarget({3, 7}); }

static GameState makeKickoffState() {
    GameState gs;
    gs.kickingTeam = TeamSide::AWAY;
    setupHalf(gs, getHumanRoster(), getHumanRoster());
    giveKickToDeepest(gs, TeamSide::AWAY);
    return gs;
}

TEST(KickoffHandler, KickoffSetsPhaseToPlay) {
    auto gs = makeKickoffState();
    DiceRoller dice(42);
    resolveKickoff(gs, dice, nullptr);

    EXPECT_EQ(gs.phase, GamePhase::PLAY);
}

TEST(KickoffHandler, KickoffSetsActiveTeam) {
    auto gs = makeKickoffState();
    gs.kickingTeam = TeamSide::AWAY;
    DiceRoller dice(42);
    resolveKickoff(gs, dice, nullptr);

    EXPECT_EQ(gs.activeTeam, TeamSide::HOME);  // HOME receives
}

TEST(KickoffHandler, KickoffPlacesBall) {
    auto gs = makeKickoffState();
    DiceRoller dice(42);
    resolveKickoff(gs, dice, nullptr);

    EXPECT_TRUE(gs.ball.isOnPitch() || gs.ball.isHeld);
}

TEST(KickoffHandler, CheeringFansWinnerGetsReroll) {
    // Test Cheering Fans directly
    auto gs = makeKickoffState();
    int homeRerolls = gs.homeTeam.rerolls;
    int awayRerolls = gs.awayTeam.rerolls;

    // Use a seed where the kickoff roll gives cheering fans (roll 6)
    // We can't easily control the exact roll, so test with many seeds
    DiceRoller dice(123);
    resolveKickoff(gs, dice, nullptr);

    // At least verify rerolls are >= initial (could increase from cheering/coaching).
    // P100: dřív EXPECT_GE(součet, 0) — vždy pravda; počáteční hodnoty se uložily a nepoužily.
    EXPECT_GE(gs.homeTeam.rerolls, homeRerolls);
    EXPECT_GE(gs.awayTeam.rerolls, awayRerolls);
}

TEST(KickoffHandler, ChangingWeatherChanges) {
    std::vector<GameEvent> events;

    // Run many kickoffs and check at least one weather change event
    bool sawWeatherChange = false;
    for (uint32_t seed = 0; seed < 100; seed++) {
        auto gsCopy = makeKickoffState();
        events.clear();
        DiceRoller dice(seed);
        resolveKickoff(gsCopy, dice, &events);

        for (auto& e : events) {
            if (e.type == GameEvent::Type::WEATHER_CHANGE) {
                sawWeatherChange = true;
                break;
            }
        }
        if (sawWeatherChange) break;
    }
    EXPECT_TRUE(sawWeatherChange);
}

TEST(KickoffHandler, QuickSnapMovesReceivingPlayers) {
    // We can verify that Quick Snap works by checking that it doesn't crash
    // and the game state remains valid
    auto gs = makeKickoffState();
    DiceRoller dice(42);
    resolveKickoff(gs, dice, nullptr);

    // All players should still be on pitch
    int count = 0;
    for (auto& p : gs.players) {
        if (p.isOnPitch()) count++;
    }
    // Some might be stunned by Pitch Invasion or Throw a Rock, but at least most
    EXPECT_GE(count, 18);  // At least 18 of 22 should be on pitch
}

TEST(KickoffHandler, ThrowARockStunsPlayers) {
    // Try many seeds until we get a "Throw a Rock" event (roll 11)
    bool sawStun = false;
    for (uint32_t seed = 0; seed < 200; seed++) {
        auto gs = makeKickoffState();
        std::vector<GameEvent> events;
        DiceRoller dice(seed);
        resolveKickoff(gs, dice, &events);

        for (auto& e : events) {
            if (e.type == GameEvent::Type::KNOCKED_DOWN) {
                sawStun = true;
                break;
            }
        }
        if (sawStun) break;
    }
    EXPECT_TRUE(sawStun);
}

TEST(KickoffHandler, PitchInvasionCanStunPlayers) {
    // Pitch Invasion (roll 12) can stun many players
    // Just verify it doesn't crash
    for (uint32_t seed = 0; seed < 50; seed++) {
        auto gs = makeKickoffState();
        DiceRoller dice(seed);
        resolveKickoff(gs, dice, nullptr);
        EXPECT_EQ(gs.phase, GamePhase::PLAY);
    }
}

TEST(KickoffHandler, TouchbackGivesBallToReceiver) {
    // When ball scatters into kicking half, touchback occurs
    // We test by setting up a scenario where the ball goes far
    bool sawTouchback = false;
    for (uint32_t seed = 0; seed < 200; seed++) {
        auto gs = makeKickoffState();
        DiceRoller dice(seed);
        resolveKickoff(gs, dice, nullptr);

        if (gs.ball.isHeld) {
            Player& carrier = gs.getPlayer(gs.ball.carrierId);
            if (carrier.teamSide == TeamSide::HOME) {
                sawTouchback = true;
                break;
            }
        }
    }
    // Either the receiver has the ball (touchback or catch), or it's on ground
    EXPECT_TRUE(sawTouchback);
}

TEST(KickoffHandler, FullKickoffSimulation) {
    // Simulate a complete game with full kickoff events
    DiceRoller dice(42);
    auto homePolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };
    auto awayPolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };

    GameResult result = simulateGame(getHumanRoster(), getHumanRoster(),
                                      homePolicy, awayPolicy, dice);

    EXPECT_GE(result.homeScore, 0);
    EXPECT_GE(result.awayScore, 0);
    EXPECT_GT(result.totalActions, 0);
}

TEST(KickoffHandler, FullKickoffWithDifferentRosters) {
    DiceRoller dice(77);
    auto homePolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };
    auto awayPolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };

    GameResult result = simulateGame(getOrcRoster(), getSkavenRoster(),
                                      homePolicy, awayPolicy, dice);

    EXPECT_GE(result.homeScore, 0);
    EXPECT_GE(result.awayScore, 0);
    EXPECT_GT(result.totalActions, 0);
}

TEST(KickoffHandler, BallScatterStaysOnPitch) {
    // Po výkopu je míč na hřišti nebo v ruce. Jediná výjimka je Blitz! (ř. 1334-1341): míč letí,
    // dokud kopající neodehrají bonusové kolo — po jeho konci musí dopadnout.
    int blitzes = 0;
    for (uint32_t seed = 0; seed < 200; seed++) {
        auto gs = makeKickoffState();
        DiceRoller dice(seed);
        resolveKickoff(gs, dice, nullptr);
        if (gs.kickoffBallInAir) {
            ++blitzes;
            EXPECT_FALSE(gs.ball.isOnPitch() || gs.ball.isHeld) << "Blitz!: míč ještě letí, seed " << seed;
            Action end;
            end.type = ActionType::END_TURN;
            executeAction(gs, end, dice, nullptr);
            EXPECT_FALSE(gs.kickoffBallInAir);
        }
        EXPECT_TRUE(gs.ball.isOnPitch() || gs.ball.isHeld)
            << "Ball off-pitch after kickoff with seed " << seed;
    }
    EXPECT_GT(blitzes, 0) << "200 výkopů bez jediného Blitz! — výjimka nebyla vyzkoušena";
}

TEST(KickoffHandler, MultipleKickoffsInGame) {
    // Simulate with full kickoff and verify multiple kickoffs happen (scoring = new kickoff)
    DiceRoller dice(42);
    auto policy = [&dice](const GameState& s) { return randomPolicy(s, dice); };

    GameResult result = simulateGame(getSkavenRoster(), getSkavenRoster(),
                                      policy, policy, dice);

    // With Skaven's speed, scoring should happen
    // Just verify game completes
    EXPECT_GT(result.totalActions, 0);
}

// --- P66 (29.09.2026): weather is rolled ONCE per match (BB2016 l. 2551,
// 2571-2573) and only Changing Weather changes it. Until then both kick-off
// paths re-rolled it before every drive.
TEST(KickoffHandler, KickoffKeepsMatchWeatherUnlessChangingWeather) {
    // Many seeds, so that the kick-off table hits Changing Weather in some of
    // them: those may change the weather, all others must keep it.
    int kept = 0, changedByEvent = 0;
    for (uint64_t seed = 1; seed <= 200; ++seed) {
        auto gs = makeKickoffState();
        gs.weather = Weather::BLIZZARD;
        DiceRoller dice(static_cast<uint32_t>(seed));
        std::vector<GameEvent> events;
        resolveKickoff(gs, dice, &events);
        bool changing = false;
        for (const auto& e : events)
            if (e.type == GameEvent::Type::WEATHER_CHANGE) changing = true;
        if (changing) { ++changedByEvent; continue; }
        EXPECT_EQ(gs.weather, Weather::BLIZZARD) << "seed " << seed;
        ++kept;
    }
    EXPECT_GT(kept, 150);          // most kick-offs are not Changing Weather
    EXPECT_GT(changedByEvent, 0);  // and the exception really was exercised
}

TEST(KickoffHandler, RollMatchWeatherUsesTheWeatherTable) {
    GameState gs;
    FixedDiceRoller dice({6, 6});      // 12 = Blizzard
    rollMatchWeather(gs, dice);
    EXPECT_EQ(gs.weather, Weather::BLIZZARD);
}

// ---------------------------------------------------------------------------
// P122 — Kick-Off Return, BB2016 ř. 8249–8256: „A player on the receiving team that is not on the
// Line of Scrimmage or in an opposing tackle zone may use this skill when the ball has been kicked.
// It allows the player to move up to 3 squares after the ball has been scattered but BEFORE rolling
// on the Kick-Off table. Only one player may use this skill each kick-off. … may not be used for a
// touchback kick-off and does not allow the player to cross into the opponent's half.“
// Dřív: pohyb až PO výkopové tabulce, bez kontroly LoS a tacklezón, bez stopy v událostech.
// ---------------------------------------------------------------------------
namespace {
// HOME přijímá (AWAY kope). Kostky: D6 vzdálenost 1, D8 směr 1, tabulka 2D6 = 3+4 = 7
// (7 = Changing Weather dle ř. 1316-1321, viz P69), počasí 2D6 = 3+4. Míč dopadne kolem (3,7).
std::vector<int> kickDice() { return {1, 1, 3, 4, 3, 4, 3, 3, 3, 3, 3, 3}; }

// Sestava od 02.10. dává KOR throwerovi; testy si určují samy, kdo ho má.
GameState korFixture() {
    auto gs = makeKickoffState();
    for (auto& p : gs.players) p.skills.remove(SkillName::KickOffReturn);
    return gs;
}

int placeKor(GameState& gs, Position at) {
    // první domácí hráč na hřišti dostane KOR a postaví se na zadané (volné) pole
    for (auto& p : gs.players) {
        if (p.teamSide == TeamSide::HOME && p.isOnPitch() && !p.hasSkill(SkillName::KickOffReturn)) {
            if (const Player* occ = gs.getPlayerAtPosition(at); occ && occ->id != p.id) continue;
            p.position = at;
            p.skills.add(SkillName::KickOffReturn);
            return p.id;
        }
    }
    return -1;
}

int indexOf(const std::vector<GameEvent>& ev, GameEvent::Type t, int roll = -1) {
    for (size_t i = 0; i < ev.size(); ++i)
        if (ev[i].type == t && (roll < 0 || ev[i].roll == roll)) return static_cast<int>(i);
    return -1;
}
}  // namespace

TEST(KickOffReturn, MovesUpToThreeSquaresBeforeTheKickoffTable) {
    auto gs = korFixture();
    ASSERT_EQ(gs.getPlayerAtPosition({8, 2}), nullptr);
    const int id = placeKor(gs, {8, 2});
    ASSERT_GE(id, 0);
    std::vector<GameEvent> ev;
    FixedDiceRoller dice(kickDice());
    resolveKickoff(gs, dice, &ev);

    EXPECT_EQ(gs.getPlayer(id).position.distanceTo({8, 2}), 3) << "má se posunout o 3 pole k míči";
    const int kor = indexOf(ev, GameEvent::Type::SKILL_USED, static_cast<int>(SkillName::KickOffReturn));
    const int table = indexOf(ev, GameEvent::Type::WEATHER_CHANGE);
    ASSERT_GE(kor, 0) << "použití Kick-Off Return musí zanechat stopu";
    ASSERT_GE(table, 0) << "fixtura: výkopová tabulka má hodit Changing Weather";
    EXPECT_LT(kor, table) << "pohyb je PŘED hodem na výkopovou tabulku";
}

TEST(KickOffReturn, NotFromTheLineOfScrimmage) {
    auto gs = korFixture();
    // HOME LoS je sloupec x=12; najdeme tam domácího hráče
    int id = -1;
    for (auto& p : gs.players)
        if (p.teamSide == TeamSide::HOME && p.isOnPitch() && p.position.x == 12) { id = p.id; break; }
    ASSERT_GE(id, 0) << "fixtura: na LoS musí někdo stát";
    gs.getPlayer(id).skills.add(SkillName::KickOffReturn);
    const Position before = gs.getPlayer(id).position;
    FixedDiceRoller dice(kickDice());
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(id).position, before);
}

TEST(KickOffReturn, NotFromAnOpposingTacklezone) {
    auto gs = korFixture();
    ASSERT_EQ(gs.getPlayerAtPosition({8, 2}), nullptr);
    ASSERT_EQ(gs.getPlayerAtPosition({9, 2}), nullptr);
    const int id = placeKor(gs, {8, 2});
    for (auto& p : gs.players)   // jeden hostující hráč vedle něj
        if (p.teamSide == TeamSide::AWAY && p.isOnPitch()) { p.position = {9, 2}; break; }
    FixedDiceRoller dice(kickDice());
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(id).position, (Position{8, 2}));
}

TEST(KickOffReturn, OnlyOnePlayerPerKickoff) {
    auto gs = korFixture();
    ASSERT_EQ(gs.getPlayerAtPosition({8, 2}), nullptr);
    ASSERT_EQ(gs.getPlayerAtPosition({8, 12}), nullptr);
    const int a = placeKor(gs, {8, 2});
    const int b = placeKor(gs, {8, 12});
    FixedDiceRoller dice(kickDice());
    resolveKickoff(gs, dice, nullptr);
    const int moved = (gs.getPlayer(a).position != Position{8, 2}) + (gs.getPlayer(b).position != Position{8, 12});
    EXPECT_EQ(moved, 1);
}

// ===========================================================================
// SJEDNOCENÍ VÝKOPU (02.10.2026, F13): jediná výkopová funkce `resolveKickoff`. Testy níž citují
// BB2016 a kostky jsou volené tak, aby stará mechanika (mrtvá `resolveKickoff` do 02.10.) dala jiný
// výsledek. Přehled: evidence/kickoff_sjednoceni_20261002.md.
//
// Společná fixtura: Human × Human, AWAY kope, HOME přijímá (MIXED ⇒ kop na (3,7)). HOME stojí
// LoS x=12 y5-8, x=11 y4/6/8/10, x=9 y5/9, hluboko (7,7). AWAY LoS x=13 y4/7/10, x=14 a 15 tytéž
// y, hluboko (18,5) a (18,9) (jeden z nich má Kick). Kostky výkopu: D6 vzdálenost, D8 směr
// (1=S, 3=V, 7=Z), 2D6 tabulka, pak kostky výsledku tabulky, pak dopad (odraz D8, chycení D6).
// 2D6 = 1+1 = Get the Ref — úplatky engine nemá, takže je to „neutrální“ výsledek.
// ===========================================================================
namespace {
GameState kickFixture(bool withKick = true) {
    auto gs = korFixture();                       // bez Kick-Off Return (žádný pohyb před tabulkou)
    if (!withKick)
        for (auto& p : gs.players) p.skills.remove(SkillName::Kick);
    return gs;
}

Player& playerAt(GameState& gs, Position at) {
    Player* p = gs.getPlayerAtPosition(at);
    if (!p) throw std::logic_error("fixtura: na zadaném poli nikdo nestojí");
    return *p;
}

Player& firstOnPitch(GameState& gs, TeamSide side) {
    for (auto& p : gs.players)
        if (p.teamSide == side && p.isOnPitch()) return p;
    throw std::logic_error("fixtura: tým nemá nikoho na hřišti");
}

// D6 1 se Kick = 0 polí ⇒ míč nad (3,7), prázdné pole. Pak tabulka t1+t2, pak `rest`.
std::vector<int> onThree(int t1, int t2, std::vector<int> rest) {
    std::vector<int> d{1, 1, t1, t2};
    d.insert(d.end(), rest.begin(), rest.end());
    return d;
}

Action endTurn() {
    Action a;
    a.type = ActionType::END_TURN;
    return a;
}
}  // namespace

// --- Dopad míče --------------------------------------------------------------------------------

// P123. ř. 280-283: „If the ball scatters or bounces off the pitch … the receiving coach is
// awarded a 'touchback' and must give the ball to any player in his team.“ Dřív `clamp` na okraj.
TEST(KickoffLanding, BallKickedOffThePitchIsATouchback) {
    auto gs = kickFixture(/*withKick=*/false);
    FixedDiceRoller dice({6, 7, 1, 1});            // 3 - 6 = -3 ⇒ ven; Get the Ref
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld) << "touchback: míč dostane hráč, neleží na okraji";
    EXPECT_EQ(gs.getPlayer(gs.ball.carrierId).teamSide, TeamSide::HOME);
    EXPECT_LE(gs.ball.position.x, 12);
}

// ř. 277-278: „If the ball lands in an empty square it will bounce one more square.“
TEST(KickoffLanding, BallLandingInAnEmptySquareBouncesOnce) {
    auto gs = kickFixture();
    FixedDiceRoller dice(onThree(1, 1, {3}));      // (3,7) prázdné ⇒ odraz na východ
    aimAtThreeSeven();   // P407c
    resolveKickoff(gs, dice, nullptr);
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{4, 7}));
}

// ř. 280-282: „…scatters or BOUNCES off the pitch or into the kicking team's half … touchback“.
TEST(KickoffLanding, BounceIntoTheKickingHalfIsATouchback) {
    auto gs = kickFixture(/*withKick=*/false);
    gs.receiverSpeed = RosterSpeed::FAST;          // krátký kop na (7,7)
    playerAt(gs, {12, 7}).position = {2, 2};       // uvolní pole dopadu na LoS
    FixedDiceRoller dice({5, 3, 1, 1, 3});         // (12,7) prázdné ⇒ odraz na (13,7) = kopající půlka
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld) << "odraz do kopající poloviny je touchback";
    EXPECT_EQ(gs.getPlayer(gs.ball.carrierId).teamSide, TeamSide::HOME);
}

// ř. 281-283 „give the ball to any player in his team“ + No Hands ř. 8318-8320: „unable to …
// carry the ball“. Dřív touchback dostal nejbližší hráč k místu dopadu, i bez rukou.
TEST(KickoffLanding, TouchbackNeverGoesToAPlayerWithNoHands) {
    auto gs = kickFixture(/*withKick=*/false);
    gs.receiverSpeed = RosterSpeed::FAST;
    for (auto& p : gs.players)
        if (p.teamSide == TeamSide::HOME && p.isOnPitch() && p.position.x == 12)
            p.skills.add(SkillName::NoHands);
    FixedDiceRoller dice({6, 3, 1, 1});            // 7 + 6 = 13 ⇒ kopající půlka ⇒ touchback
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_FALSE(gs.getPlayer(gs.ball.carrierId).hasSkill(SkillName::NoHands));
}

// ř. 857-858: „Prone and Stunned players may never attempt to catch the ball.“ Míč na ležícím se
// odrazí; dřív na něm zůstal ležet.
TEST(KickoffLanding, BallLandingOnAProneReceiverBounces) {
    auto gs = kickFixture(/*withKick=*/false);
    playerAt(gs, {7, 7}).state = PlayerState::PRONE;
    FixedDiceRoller dice({4, 3, 1, 1, 3});         // 3 + 4 = (7,7) ⇒ odraz na (8,7)
    resolveKickoff(gs, dice, nullptr);
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{8, 7}));
}

// ř. 278-279: „If the ball lands on a square occupied by a player, the player must try to catch the
// ball.“ — kterýkoli hráč, i kopajícího týmu (po Blitz!). Dřív míč zůstal ležet pod ním.
TEST(KickoffLanding, KickingPlayerUnderTheBallMustTryToCatchIt) {
    auto gs = kickFixture(/*withKick=*/false);
    Player& away = playerAt(gs, {13, 10});
    away.position = {5, 7};
    FixedDiceRoller dice({2, 3, 1, 1, 6});         // 3 + 2 = (5,7); chytá na 6
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, away.id);
}

// P223. Diving Catch i u výkopu (ř. 8065-8066: "any pass, KICK OFF or crowd throw-in ... that would land
// in an empty square in one of his tackle zones"). (3,7) + 1 na V = prázdné (4,7); hráč přijímajících
// s Diving Catch na (4,8) chytá 6 ze svého pole. Stará mechanika: odraz D8 6 = JZ na (3,8).
TEST(KickoffLanding, DivingCatchCatchesAKickLandingNextToHim) {
    auto gs = kickFixture(/*withKick=*/false);
    Player& elf = playerAt(gs, {7, 7});
    elf.position = {4, 8};
    elf.skills.add(SkillName::DivingCatch);
    FixedDiceRoller dice({1, 3, 1, 1, 6});
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, elf.id);
    EXPECT_EQ(elf.position, (Position{4, 8})) << "\"without leaving his current square\" (ř. 8068)";
}

// P223, OPRAVENO 20.10.2026 (uživatel: „proč by automaticky volil použití diving catch, ať je touchback —
// tyto skilly nejsou povinné“). Jediný hráč s Diving Catch je KOPAJÍCÍ na lajně (13,7) vedle prázdného
// (12,7). Skokem by míč „dopadl“ na jeho pole v kopající polovině = touchback pro soupeře (ř. 8068,
// 280-283) ⇒ skill je volba („can attempt“, ř. 8065), kopající neskočí. Míč dopadne na (12,7) a odrazí
// se D8 7 = Z na (11,7), kde leží. Dřív: vynucený skok ⇒ touchback.
TEST(KickoffLanding, AKickingDivingCatchPlayerOnTheLineDoesNotDiveIntoATouchback) {
    auto gs = kickFixture(/*withKick=*/false);
    gs.receiverSpeed = RosterSpeed::FAST;          // krátký kop na (7,7)
    playerAt(gs, {12, 7}).position = {2, 2};       // uvolní pole dopadu na LoS
    playerAt(gs, {13, 7}).skills.add(SkillName::DivingCatch);
    FixedDiceRoller dice({5, 3, 1, 1, 7});
    std::vector<GameEvent> ev;
    resolveKickoff(gs, dice, &ev);
    EXPECT_FALSE(gs.ball.isHeld) << "žádný touchback";
    EXPECT_EQ(gs.ball.position, (Position{11, 7})) << "odraz z pole dopadu (12,7)";
    for (const GameEvent& e : ev)
        EXPECT_FALSE(e.type == GameEvent::Type::SKILL_USED && e.roll == static_cast<int>(SkillName::DivingCatch));
}

// P223 review LOW (30.10.2026): chybějící test — zrcadlo PHP `DivingCatchTest`. Strážní: chování C++
// bylo správné, test hlídá, aby zůstalo (mutace v evidence/noc_20261030/B_autor.md).

// ř. 8068-8069: „A failed catch will bounce from the Diving Catch player's square.“ Jako
// DivingCatchCatchesAKickLandingNextToHim, ale chytání 1 (u výkopu bez přehozu, ř. 1261-1263) a odraz
// D8 3 = V z (4,8) na (5,8). Odraz z pole dopadu (4,7) by dal (5,7).
TEST(KickoffLanding, FailedDivingCatchBouncesFromTheDivingCatchPlayersSquare) {
    auto gs = kickFixture(/*withKick=*/false);
    Player& elf = playerAt(gs, {7, 7});
    elf.position = {4, 8};
    elf.skills.add(SkillName::DivingCatch);
    ASSERT_EQ(gs.getPlayerAtPosition({5, 8}), nullptr);
    ASSERT_EQ(gs.getPlayerAtPosition({5, 7}), nullptr);
    FixedDiceRoller dice({1, 3, 1, 1, 1, 3});
    resolveKickoff(gs, dice, nullptr);
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{5, 8}));
    EXPECT_EQ(elf.position, (Position{4, 8})) << "ani při neúspěchu se hráč nepohne";
}

// ř. 1033-1035: „Play stops when both coaches have had eight turns each.“ Přijímající, kterému
// nezbývá kolo, už výkop nedostane (dřív se kopalo, házelo na tabulku a teprve pak skončil poločas).
TEST(KickoffHandler, NoKickoffWhenTheReceivingTeamHasNoTurnLeft) {
    auto gs = kickFixture();
    gs.homeTeam.turnNumber = 8;
    gs.awayTeam.turnNumber = 8;
    FixedDiceRoller dice({});
    EXPECT_NO_THROW(resolveKickoff(gs, dice, nullptr)) << "nekope se ⇒ žádná kostka";
    EXPECT_TRUE(checkHalfOver(gs));
}

// --- Výkopová tabulka (ř. 1265-1356) -----------------------------------------------------------

// Ž3. ř. 1284-1296: „If the receiving team has not yet taken a turn this half … both teams' turn
// markers are moved forward one space.“ Dřív se hnul jen přijímající.
TEST(KickoffTable, RiotBeforeTheFirstTurnMovesBothMarkersForward) {
    auto gs = kickFixture();
    FixedDiceRoller dice(onThree(1, 2, {3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.turnNumber, 2);          // přijímající: 1. kolo propadlo
    EXPECT_EQ(gs.awayTeam.turnNumber, 1);          // kopající taky
}

// ř. 1291-1296: „Otherwise roll a D6. On a 1-3, both teams' turn markers are moved forward one
// space. On a 4-6, both team's turn markers are moved back one space.“ Dřív bez D6, vždy zpět.
TEST(KickoffTable, RiotMidHalfRollsADieForBothMarkers) {
    auto gs = kickFixture();
    gs.homeTeam.turnNumber = 3;                    // přijímající odehrál 3 kola
    gs.awayTeam.turnNumber = 4;
    FixedDiceRoller dice(onThree(1, 2, {2, 3}));   // D6 = 2 ⇒ vpřed
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.turnNumber, 5);          // výkop ho posune na 4. kolo, Riot na 5.
    EXPECT_EQ(gs.awayTeam.turnNumber, 5);
}

// ř. 1285-1288: „If the receiving team's turn marker is on turn 7 for the half, both teams move
// their turn marker back one space.“
TEST(KickoffTable, RiotOnTurnSevenMovesBothMarkersBack) {
    auto gs = kickFixture();
    gs.homeTeam.turnNumber = 7;
    gs.awayTeam.turnNumber = 8;
    FixedDiceRoller dice(onThree(1, 2, {3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.turnNumber, 7);          // výkop 8, Riot zpět na 7
    EXPECT_EQ(gs.awayTeam.turnNumber, 7);
}

// Ž4/P90. ř. 1309-1314: „Each coach rolls a D3 … If both teams have the same score, then both teams
// get a re-roll.“ D6 4 a 3 jsou na D3 obě 2 ⇒ remíza. Dřív D6 (4 > 3) a při remíze nikdo.
TEST(KickoffTable, CheeringFansRollsD3AndATieRewardsBothTeams) {
    auto gs = kickFixture();
    const int home = gs.homeTeam.rerolls, away = gs.awayTeam.rerolls;
    FixedDiceRoller dice(onThree(3, 3, {4, 3, 3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.rerolls, home + 1);
    EXPECT_EQ(gs.awayTeam.rerolls, away + 1);
}

// Ž4/P90. ř. 1321-1326: „Each coach rolls a D3 … In case of a tie both teams get an extra team
// re-roll.“
TEST(KickoffTable, BrilliantCoachingRollsD3AndATieRewardsBothTeams) {
    auto gs = kickFixture();
    const int home = gs.homeTeam.rerolls, away = gs.awayTeam.rerolls;
    FixedDiceRoller dice(onThree(4, 4, {4, 3, 3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.rerolls, home + 1);
    EXPECT_EQ(gs.awayTeam.rerolls, away + 1);
}

// P91. ř. 1316-1320: „If the new Weather roll was a 'Nice' result, then a gentle gust of wind makes
// the ball scatter one extra square in a random direction before landing.“ Kick: 6 ⇒ 3 pole na
// (6,7); počasí 3+4 = Nice; poryv na východ ⇒ (7,7), kde stojí hloubkový hráč a chytá.
TEST(KickoffTable, ChangingWeatherToNiceBlowsTheBallOneMoreSquare) {
    auto gs = kickFixture();
    const int deep = playerAt(gs, {7, 7}).id;
    FixedDiceRoller dice({6, 3, 3, 4, 3, 4, 3, 6});
    aimAtThreeSeven();   // P407c
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.weather, Weather::NICE);
    ASSERT_TRUE(gs.ball.isHeld) << "poryv posunul míč na hráče, který ho chytil";
    EXPECT_EQ(gs.ball.carrierId, deep);
}

// Ž5. ř. 1302-1308: „Any one player on the receiving team who is NOT IN AN OPPOSING PLAYER'S TACKLE
// ZONE may be moved into the square where the ball will land.“ Nejbližší (7,7) je v zóně hosta.
TEST(KickoffTable, HighKickIgnoresPlayersInAnOpposingTacklezone) {
    auto gs = kickFixture();
    const int deep = playerAt(gs, {7, 7}).id;
    playerAt(gs, {13, 10}).position = {6, 6};      // host vedle hloubkového hráče
    FixedDiceRoller dice(onThree(2, 3, {6}));
    aimAtThreeSeven();   // P407c
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(deep).position, (Position{7, 7})) << "hráč v soupeřově TZ se nehýbe";
    const Player* under = gs.getPlayerAtPosition({3, 7});
    ASSERT_NE(under, nullptr) << "pod míč se postaví jiný, způsobilý hráč";
    EXPECT_EQ(under->teamSide, TeamSide::HOME);
}

// Ž6. ř. 1327-1333: „All of the players on the receiving team are allowed to move one square. This
// is a free move and may be made into any adjacent empty square, ignoring tackle zones.“ Dřív se
// všichni šoupli ke středu vlastní LoS. Volba AI: krok k místu dopadu (hloubkový hráč je v TZ hosta
// — volný krok ji ignoruje).
TEST(KickoffTable, QuickSnapIsAFreeStepTowardsTheBall) {
    auto gs = kickFixture();
    const int deep = playerAt(gs, {7, 7}).id;
    playerAt(gs, {13, 10}).position = {8, 8};
    FixedDiceRoller dice(onThree(4, 5, {3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(deep).position.distanceTo({3, 7}), 3) << "o jedno pole blíž k míči";
}

// Ž1. ř. 1334-1341: „The kicking team receives a free 'bonus' turn: however, players that are in an
// enemy tackle zone at the beginning of this free turn may not perform an Action.“ Míč je ve vzduchu
// (pořadí ř. 1242-1248: dopad až po vyřešení tabulky). Dřív se kopající jen šoupli o pole k LoS.
TEST(KickoffTable, BlitzGivesTheKickingTeamAFreeTurnBeforeTheBallLands) {
    auto gs = kickFixture();
    const int marked = playerAt(gs, {13, 7}).id;   // v zóně domácí LoS
    const int free = playerAt(gs, {18, 5}).id;
    FixedDiceRoller dice(onThree(4, 6, {3}));
    aimAtThreeSeven();   // P407c
    resolveKickoff(gs, dice, nullptr);

    ASSERT_EQ(gs.activeTeam, TeamSide::AWAY) << "na tahu je kopající tým";
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_FALSE(gs.ball.isOnPitch()) << "míč ještě letí";
    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    bool markedActs = false, freeActs = false;
    for (const auto& a : actions) {
        markedActs |= a.playerId == marked;
        freeActs |= a.playerId == free;
    }
    EXPECT_FALSE(markedActs) << "hráč v soupeřově TZ nesmí v bonusovém kole jednat";
    EXPECT_TRUE(freeActs);

    executeAction(gs, endTurn(), dice, nullptr);
    EXPECT_EQ(gs.activeTeam, TeamSide::HOME);
    EXPECT_EQ(gs.ball.position, (Position{4, 7})) << "po bonusovém kole míč dopadne a odrazí se";
    EXPECT_EQ(gs.homeTeam.turnNumber, 1) << "bonusové kolo nikomu nebere kolo";
    EXPECT_EQ(gs.awayTeam.turnNumber, 0);
}

// Ž2. ř. 1342-1350: „Each coach rolls a D6 … The fans of the team that rolls higher are the ones that
// threw the rock. … Decide randomly which player in the other team was hit … and roll for the effects
// of the injury straight away.“ Domácí 5 > hosté 2 ⇒ kámen jen na hosty; zranění 6+6 = Casualty.
// Dřív stun jednoho hráče z KAŽDÉHO týmu.
TEST(KickoffTable, ThrowARockHitsOnlyTheOtherTeamAndRollsForInjury) {
    auto gs = kickFixture();
    const int victim = firstOnPitch(gs, TeamSide::AWAY).id;   // náhodný výběr 2D6 (1,1) ⇒ první
    FixedDiceRoller dice(onThree(5, 6, {5, 2, 1, 1, 6, 6, 1, 1, 3, 3, 3}));
    resolveKickoff(gs, dice, nullptr);
    gs.forEachOnPitch(TeamSide::HOME, [](const Player& p) {
        EXPECT_EQ(p.state, PlayerState::STANDING) << "domácí fanoušci házeli — domácí nezasaženi";
    });
    EXPECT_FALSE(gs.getPlayer(victim).isOnPitch()) << "zranění 12 = Casualty, ne jen stun";
}

// Ž7. ř. 1351-1356: „Both coaches roll a D6 for each opposing player ON THE PITCH … If a roll is 6 or
// more … the player is Stunned“. Dřív se házelo jen za stojící.
TEST(KickoffTable, PitchInvasionAlsoHitsPlayersOnTheGround) {
    auto gs = kickFixture();
    Player& down = playerAt(gs, {9, 5});
    down.state = PlayerState::PRONE;
    FixedDiceRoller dice(onThree(6, 6, std::vector<int>(40, 6)));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(down.state, PlayerState::STUNNED);
}

// Ž7. ř. 1353-1355: „…the player is Stunned (players with the Ball & Chain skill are KO'd)“.
TEST(KickoffTable, PitchInvasionKnocksOutBallAndChain) {
    auto gs = kickFixture();
    Player& bc = playerAt(gs, {9, 9});
    bc.skills.add(SkillName::BallAndChain);
    FixedDiceRoller dice(onThree(6, 6, std::vector<int>(40, 6)));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(bc.state, PlayerState::KO);
    EXPECT_FALSE(bc.isOnPitch());
}

// ř. 703-708: „All face-down players are turned face up at the end of their team's next turn …
// a player may not turn face up on the turn they are Stunned.“ Omráčený při výkopu (mimo kolo)
// vstane na konci PRVNÍHO kola svého týmu. Dřív přijímající ležel o kolo déle.
TEST(KickoffTable, ReceiverStunnedAtTheKickoffTurnsFaceUpAfterHisFirstTurn) {
    auto gs = kickFixture();
    const int id = playerAt(gs, {7, 7}).id;
    FixedDiceRoller dice(onThree(6, 6, std::vector<int>(40, 6)));
    resolveKickoff(gs, dice, nullptr);
    ASSERT_EQ(gs.getPlayer(id).state, PlayerState::STUNNED);
    ASSERT_EQ(gs.activeTeam, TeamSide::HOME);
    executeAction(gs, endTurn(), dice, nullptr);
    EXPECT_EQ(gs.getPlayer(id).state, PlayerState::PRONE);
}

// --- Kick-Off Return ve skutečné hře (P122 + P125) ---------------------------------------------
// ř. 8249-8256. `buildTeam` dává KOR jednomu hráči (P125); do 02.10. ho výkop ve hře nikdy nepoužil,
// protože hry běžely na `simpleKickoff`. Tady jde výkop přes `simulateGame` a pozoruje se první
// rozhodnutí přijímajícího týmu: hráč s KOR už nestojí tam, kam ho postavila sestava.
TEST(KickOffReturn, MovesInARealGame) {
    const TeamRoster* dwarf = getDevelopedRoster("dwarf", 1200);
    const TeamRoster* elf = getDevelopedRoster("wood-elf", 1200);
    ASSERT_NE(dwarf, nullptr);
    ASSERT_NE(elf, nullptr);

    int games = 0, moved = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        DiceRoller dice(seed);
        bool seen = false;
        auto observe = [&](const GameState& s) {
            const TeamSide recv = opponent(s.kickingTeam);
            if (!seen && s.half == 1 && s.activeTeam == recv) {
                seen = true;
                GameState setup;                       // kde ho sestava postavila
                setupHalf(setup, *dwarf, *elf, s.kickingTeam);
                setup.forEachOnPitch(recv, [&](const Player& p) {
                    if (!p.hasSkill(SkillName::KickOffReturn)) return;
                    ++games;
                    if (s.getPlayer(p.id).position != p.position) ++moved;
                });
            }
            return greedyPolicy(s, dice);
        };
        simulateGame(*dwarf, *elf, observe, observe, dice);
    }
    ASSERT_EQ(games, 20) << "každá sestava má právě jednoho nositele KOR (P125)";
    EXPECT_GE(moved, 10) << "KOR se ve hře použil jen " << moved << "× z " << games;
}

// ===========================================================================
// REVIEW VÝKOPU (02.10.2026) — evidence/kickoff_review_opravy_20261002.md
// ===========================================================================

// Položka 1. Bonusové kolo Blitz! (ř. 1334-1341) je samostatné kolo kopajícího týmu. Po TD kope
// skórující tým a jeho `turnNumber` se výkopem nemění ⇒ hranice záznamu kol podle (tým, číslo kola)
// ho slila s kolem, ve kterém padl TD. Hledá se hra, kde po TD padl Blitz! (politika ho vidí jako
// tah s `kickoffBallInAir` a nenulovým skóre), a pro každé takové kolo musí v záznamu být vlastní
// řádek s `kickoffBallInAir`.
TEST(KickoffTurnLog, BlitzAfterATouchdownGetsItsOwnTurnLog) {
    struct Key { int half, home, away; };
    int checked = 0;
    for (uint32_t seed = 1; seed <= 300 && checked < 2; ++seed) {
        DiceRoller dice(seed);
        std::vector<Key> blitzTurns;
        auto observe = [&](const GameState& s) {
            if (s.kickoffBallInAir && s.homeTeam.score + s.awayTeam.score > 0) {
                const Key k{s.half, s.homeTeam.score, s.awayTeam.score};
                bool known = false;
                for (const auto& b : blitzTurns)
                    known |= b.half == k.half && b.home == k.home && b.away == k.away;
                if (!known) blitzTurns.push_back(k);
            }
            return greedyPolicy(s, dice);
        };
        const LoggedGameResult lg =
            simulateGameLogged(getHumanRoster(), getOrcRoster(), observe, observe, dice);
        for (const auto& b : blitzTurns) {
            bool logged = false;
            for (const auto& t : lg.turnLogs)
                logged |= t.kickoffBallInAir && t.half == b.half && t.homeScore == b.home &&
                          t.awayScore == b.away;
            EXPECT_TRUE(logged) << "seed " << seed << ": Blitz! po TD (" << b.home << ":" << b.away
                                << ", poločas " << b.half << ") nemá vlastní záznam kola";
            ++checked;
        }
    }
    ASSERT_GE(checked, 1) << "fixtura: v hledaných hrách nepadl Blitz! po TD";
}

// Položka 2. FAQ ř. 9315-9317: „any event that causes the ball to go out of bounds or over the line
// of scrimmage during a kick-off results in a touchback.“ Poryv „Nice“ (ř. 1318-1320) míč, který už
// je mimo hřiště, nevrací zpět. Bez Kick: (3,7) - 4 = (-1,7) ⇒ mimo; tabulka 3+4, počasí 3+4 = Nice;
// dřív poryv D8 3 vrátil míč na (0,7) a ten se odrazil (D8 3) na (1,7) — touchback zmizel.
TEST(KickoffTable, NiceGustDoesNotBringAKickOffThePitchBackIn) {
    auto gs = kickFixture(/*withKick=*/false);
    FixedDiceRoller dice({4, 7, 3, 4, 3, 4, 3, 3, 3});
    resolveKickoff(gs, dice, nullptr);
    ASSERT_EQ(gs.weather, Weather::NICE);
    ASSERT_TRUE(gs.ball.isHeld) << "míč mimo hřiště = touchback, poryv ho nevrací";
    EXPECT_EQ(gs.getPlayer(gs.ball.carrierId).teamSide, TeamSide::HOME);
}

// Táž věta FAQ, „over the line of scrimmage“: krátký kop (7,7) + 6 na východ = (13,7), kopající
// polovina; poryv na západ by ho vrátil na (12,7) k domácímu na LoS.
TEST(KickoffTable, NiceGustDoesNotBringAKickBackOverTheLineOfScrimmage) {
    auto gs = kickFixture(/*withKick=*/false);
    gs.receiverSpeed = RosterSpeed::FAST;
    const int los = playerAt(gs, {12, 7}).id;
    FixedDiceRoller dice({6, 3, 3, 4, 3, 4, 7, 6, 6});
    resolveKickoff(gs, dice, nullptr);
    ASSERT_EQ(gs.weather, Weather::NICE);
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_NE(gs.ball.carrierId, los) << "touchback dostane nejhlubší hráč, ne ten na LoS pod poryvem";
}

// Položka 4. ř. 997-1004 „Scoring in the opponent's turn“: „If one of your players is holding the
// ball in the opposing team's End Zone at any point during your opponent's turn then your team
// scores a touchdown immediately, but MUST MOVE THEIR TURN MARKER one space along the Turn track“.
// Po Blitz! chytí kopající hráč v koncové zóně přijímajících míč, který teprve dopadá: skóruje
// kopající ⇒ značku posouvá ON. Přijímající své kolo nezačal (míč dopadl před ním), takže o něj
// nepřijde. Dřív: přijímajícímu kolo propadlo a kopající značku neposunul.
TEST(KickoffTable, KickingTeamScoringOnTheBlitzLandingMovesItsOwnTurnMarker) {
    auto gs = kickFixture(/*withKick=*/false);
    FixedDiceRoller dice({3, 7, 4, 6, 6});         // (3,7) - 3 = (0,7); Blitz!; chytá na 6
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.kickoffBallInAir);
    Player& runner = playerAt(gs, {18, 5});
    runner.position = {0, 7};                      // doběhl v bonusovém kole pod míč
    executeAction(gs, endTurn(), dice, nullptr);
    ASSERT_EQ(gs.phase, GamePhase::TOUCHDOWN);
    ASSERT_EQ(gs.awayTeam.score, 1);
    EXPECT_EQ(gs.awayTeam.turnNumber, 1) << "skórující (kopající) tým posouvá značku";
    EXPECT_EQ(gs.homeTeam.turnNumber, 0) << "přijímající své první kolo ještě neodehrál";
}

// Druhé review 02.10., V1. ř. 997-1004 posouvá značku jen tomu, kdo skóruje V SOUPEŘOVĚ kole. Tým,
// který udělal turnover a pak skóroval (nezvednutý míč odskočil spoluhráči v zóně), skóroval ve
// SVÉM kole: značka se mu nehýbe a soupeř, jehož kolo turnover jen ohlásil, ho nezačal ⇒ o něj
// nepřijde. Dřív se rozhodovalo podle `activeTeam` PO turnoveru: skórující dostal kolo navíc
// a soupeř jedno ztratil.
TEST(KickoffTable, TeamScoringAfterItsOwnTurnoverKeepsBothTurnMarkers) {
    auto gs = kickFixture(/*withKick=*/false);
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::AWAY;                // AWAY ve 4. kole, HOME má 4 odehraná
    gs.homeTeam.turnNumber = 4;
    gs.awayTeam.turnNumber = 4;
    gs.awayTeam.rerolls = 0;
    Player& lifter = playerAt(gs, {18, 5});
    Player& catcher = playerAt(gs, {18, 9});
    for (Player* p : {&lifter, &catcher}) {
        p->skills.remove(SkillName::SureHands);
        p->skills.remove(SkillName::Pro);
    }
    lifter.position = {1, 7};
    catcher.position = {0, 8};                     // v koncové zóně domácích
    gs.ball = BallState::onGround({0, 7});

    FixedDiceRoller dice({1, 5, 6});               // zvednutí 1 ⇒ turnover; odraz 5 = J ⇒ (0,8); chytá 6
    executeAction(gs, Action{ActionType::MOVE, lifter.id, -1, {0, 7}}, dice, nullptr);
    ASSERT_EQ(gs.phase, GamePhase::TOUCHDOWN);
    ASSERT_EQ(gs.ball.carrierId, catcher.id);
    ASSERT_EQ(gs.awayTeam.score, 1);
    EXPECT_EQ(gs.awayTeam.turnNumber, 4) << "skóroval ve svém kole ⇒ značka se nehýbe";
    EXPECT_EQ(gs.homeTeam.turnNumber, 4) << "HOME své 5. kolo nezačal";

    // Následující výkop (jako simulateGame): kope skórující AWAY, HOME začíná své 5. kolo.
    gs.kickingTeam = TeamSide::AWAY;
    setupDrive(gs, getHumanRoster(), getHumanRoster(), gs.kickingTeam);
    for (auto& p : gs.players) {                   // jako kickFixture(false): bez Kick a Kick-Off Return
        p.skills.remove(SkillName::Kick);
        p.skills.remove(SkillName::KickOffReturn);
    }
    FixedDiceRoller kick({6, 7, 1, 1});            // 3 - 6 = -3 ⇒ touchback; Get the Ref
    resolveKickoff(gs, kick, nullptr);
    EXPECT_EQ(gs.homeTeam.turnNumber, 5) << "přijímající hraje své 5. kolo, žádné nepropadlo";
    EXPECT_EQ(gs.awayTeam.turnNumber, 4) << "AWAY má po svém 4. kole další řádné kolo 5.";
}

// Položka 5. Nová sestava (po TD i o poločase) začíná bez míče ve vzduchu: zbytek bonusového kola
// Blitz! (např. poločas skončil dřív, než míč dopadl) nesmí přežít do dalšího výkopu.
TEST(KickoffHandler, SetupClearsABallStillInTheAirFromBlitz) {
    for (bool newHalf : {false, true}) {
        auto gs = kickFixture();
        gs.kickoffBallInAir = true;
        gs.kickoffLanding = {5, 5};
        if (newHalf) setupHalf(gs, getHumanRoster(), getHumanRoster(), TeamSide::HOME);
        else setupDrive(gs, getHumanRoster(), getHumanRoster(), TeamSide::HOME);
        EXPECT_FALSE(gs.kickoffBallInAir) << (newHalf ? "setupHalf" : "setupDrive");
        EXPECT_EQ(gs.kickoffLanding, (Position{-1, -1})) << (newHalf ? "setupHalf" : "setupDrive");
    }
}

// Položka 8. ř. 703-708: „All face-down players are turned face up at the end of their team's next
// turn … a player may not turn face up on the turn they are Stunned.“ Pitch Invasion (všechny D6 = 6)
// omráčí oba týmy MIMO kolo: přijímající vstanou na konci svého prvního kola, kopající na konci
// svého prvního kola — ne dřív (konec kola přijímajících) a ne později.
TEST(KickoffTable, PitchInvasionStunnedPlayersOfBothTeamsTurnFaceUpAfterTheirOwnNextTurn) {
    auto gs = kickFixture();
    const int recv = playerAt(gs, {7, 7}).id;
    const int kick = playerAt(gs, {18, 5}).id;
    FixedDiceRoller dice(onThree(6, 6, std::vector<int>(40, 6)));
    resolveKickoff(gs, dice, nullptr);
    ASSERT_EQ(gs.getPlayer(recv).state, PlayerState::STUNNED);
    ASSERT_EQ(gs.getPlayer(kick).state, PlayerState::STUNNED);
    EXPECT_TRUE(gs.getPlayer(kick).stunnedThisTurn) << "omráčen teď — stejně jako po hodu na zranění";

    executeAction(gs, endTurn(), dice, nullptr);   // konec 1. kola přijímajících
    EXPECT_EQ(gs.getPlayer(recv).state, PlayerState::PRONE);
    EXPECT_EQ(gs.getPlayer(kick).state, PlayerState::STUNNED) << "kopající ještě své kolo neměl";

    executeAction(gs, endTurn(), dice, nullptr);   // konec 1. kola kopajících
    EXPECT_EQ(gs.getPlayer(kick).state, PlayerState::PRONE);
}

// Položka 9. Touchback, když přijímající nemá nikoho stojícího s rukama: míč jde na zem doprostřed
// jejich poloviny (6,7). Leží-li tam hráč, míč pod ním zůstat nesmí (ř. 857-858: ležící nechytá ⇒
// odraz). Dřív zůstal míč ležet pod ním.
TEST(KickoffLanding, TouchbackFallbackSquareOccupiedByAPronePlayerBounces) {
    auto gs = kickFixture(/*withKick=*/false);
    playerAt(gs, {7, 7}).position = {6, 7};
    for (auto& p : gs.players)
        if (p.teamSide == TeamSide::HOME && p.isOnPitch()) p.state = PlayerState::PRONE;
    FixedDiceRoller dice({6, 7, 1, 1, 1});         // (3,7) - 6 ⇒ mimo hřiště ⇒ touchback; odraz na sever
    resolveKickoff(gs, dice, nullptr);
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.getPlayerAtPosition(gs.ball.position), nullptr) << "míč nesmí ležet pod hráčem";
    EXPECT_EQ(gs.ball.position, (Position{6, 6}));
}

// ===========================================================================
// Pokrytí pravidel výkopu, která dosud žádný test nehlídal (review 02.10.2026). Každý test má
// pozitivní kontrolu — mutaci kódu, na které spadne (evidence/kickoff_review_opravy_20261002.md).
// ===========================================================================

// ř. 280-283: „If the ball scatters or BOUNCES off the pitch … touchback“. (3,7) - 3 = (0,7), prázdné
// ⇒ odraz na západ mimo hřiště ⇒ touchback (žádné vhazování z davu, žádná další kostka).
TEST(KickoffLanding, BounceOffThePitchIsATouchback) {
    auto gs = kickFixture(/*withKick=*/false);
    FixedDiceRoller dice({3, 7, 1, 1, 7});
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld) << "odraz z hřiště = touchback";
    EXPECT_EQ(gs.getPlayer(gs.ball.carrierId).teamSide, TeamSide::HOME);
    EXPECT_EQ(dice.remaining(), 0u);
}

// FAQ ř. 9315-9318: „If a player fails to catch a ball from a kick-off, and the ball bounces over the
// line of scrimmage, is it a touchback? A. Yes“. Krátký kop (7,7) + 5 na východ = (12,7) na hráče
// na LoS; chytání 1 ⇒ odraz na východ (13,7) = kopající polovina.
TEST(KickoffLanding, FailedCatchBouncingOverTheLineOfScrimmageIsATouchback) {
    auto gs = kickFixture(/*withKick=*/false);
    gs.receiverSpeed = RosterSpeed::FAST;
    const int los = playerAt(gs, {12, 7}).id;
    FixedDiceRoller dice({5, 3, 1, 1, 1, 3});
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld) << "odraz přes LoS po nechyceném míči = touchback";
    EXPECT_EQ(gs.getPlayer(gs.ball.carrierId).teamSide, TeamSide::HOME);
    EXPECT_NE(gs.ball.carrierId, los);
    EXPECT_EQ(dice.remaining(), 0u);
}

namespace {
// Blitz! s míčem nad (3,7) (Kick, D6 1 ⇒ 0 polí). Volný hostující hráč (18,5) se postaví vedle
// domácího (11,4) — jeho akce v bonusovém kole pak začíná uhýbáním z tacklezóny.
struct BlitzDodge {
    GameState gs;
    int runner = -1;
};
BlitzDodge blitzWithADodgeAhead(FixedDiceRoller& dice) {
    BlitzDodge b{kickFixture(), -1};
    aimAtThreeSeven();   // P407c
    resolveKickoff(b.gs, dice, nullptr);
    Player& r = playerAt(b.gs, {18, 5});
    r.skills.remove(SkillName::Dodge);
    r.skills.remove(SkillName::SureFeet);
    r.position = {12, 3};
    b.runner = r.id;
    return b;
}
Action moveTo(int id, Position to) { return Action{ActionType::MOVE, id, -1, to}; }
}  // namespace

// ř. 1339-1341: „If any player suffers a turnover then the bonus turn ends.“ + pořadí ř. 1242-1248:
// teprve pak míč dopadne. Uhýbání 1, bez přehozů ⇒ turnover; brnění 1+1; dopad (3,7) ⇒ odraz (4,7).
TEST(KickoffTable, TurnoverEndsTheBlitzBonusTurnAndTheBallLands) {
    FixedDiceRoller dice(onThree(4, 6, {1, 1, 1, 3}));
    auto b = blitzWithADodgeAhead(dice);
    b.gs.awayTeam.rerolls = 0;
    executeAction(b.gs, moveTo(b.runner, {13, 2}), dice, nullptr);
    EXPECT_EQ(b.gs.getPlayer(b.runner).state, PlayerState::PRONE);
    EXPECT_EQ(b.gs.activeTeam, TeamSide::HOME) << "turnover ukončil bonusové kolo";
    EXPECT_FALSE(b.gs.kickoffBallInAir);
    EXPECT_EQ(b.gs.ball.position, (Position{4, 7})) << "míč dopadl a odrazil se";
    EXPECT_EQ(b.gs.homeTeam.turnNumber, 1);
    EXPECT_EQ(dice.remaining(), 0u);
}

// ř. 1338-1339: „The kicking team may use team re-rolls during a Blitz.“ Uhýbání 1, přehoz 6.
TEST(KickoffTable, KickingTeamMayUseATeamRerollDuringTheBlitz) {
    FixedDiceRoller dice(onThree(4, 6, {1, 6}));
    auto b = blitzWithADodgeAhead(dice);
    b.gs.awayTeam.rerolls = 1;
    executeAction(b.gs, moveTo(b.runner, {13, 2}), dice, nullptr);
    EXPECT_EQ(b.gs.getPlayer(b.runner).position, (Position{13, 2}));
    EXPECT_EQ(b.gs.getPlayer(b.runner).state, PlayerState::STANDING);
    EXPECT_EQ(b.gs.awayTeam.rerolls, 0) << "týmový přehoz použit";
    EXPECT_EQ(b.gs.activeTeam, TeamSide::AWAY) << "bonusové kolo pokračuje";
    EXPECT_TRUE(b.gs.kickoffBallInAir);
}

// ř. 703-708: omráčený se otočí „at the end of their team's NEXT turn … may not turn face up on the
// turn they are Stunned“. Kopající omráčený v bonusovém kole (uhýbání 1, brnění 6+6, zranění 1+1)
// leží přes konec bonusového kola i kola přijímajících a otočí se na konci svého prvního řádného kola.
TEST(KickoffTable, KickingPlayerStunnedInTheBlitzTurnsFaceUpAfterHisNextNormalTurn) {
    FixedDiceRoller dice(onThree(4, 6, {1, 6, 6, 1, 1, 3}));
    auto b = blitzWithADodgeAhead(dice);
    b.gs.awayTeam.rerolls = 0;
    executeAction(b.gs, moveTo(b.runner, {13, 2}), dice, nullptr);
    ASSERT_EQ(b.gs.activeTeam, TeamSide::HOME);
    EXPECT_EQ(b.gs.getPlayer(b.runner).state, PlayerState::STUNNED) << "konec bonusového kola";
    executeAction(b.gs, endTurn(), dice, nullptr);
    EXPECT_EQ(b.gs.getPlayer(b.runner).state, PlayerState::STUNNED) << "konec kola přijímajících";
    executeAction(b.gs, endTurn(), dice, nullptr);
    EXPECT_EQ(b.gs.getPlayer(b.runner).state, PlayerState::PRONE) << "konec 1. řádného kola kopajících";
}

// ř. 1291-1296: „On a 4-6, both team's turn markers are moved back one space.“
TEST(KickoffTable, RiotMidHalfOnFourToSixMovesBothMarkersBack) {
    auto gs = kickFixture();
    gs.homeTeam.turnNumber = 3;
    gs.awayTeam.turnNumber = 4;
    FixedDiceRoller dice(onThree(1, 2, {5, 3}));   // D6 = 5 ⇒ zpět
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.turnNumber, 3);          // výkop ho posune na 4. kolo, Riot zpět na 3.
    EXPECT_EQ(gs.awayTeam.turnNumber, 3);
}

// ř. 1345-1347: „The fans of the team that rolls higher are the ones that threw the rock. In the case
// of a tie a rock is thrown at each team!“ D6 3 : 3 ⇒ kámen na oba; výběr 1+1 ⇒ první hráč; zranění
// 1+1 = Stunned.
TEST(KickoffTable, ThrowARockTieHitsBothTeams) {
    auto gs = kickFixture();
    const int away = firstOnPitch(gs, TeamSide::AWAY).id;
    const int home = firstOnPitch(gs, TeamSide::HOME).id;
    FixedDiceRoller dice(onThree(5, 6, {3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(away).state, PlayerState::STUNNED);
    EXPECT_EQ(gs.getPlayer(home).state, PlayerState::STUNNED);
    EXPECT_EQ(dice.remaining(), 0u);
}

namespace {
std::vector<Position> homePositions(const GameState& gs) {
    std::vector<Position> v;
    gs.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { v.push_back(p.position); });
    return v;
}
}  // namespace

// ř. 1305-1308: High Kick jen „as long as the square is unoccupied“. (3,7) + 4 = (7,7), kde stojí
// hloubkový hráč ⇒ nikdo se nepřesouvá, chytá ten, kdo tam stojí.
TEST(KickoffTable, HighKickDoesNothingWhenTheLandingSquareIsOccupied) {
    auto gs = kickFixture(/*withKick=*/false);
    const int deep = playerAt(gs, {7, 7}).id;
    const auto before = homePositions(gs);
    FixedDiceRoller dice({4, 3, 2, 3, 6});
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(homePositions(gs), before);
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, deep);
}

// High Kick: hráč se staví „into the square where the ball will land“ — míč mířící mimo hřiště
// (touchback) žádné takové pole nemá ⇒ nikdo se nehýbe.
TEST(KickoffTable, HighKickDoesNothingWhenTheKickIsATouchback) {
    auto gs = kickFixture(/*withKick=*/false);
    const auto before = homePositions(gs);
    FixedDiceRoller dice({6, 7, 2, 3});
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(homePositions(gs), before);
    ASSERT_TRUE(gs.ball.isHeld) << "touchback";
}

// ř. 1033-1035: „Play stops when both coaches have had eight turns each.“ Na úrovni simulateGame:
// když TD padne, až přijímající nemá kolo, výkop se nekoná — během výkopu, kdy přijímající nemá
// kolo, se nesmí hodit žádná kostka. Pozorováno kostkou, která vidí stav hry (politika dostává
// referenci na skutečný stav). Pozitivní kontrola: alespoň jedna hra s TD v posledním kole.
TEST(KickoffHandler, NoKickoffWithoutATurnLeftInARealGame) {
    struct WatchDice : DiceRollerBase {
        DiceRoller inner;
        const GameState* st = nullptr;
        int illegal = 0;
        explicit WatchDice(uint32_t seed) : inner(seed) {}
        void check() {
            if (st && st->kickoffInProgress &&
                st->getTeamState(opponent(st->kickingTeam)).turnNumber > 8) ++illegal;
        }
        int rollD6() override { check(); return inner.rollD6(); }
        int rollD8() override { check(); return inner.rollD8(); }
    };
    int lastTurnTds = 0;
    for (uint32_t seed = 1; seed <= 200 && lastTurnTds < 1; ++seed) {
        WatchDice dice(seed);
        int lastHalf = 0, lastActiveTurn = 0, lastOppTurn = 0, lastScore = 0;
        auto lastTurnTd = [&](int scoreNow) {
            return lastActiveTurn == 8 && lastOppTurn == 8 && scoreNow > lastScore;
        };
        auto observe = [&](const GameState& s) {
            dice.st = &s;
            const int score = s.homeTeam.score + s.awayTeam.score;
            if (lastHalf == 1 && s.half == 2 && lastTurnTd(score)) ++lastTurnTds;
            lastHalf = s.half;
            lastActiveTurn = s.getTeamState(s.activeTeam).turnNumber;
            lastOppTurn = s.getTeamState(opponent(s.activeTeam)).turnNumber;
            lastScore = score;
            return greedyPolicy(s, dice);
        };
        const GameResult r = simulateGame(getHumanRoster(), getOrcRoster(), observe, observe, dice);
        if (lastHalf == 2 && lastTurnTd(r.homeScore + r.awayScore)) ++lastTurnTds;
        EXPECT_EQ(dice.illegal, 0) << "seed " << seed << ": výkop házel, ač přijímající nemá kolo";
    }
    ASSERT_GE(lastTurnTds, 1) << "fixtura: žádný TD v posledním kole poločasu";
}

// #6 (uživatel 02.10.: „KO mezi poločasy má házet jednou“). Ř. 1007-1012: „After a touchdown has
// been scored, and at the start of the second half, play is restarted … Before the kick-off however
// each coach should roll one D6 for each KO'd player“. TD v posledním kole přijímajícího ⇒ výkop se
// nekoná (ř. 1033-1035), další výkop je až na začátku 2. poločasu ⇒ každý KO hráč hází mezi TD a
// výkopem 2. poločasu PRÁVĚ JEDNOU. Měří se všechny kostky mimo výkop od TD do výkopu 2. poločasu
// (setupDrive / setupHalf nehází nic jiného než návrat z KO a Sweltering Heat ⇒ hry s horkem se
// přeskakují). Počet KO hráčů se čte při první takové kostce (ještě před prvním návratem).
TEST(KickoffHandler, KoPlayerRollsOnceToRecoverBetweenHalvesAfterALastTurnTouchdown) {
    struct WatchDice : DiceRollerBase {
        DiceRoller inner;
        const GameState* st = nullptr;
        int windowRolls = 0, koAtWindow = -1;
        bool heat = false;
        explicit WatchDice(uint32_t seed) : inner(seed) {}
        void check() {
            if (!st || st->kickoffInProgress) return;
            if (st->phase != GamePhase::TOUCHDOWN && st->phase != GamePhase::HALF_TIME) return;
            if (koAtWindow < 0) {
                koAtWindow = 0;
                for (const auto& p : st->players) koAtWindow += p.state == PlayerState::KO;
            }
            heat = heat || st->weather == Weather::SWELTERING_HEAT;
            ++windowRolls;
        }
        int rollD6() override { check(); return inner.rollD6(); }
        int rollD8() override { check(); return inner.rollD8(); }
    };
    int checked = 0;
    for (uint32_t seed = 1; seed <= 400 && checked < 2; ++seed) {
        WatchDice dice(seed);
        int lastHalf = 0, lastActiveTurn = 0, lastOppTurn = 0, lastScore = 0;
        auto observe = [&](const GameState& s) {
            dice.st = &s;
            const int score = s.homeTeam.score + s.awayTeam.score;
            if (lastHalf == 1 && s.half == 2 && lastActiveTurn == 8 && lastOppTurn == 8 &&
                score > lastScore && !dice.heat && dice.koAtWindow > 0) {
                EXPECT_EQ(dice.windowRolls, dice.koAtWindow)
                    << "seed " << seed << ": " << dice.koAtWindow << " KO hráčů, ale "
                    << dice.windowRolls << " hodů na návrat mezi TD a výkopem 2. poločasu";
                ++checked;
            }
            if (s.half == 1) { dice.windowRolls = 0; dice.koAtWindow = -1; dice.heat = false; }
            lastHalf = s.half;
            lastActiveTurn = s.getTeamState(s.activeTeam).turnNumber;
            lastOppTurn = s.getTeamState(opponent(s.activeTeam)).turnNumber;
            lastScore = score;
            return greedyPolicy(s, dice);
        };
        simulateGame(getHumanRoster(), getOrcRoster(), observe, observe, dice);
    }
    ASSERT_GE(checked, 1) << "fixtura: žádný TD v posledním kole 1. poločasu s KO hráčem";
}

// #7 (uživatel 02.10.): Kick-Off Return (ř. 8249-8256) je pohyb během výkopu, kdy se neuhýbá ⇒
// hráč z pole v soupeřově tacklezóně NEODCHÁZÍ (vstoupit smí, pak stojí) a cestou dává přednost
// polím mimo tacklezóny („člověk by nešel zbytečně přes pole s dodge“). Dřív šel nenasytně
// k míči přes jakákoli pole. Fixtura: HOME kope, AWAY přijímá (LoS x=13), na hřišti jen hráči,
// které test postaví; kop bez Kick: (18,7) + D6 5 × D8 7 (západ) = (13,7) — dopad na LoS přijímajících.
namespace {
GameState korLosFixture() {
    GameState gs;
    // P163: kope HOME. Dřív `gs.kickingTeam = HOME` + setupHalf s výchozím AWAY, které pole nepřepsalo
    // (fixtura stála na té vadě; hráče stejně sundá z hřiště níž, rozestavení nehraje roli).
    setupHalf(gs, getHumanRoster(), getHumanRoster(), TeamSide::HOME);
    gs.receiverSpeed = RosterSpeed::FAST;   // kop na (18,7)
    for (auto& p : gs.players) {
        p.skills.remove(SkillName::KickOffReturn);
        p.skills.remove(SkillName::Kick);
        if (p.isOnPitch()) { p.setState(PlayerState::OFF_PITCH); p.position = {-1, -1}; }
    }
    return gs;
}
int putOn(GameState& gs, TeamSide side, Position at) {
    for (auto& p : gs.players)
        if (p.teamSide == side && !p.isOnPitch() && p.state == PlayerState::OFF_PITCH) {
            p.setState(PlayerState::STANDING);
            p.position = at;
            return p.id;
        }
    return -1;
}
// D6 5, D8 7 ⇒ dopad (13,7); tabulka 1+1 (Get the Ref, bez účinku); odraz D8 1 (sever) a rezerva.
std::vector<int> korLosDice() { return {5, 7, 1, 1, 1, 3, 3, 3, 3, 3, 3, 3, 3}; }
Position korEnd(const std::vector<GameEvent>& ev, Position from) {
    const int i = indexOf(ev, GameEvent::Type::SKILL_USED, static_cast<int>(SkillName::KickOffReturn));
    return i < 0 ? from : ev[i].to;
}
}  // namespace

TEST(KickOffReturn, StopsOnTheFirstSquareInAnOpposingTacklezone) {
    auto gs = korLosFixture();
    for (int y : {5, 7}) putOn(gs, TeamSide::HOME, {12, static_cast<int8_t>(y)});   // TZ (13,4..8)
    const int kor = putOn(gs, TeamSide::AWAY, {14, 4});
    gs.getPlayer(kor).skills.add(SkillName::KickOffReturn);
    // Řada y=5 je kromě (13,5) v tacklezóně zatarasená vlastními hráči ⇒ na vzdálenost 2 od míče
    // se dostane jen přes (13,5); obchvat (16,4)-(17,5)-(16,6) končí na vzdálenosti 3.
    for (int x : {14, 15, 16}) putOn(gs, TeamSide::AWAY, {static_cast<int8_t>(x), 5});
    ASSERT_GT(countTacklezones(gs, {13, 5}, TeamSide::AWAY), 0);
    ASSERT_EQ(countTacklezones(gs, {14, 4}, TeamSide::AWAY), 0);
    std::vector<GameEvent> ev;
    FixedDiceRoller dice(korLosDice());
    resolveKickoff(gs, dice, &ev);
    ASSERT_EQ(ev.front().to, (Position{13, 7})) << "fixtura: dopad na LoS přijímajících";
    EXPECT_EQ(korEnd(ev, {14, 4}), (Position{13, 5}))
        << "vstoupil do tacklezóny na (13,5) ⇒ tam stojí; odejít z ní by znamenalo uhýbat";
}

TEST(KickOffReturn, PrefersAnEquallyGoodSquareOutsideTacklezones) {
    auto gs = korLosFixture();
    for (int y : {5, 7}) putOn(gs, TeamSide::HOME, {12, static_cast<int8_t>(y)});   // TZ (13,4..8)
    const int kor = putOn(gs, TeamSide::AWAY, {16, 3});
    gs.getPlayer(kor).skills.add(SkillName::KickOffReturn);
    // Na 3 pole se k míči (13,7) dostane nejblíž na vzdálenost 1: (13,6) v tacklezóně, nebo (14,6)
    // mimo ni — stejně daleko i stejně dlouhou cestou. Má zvolit pole bez tacklezóny.
    ASSERT_GT(countTacklezones(gs, {13, 6}, TeamSide::AWAY), 0);
    ASSERT_EQ(countTacklezones(gs, {14, 6}, TeamSide::AWAY), 0);
    std::vector<GameEvent> ev;
    FixedDiceRoller dice(korLosDice());
    resolveKickoff(gs, dice, &ev);
    ASSERT_EQ(ev.front().to, (Position{13, 7})) << "fixtura: dopad na LoS přijímajících";
    const Position end = korEnd(ev, {16, 3});
    EXPECT_EQ(end.distanceTo({13, 7}), 1);
    EXPECT_EQ(countTacklezones(gs, end, TeamSide::AWAY), 0) << "skončil na (" << int(end.x) << "," << int(end.y) << ")";
}

// #3 (uživatel 02.10.: „při blitz ví kam dopadne míč“). Pořadí ř. 1242-1248: rozptyl je PŘED
// výkopovou tabulkou ⇒ při Blitz! (ř. 1334-1341) oba trenéři vědí, kam míč dopadne. AI kopajících
// to dřív nevěděla: míč „mimo hřiště“ = žádný míč, greedy blitzoval/chodil náhodně a makra posílala
// hráče do obrany k vlastní zóně. Míč ve vzduchu nikdo nezvedne — dopadne až po konci kola.
// Fixtura: Blitz! s dopadem nad (3,7) (Kick, D6 1 ⇒ 0 polí), hosté (kopající) na tahu.
namespace {
GameState blitzOverThreeSeven() {
    auto gs = kickFixture();
    FixedDiceRoller dice(onThree(4, 6, {}));
    aimAtThreeSeven();   // P407c
    resolveKickoff(gs, dice, nullptr);
    return gs;
}
int nearestKicker(const GameState& gs, Position to) {
    int best = 99;
    gs.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.state == PlayerState::STANDING) best = std::min(best, p.position.distanceTo(to));
    });
    return best;
}
}  // namespace

TEST(KickoffBlitzLanding, LooseBallSquareIsTheLandingWhileTheBallIsInTheAir) {
    auto gs = blitzOverThreeSeven();
    ASSERT_TRUE(gs.kickoffBallInAir);
    ASSERT_EQ(gs.kickoffLanding, (Position{3, 7}));
    EXPECT_EQ(looseBallSquare(gs), (Position{3, 7}));
    gs.kickoffLanding = {-2, 7};                       // výkop do autu = touchback, místo dopadu nehraje roli
    EXPECT_FALSE(looseBallSquare(gs).isOnPitch());
}

// Greedy hraje bonusové kolo s kostkami (uhýbání může skončit turnoverem, takže DOSAŽENÁ vzdálenost
// závisí na kostkách) ⇒ test hlídá ZÁMĚR: každý krok, který greedy během letu míče zvolí, přibližuje
// svého hráče k místu dopadu (aspoň 90 % kroků: nejlepší dostupný krok občas jen udrží vzdálenost,
// když ostatní hráči už nemají pohyb); 10 semínek. Dřív greedy blitzoval / chodil náhodně
// (pozitivní kontrola na starém kódu: 50 ze 109 kroků blíž; nový: 45 ze 46).
TEST(KickoffBlitzLanding, GreedyBonusTurnMovesTowardTheLandingSquare) {
    int moves = 0, closer = 0;
    std::string trace;
    for (uint32_t seed = 1; seed <= 10; ++seed) {
        auto gs = blitzOverThreeSeven();
        const Position landing = gs.kickoffLanding;
        const int before = nearestKicker(gs, landing);
        DiceRoller dice(seed);
        int closest = before;
        for (int i = 0; i < 60 && gs.kickoffBallInAir; ++i) {
            const Action a = greedyPolicy(gs, dice);
            if (a.type == ActionType::END_TURN) break;
            if (a.type == ActionType::MOVE) {
                ++moves;
                closer += a.target.distanceTo(landing) < gs.getPlayer(a.playerId).position.distanceTo(landing);
            }
            executeAction(gs, a, dice, nullptr);
            if (gs.kickoffBallInAir) closest = std::min(closest, nearestKicker(gs, landing));
        }
        trace += " " + std::to_string(before) + "->" + std::to_string(closest);
    }
    ASSERT_GT(moves, 0);
    EXPECT_GE(closer * 10, moves * 9) << "kroky k místu dopadu " << closer << " z " << moves
                             << "; nejbližší kopající (začátek->nejblíž):" << trace;
}

// Druhé review 02.10., S1. Kopající, který při Blitz! došel na pole dopadu, tam má zůstat: při dopadu
// chytá (ř. 278-279). Dřív ho priorita „k míči“ posílala z pole dopadu (sousední pole je taky
// „vzdálenost 1“) a zpátky — pálil MA i GFI (sonda: 7 kroků (5,2)↔(4,1) na 5 semínkách).
TEST(KickoffBlitzLanding, GreedyKeepsTheKickerWhoReachedTheLandingSquareOnIt) {
    int reached = 0;
    for (uint32_t seed = 1; seed <= 10; ++seed) {
        auto gs = blitzOverThreeSeven();
        const Position landing = gs.kickoffLanding;
        Player& runner = playerAt(gs, {18, 5});
        runner.position = {5, 7};                  // dvě pole od (3,7), mimo tacklezóny
        const int runnerId = runner.id;
        DiceRoller dice(seed);
        std::vector<GameEvent> ev;
        bool onLanding = false;
        for (int i = 0; i < 80 && gs.kickoffBallInAir; ++i) {
            const Action a = greedyPolicy(gs, dice);
            if (a.type == ActionType::END_TURN) break;
            if (onLanding) {
                EXPECT_FALSE(a.type == ActionType::MOVE && a.playerId == runnerId)
                    << "seed " << seed << ": odchází z pole dopadu na (" << int(a.target.x) << ","
                    << int(a.target.y) << ")";
            }
            const size_t evBefore = ev.size();
            executeAction(gs, a, dice, &ev);
            for (size_t k = evBefore; k < ev.size(); ++k)
                if (onLanding && ev[k].type == GameEvent::Type::GFI && ev[k].playerId == runnerId)
                    ADD_FAILURE() << "seed " << seed << ": GFI hráče, který už stál na poli dopadu";
            if (gs.kickoffBallInAir && gs.getPlayer(runnerId).position == landing) onLanding = true;
        }
        reached += onLanding;
    }
    EXPECT_GT(reached, 0) << "fixtura: hráč měl pole dopadu dosáhnout";
}

// Druhé review 02.10. (nízká). Míč ve vzduchu při Blitz! nemá nikdo ⇒ BLITZ makra nesmí kopající
// hrát jako obranu proti nosiči (dřív `onDef = !iHaveBall && !ballOnGround`), ale stejně jako u míče
// ležícího na místě dopadu — týž výklad volného míče (`looseBallSquare`) jako REPOSITION.
TEST(KickoffBlitzLanding, BlitzMacrosTreatTheBallInTheAirLikeALooseBallOnTheLanding) {
    auto inAir = blitzOverThreeSeven();
    ASSERT_TRUE(inAir.kickoffBallInAir);
    auto onGround = inAir;
    onGround.kickoffBallInAir = false;
    onGround.ball = BallState::onGround(inAir.kickoffLanding);
    auto blitzes = [](const GameState& gs) {
        std::vector<Macro> macros;
        getAvailableMacros(gs, macros);
        std::vector<std::pair<int, int>> out;
        for (const Macro& m : macros)
            if (m.type == MacroType::BLITZ) out.emplace_back(m.playerId, m.targetId);
        return out;
    };
    const auto expected = blitzes(onGround);
    ASSERT_FALSE(expected.empty()) << "fixtura: kopající mají koho blitzovat";
    EXPECT_EQ(blitzes(inAir), expected);
}

TEST(KickoffBlitzLanding, MacrosOfferSquaresAroundTheLandingButNoPickup) {
    auto gs = blitzOverThreeSeven();
    std::vector<Macro> macros;
    getAvailableMacros(gs, macros);
    bool aroundLanding = false;
    for (const Macro& m : macros) {
        EXPECT_NE(m.type, MacroType::PICKUP) << "míč ve vzduchu nikdo nezvedne";
        if (m.type == MacroType::REPOSITION && m.targetPos.distanceTo(gs.kickoffLanding) == 1) aroundLanding = true;
    }
    EXPECT_TRUE(aroundLanding) << "žádné makro nevede hráče k místu dopadu";
}

// Hlídka (09.10.2026, podle oprav PHP 1fe2937e). ř. 1347-1349: „Decide randomly which player in the
// other team was hit (only players on the pitch are eligible)“ — kterýkoli z jedenácti, ne jen
// prvních šest. Domácí 5 > hosté 2 ⇒ kámen na hosty; výběr 2D6 (2,2) ⇒ index 7 = osmý hráč;
// zranění 6+6 = Casualty.
TEST(KickoffTable, ThrowARockCanHitAPlayerBeyondTheSixth) {
    auto gs = kickFixture();
    std::vector<int> away;
    gs.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) { away.push_back(p.id); });
    ASSERT_EQ(away.size(), 11u);
    FixedDiceRoller dice(onThree(5, 6, {5, 2, 2, 2, 6, 6, 1, 1, 3, 3, 3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_FALSE(gs.getPlayer(away[7]).isOnPitch()) << "osmý hráč zasažen a zraněn";
    for (int i = 0; i < 11; i++)
        if (i != 7) { EXPECT_TRUE(gs.getPlayer(away[i]).isOnPitch()) << "hráč " << i << " zasažen být neměl"; }
}

// Hlídka (09.10.2026). ř. 1347-1349: „only players on the pitch are eligible“ — způsobilý je každý
// hráč NA HŘIŠTI, i ležící (dřív se losovalo jen ze stojících). Týž los jako výše, osmý hráč leží.
TEST(KickoffTable, ThrowARockCanHitAPlayerOnTheGround) {
    auto gs = kickFixture();
    std::vector<int> away;
    gs.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) { away.push_back(p.id); });
    ASSERT_EQ(away.size(), 11u);
    gs.getPlayer(away[7]).state = PlayerState::PRONE;
    FixedDiceRoller dice(onThree(5, 6, {5, 2, 2, 2, 6, 6, 1, 1, 3, 3, 3}));
    resolveKickoff(gs, dice, nullptr);
    EXPECT_FALSE(gs.getPlayer(away[7]).isOnPitch()) << "ležící hráč zasažen a zraněn";
}

// P200 (3) / P201 (13), 14.10.2026: výkop v živé partii neměl ve výpisu nic -- rozptyl, hod na
// výkopovou tabulku ani návrat z KO. KICKOFF teď nese kam se mířilo (`from`), dopad (`to`),
// vzdálenost po Kicku (`roll`) a kostky D6 / D8 (`die1`, `die2`); KICKOFF_TABLE hod 2D6 a událost.
TEST(KickoffHandler, P200KickoffEventsCarryScatterAndTable) {
    auto gs = makeKickoffState();                    // kopající lidé mají hráče s Kickem
    FixedDiceRoller dice({4, 3, 3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1});   // rozptyl 4 směr 3, tabulka 3+3
    std::vector<GameEvent> ev;
    resolveKickoff(gs, dice, &ev);
    const GameEvent* kick = nullptr;
    const GameEvent* table = nullptr;
    for (const auto& e : ev) {
        if (e.type == GameEvent::Type::KICKOFF) kick = &e;
        if (e.type == GameEvent::Type::KICKOFF_TABLE) table = &e;
    }
    ASSERT_NE(kick, nullptr);
    EXPECT_EQ(kick->roll, 2);                        // Kick půlí dolů: 4-5 = 2 (ř. 8211-8213)
    EXPECT_EQ(kick->die1, 4);                        // padlá kostka zůstává vidět
    EXPECT_EQ(kick->die2, 3);
    EXPECT_EQ(kick->from.distanceTo(kick->to), 2);
    ASSERT_NE(table, nullptr);
    EXPECT_EQ(table->roll, 6);
    EXPECT_EQ(table->targetId, static_cast<int>(KickoffEvent::CHEERING));
}

// P361 (12.12.2026): Kick jen hráč „not … in either wide zone or on the line of scrimmage“ (ř. 8207-8209).
// Kopáč hostů přesunut na lajnu (x 13) nebo do křídla (y 1) ⇒ rozptyl 4 se nepůlí; mimo obojí ⇒ 2.
TEST(KickoffHandler, P361KickNotFromLosOrWideZone) {
    auto kickRoll = [](Position at) {
        auto gs = makeKickoffState();
        int kicker = -1;
        gs.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) { if (p.hasSkill(SkillName::Kick)) kicker = p.id; });
        if (kicker < 0) throw std::logic_error("fixtura: kopající lidé nemají Kick");
        if (Player* o = gs.getPlayerAtPosition(at); o && o->id != kicker) o->position = Position{24, 7};
        gs.getPlayer(kicker).position = at;
        FixedDiceRoller dice({4, 3, 3, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1});
        std::vector<GameEvent> ev;
        resolveKickoff(gs, dice, &ev);
        for (const auto& e : ev)
            if (e.type == GameEvent::Type::KICKOFF) return static_cast<int>(e.roll);
        return -1;
    };
    EXPECT_EQ(kickRoll(Position{18, 7}), 2) << "mimo lajnu a křídla: půlí";
    EXPECT_EQ(kickRoll(Position{13, 7}), 4) << "na lajně ne";
    EXPECT_EQ(kickRoll(Position{18, 1}), 4) << "v křídle ne";
    EXPECT_EQ(kickRoll(Position{18, 11}), 4) << "v křídle (y 11) ne";
    EXPECT_EQ(kickRoll(Position{14, 4}), 2) << "kraj středu, hned za lajnou: půlí";
}

TEST(KickoffHandler, P201KoRecoveryIsLogged) {
    GameState gs;
    gs.kickingTeam = TeamSide::AWAY;
    setupHalf(gs, getHumanRoster(), getHumanRoster());
    int ko = -1;
    gs.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { if (ko < 0) ko = p.id; });
    gs.getPlayer(ko).setState(PlayerState::KO);
    FixedDiceRoller dice({3});                       // 1-3 zůstává v KO (ř. 1007-1012)
    std::vector<GameEvent> ev;
    setupDrive(gs, getHumanRoster(), getHumanRoster(), TeamSide::AWAY, &dice, &ev);
    ASSERT_EQ(ev.size(), 1u);
    EXPECT_EQ(ev[0].type, GameEvent::Type::KO_RECOVERY);
    EXPECT_EQ(ev[0].playerId, ko);
    EXPECT_EQ(ev[0].roll, 3);
    EXPECT_FALSE(ev[0].success);
    EXPECT_EQ(gs.getPlayer(ko).state, PlayerState::KO);
}

// ───────────── P200 (1): Kick-Off Return na volbu kouče (14.10.2026) ─────────────
// ř. 8249-8256 "MAY use this skill" -- volba přijímajícího kouče, i kam jde (až 3 pole). Dřív
// engine sám šel co nejblíž míči. Otázka KICKOFF_RETURN: odpověď 0 = nepoužít, i = i-té pole
// z `kickoffReturnSquares` (seřazená od nejlepšího pro AI).
#include "bb/coach_choice.h"

TEST(KickOffReturn, CoachIsAsked) {
    auto gs = korFixture();
    const int id = placeKor(gs, {8, 2});
    FixedDiceRoller dice(kickDice());
    CoachChoiceScope scope(TeamSide::HOME, {});
    try { resolveKickoff(gs, dice, nullptr); FAIL(); } catch (const CoachChoicePending& p) {
        EXPECT_EQ(p.question, CoachQuestion::KICKOFF_RETURN);
        EXPECT_EQ(p.playerId, id);
        EXPECT_GE(p.roll, 1);                                   // počet nabízených polí
        // R11 7.12. (UBSan): všechny odpovědi 0..roll; maska bez znaménka — v int je při stropu 30 polí 1 << 31 přetečení
        EXPECT_EQ(p.options, static_cast<int>((1u << (p.roll + 1)) - 1u));
    }
}

TEST(KickOffReturn, CoachDeclines_PlayerStays) {
    auto gs = korFixture();
    const int id = placeKor(gs, {8, 2});
    FixedDiceRoller dice(kickDice());
    CoachChoiceScope scope(TeamSide::HOME, {0});
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(id).position, (Position{8, 2}));
}

TEST(KickOffReturn, CoachPicksTheLastSquare) {
    auto gs = korFixture();
    const int id = placeKor(gs, {8, 2});
    int n = 0;
    Position landing{};
    {
        GameState g2 = gs;
        FixedDiceRoller d2(kickDice());
        CoachChoiceScope scope(TeamSide::HOME, {});
        try { resolveKickoff(g2, d2, nullptr); } catch (const CoachChoicePending& p) {
            n = p.roll; landing = {static_cast<int8_t>(p.target / 100), static_cast<int8_t>(p.target % 100)};
        }
    }
    ASSERT_GE(n, 2);
    const auto squares = kickoffReturnSquares(gs, id, landing);
    ASSERT_EQ(static_cast<int>(squares.size()), n);
    FixedDiceRoller dice(kickDice());
    CoachChoiceScope scope(TeamSide::HOME, {n});                 // poslední = nejhorší pro AI
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(id).position, squares.back());
}

// Uživatel 14.10.: „teoreticky může mít KOR více hráčů = kouč nejdříve vybere jednoho, co je možno
// vybrat podle pravidel, a pak s ním pohne“ ⇒ při více oprávněných napřed KICKOFF_RETURN_PLAYER
// (0 = nikdo, i = i-tý z kickoffReturnCandidates), pak KICKOFF_RETURN pro vybraného.
TEST(KickOffReturn, CoachPicksThePlayerFirst) {
    auto gs = korFixture();
    const int a = placeKor(gs, {8, 2});
    const int b = placeKor(gs, {8, 12});
    std::vector<int> kandidati;
    {
        GameState g2 = gs;
        FixedDiceRoller d2(kickDice());
        CoachChoiceScope scope(TeamSide::HOME, {});
        try { resolveKickoff(g2, d2, nullptr); FAIL(); } catch (const CoachChoicePending& p) {
            EXPECT_EQ(p.question, CoachQuestion::KICKOFF_RETURN_PLAYER);
            EXPECT_EQ(p.roll, 2);
            EXPECT_EQ(p.options, 0b111);
            kandidati = kickoffReturnCandidates(g2, TeamSide::HOME,
                {static_cast<int8_t>(p.target / 100), static_cast<int8_t>(p.target % 100)});
        }
    }
    ASSERT_EQ(kandidati.size(), 2u);
    const int druhy = kandidati[1];
    FixedDiceRoller dice(kickDice());
    CoachChoiceScope scope(TeamSide::HOME, {2, 1});   // druhý kandidát, první pole
    resolveKickoff(gs, dice, nullptr);
    const Position start = druhy == a ? Position{8, 2} : Position{8, 12};
    const Position jinyStart = druhy == a ? Position{8, 12} : Position{8, 2};
    EXPECT_NE(gs.getPlayer(druhy).position, start);
    EXPECT_EQ(gs.getPlayer(druhy == a ? b : a).position, jinyStart);
}

TEST(KickOffReturn, CoachPicksNobody) {
    auto gs = korFixture();
    const int a = placeKor(gs, {8, 2});
    const int b = placeKor(gs, {8, 12});
    FixedDiceRoller dice(kickDice());
    CoachChoiceScope scope(TeamSide::HOME, {0});
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(a).position, (Position{8, 2}));
    EXPECT_EQ(gs.getPlayer(b).position, (Position{8, 12}));
}

// Uživatel 30.10.2026: Diving Catch jako otázka kouči (USE_DIVING_CATCH) i u výkopu. Kopající na lajně
// (jako AKickingDivingCatchPlayerOnTheLineDoesNotDiveIntoATouchback): kouč-člověk se ptá — ano = skok
// do touchbacku („as if it had landed in his own square“, ř. 8068), ne = odraz z pole dopadu. AI beze
// změny (test výš).
namespace {
GameState kickingDiverOnTheLine() {
    auto gs = kickFixture(/*withKick=*/false);
    gs.receiverSpeed = RosterSpeed::FAST;
    playerAt(gs, {12, 7}).position = {2, 2};
    playerAt(gs, {13, 7}).skills.add(SkillName::DivingCatch);
    return gs;
}
}  // namespace

TEST(KickoffLanding, LiveGameAsksTheKickingDivingCatchersCoach) {
    auto gs = kickingDiverOnTheLine();
    const int diver = playerAt(gs, {13, 7}).id;
    FixedDiceRoller dice({5, 3, 1, 1, 7});
    CoachChoiceScope scope(gs.getPlayer(diver).teamSide, {0});   // P376: pole výkopu = pole enginu
    try {
        resolveKickoff(gs, dice, nullptr);
        FAIL() << "otázka USE_DIVING_CATCH nepřišla";
    } catch (const CoachChoicePending& p) {
        EXPECT_EQ(p.question, CoachQuestion::USE_DIVING_CATCH);
        EXPECT_EQ(p.playerId, diver);
        EXPECT_EQ(p.target, 12 * 100 + 7);
    }
}

TEST(KickoffLanding, KickingDiverAnsweringYesDivesIntoATouchback) {
    auto gs = kickingDiverOnTheLine();
    const TeamSide kicking = playerAt(gs, {13, 7}).teamSide;
    FixedDiceRoller dice({5, 3, 1, 1, 7, 1, 1, 1, 1});
    {
        CoachChoiceScope scope(kicking, {0, CoachAnswer::TEAM});   // P376: napřed pole výkopu (0 = pole enginu)
        resolveKickoff(gs, dice, nullptr);
    }
    ASSERT_TRUE(gs.ball.isHeld) << "touchback: míč dostane hráč přijímajících";
    EXPECT_NE(gs.getPlayer(gs.ball.carrierId).teamSide, kicking);
}

TEST(KickoffLanding, KickingDiverAnsweringNoLetsTheBallLand) {
    auto gs = kickingDiverOnTheLine();
    FixedDiceRoller dice({5, 3, 1, 1, 7});
    {
        CoachChoiceScope scope(playerAt(gs, {13, 7}).teamSide, {0, CoachAnswer::NONE});   // P376: pole výkopu
        resolveKickoff(gs, dice, nullptr);
    }
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{11, 7}));
}

// Recenze 30.10. C/2: i PŘIJÍMAJÍCÍ hráč kouče-člověka v přijímající polovině (nejčastější případ) se
// ptá — dřív hlídal jen kopající na lajně. Jako DivingCatchCatchesAKickLandingNextToHim: míč na prázdné
// (4,7), hráč s Diving Catch na (4,8). Ne = dopad na (4,7) a odraz D8 6 = JZ na (3,8); ano = chytá 6.
namespace {
GameState receivingDiverNextToTheLanding() {
    auto gs = kickFixture(/*withKick=*/false);
    Player& elf = playerAt(gs, {7, 7});
    elf.position = {4, 8};
    elf.skills.add(SkillName::DivingCatch);
    return gs;
}
}  // namespace

TEST(KickoffLanding, LiveGameAsksTheReceivingDivingCatchersCoach) {
    auto gs = receivingDiverNextToTheLanding();
    const int diver = playerAt(gs, {4, 8}).id;
    FixedDiceRoller dice({1, 3, 1, 1, 6});
    CoachChoiceScope scope(gs.getPlayer(diver).teamSide, {});
    try {
        resolveKickoff(gs, dice, nullptr);
        FAIL() << "otázka USE_DIVING_CATCH nepřišla";
    } catch (const CoachChoicePending& p) {
        EXPECT_EQ(p.question, CoachQuestion::USE_DIVING_CATCH);
        EXPECT_EQ(p.playerId, diver);
        EXPECT_EQ(p.target, 4 * 100 + 7);
    }
}

TEST(KickoffLanding, ReceivingDiverAnsweringNoLetsTheBallBounceFromTheLanding) {
    auto gs = receivingDiverNextToTheLanding();
    const int diver = playerAt(gs, {4, 8}).id;
    FixedDiceRoller dice({1, 3, 1, 1, 6});
    {
        CoachChoiceScope scope(gs.getPlayer(diver).teamSide, {CoachAnswer::NONE});
        resolveKickoff(gs, dice, nullptr);
    }
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{3, 8}));
}

TEST(KickoffLanding, ReceivingDiverAnsweringYesCatches) {
    auto gs = receivingDiverNextToTheLanding();
    const int diver = playerAt(gs, {4, 8}).id;
    FixedDiceRoller dice({1, 3, 1, 1, 6});
    {
        CoachChoiceScope scope(gs.getPlayer(diver).teamSide, {CoachAnswer::TEAM});
        resolveKickoff(gs, dice, nullptr);
    }
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, diver);
}

// Uživatel 30.10.2026, varianta B (ř. 8069-8071 "two or more players ATTEMPTING"): dva hráči přijímajících
// s Diving Catch vedle dopadu (4,7) — AI skočí jen s jedním (nejlepší cíl hodu: AG4 na (5,8) ⇒ 3+),
// chytá 3. Dřív: dva v dosahu ⇒ nikdo, míč dopadl na (4,7) a odrazil se.
TEST(KickoffLanding, AiDivesWithOnlyOneOfTwoReceivingDivingCatchers) {
    auto gs = receivingDiverNextToTheLanding();
    ASSERT_EQ(gs.getPlayerAtPosition({5, 8}), nullptr);
    const Player& first = playerAt(gs, {4, 8});
    Player* other = nullptr;
    for (auto& p : gs.players)
        if (p.teamSide == first.teamSide && p.isOnPitch() && p.id != first.id) other = &p;
    ASSERT_NE(other, nullptr);
    Player& second = *other;
    second.position = {5, 8};
    second.state = PlayerState::STANDING;
    second.stats.agility = 4;
    second.skills.add(SkillName::DivingCatch);
    ASSERT_EQ(countTacklezones(gs, {5, 8}, second.teamSide), 0);
    FixedDiceRoller dice({1, 3, 1, 1, 3});
    std::vector<GameEvent> ev;
    resolveKickoff(gs, dice, &ev);
    int dives = 0;
    for (const GameEvent& e : ev)
        if (e.type == GameEvent::Type::SKILL_USED && e.roll == static_cast<int>(SkillName::DivingCatch)) ++dives;
    EXPECT_EQ(dives, 1);
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, second.id);
}

// Recenze 30.10. D/1: pořadí stran u výkopu hlídal jen kód (mutace „kopající první“ přežila celou sadu).
// Ř. 986-990: "the coach whose turn is taking place must use his skill first" — výkop je kolo přijímajících
// (`finishKickoff` jim předá tah před dopadem). Dopad na prázdné (12,7) na lajně; kopající s Diving Catch
// na (13,7), přijímající (11,8) dostane Diving Catch; oba kouči lidé ⇒ napřed se ptá přijímající, kopající
// pak ví, že přijímající skáče (otherId).
TEST(KickoffLanding, ReceivingCoachIsAskedAboutDivingCatchBeforeTheKickingCoach) {
    auto gs = kickingDiverOnTheLine();
    Player& receiver = playerAt(gs, {11, 8});
    receiver.skills.add(SkillName::DivingCatch);
    const int kicker = playerAt(gs, {13, 7}).id;
    ASSERT_NE(receiver.teamSide, gs.getPlayer(kicker).teamSide);
    const auto ask = [&](std::vector<int> answers) {
        GameState copy = gs;
        FixedDiceRoller dice({5, 3, 1, 1, 7});
        answers.insert(answers.begin(), 0);   // P376: kopající napřed volí pole výkopu (0 = pole enginu)
        CoachChoiceScope scope(receiver.teamSide, std::move(answers), /*bothSides=*/true);
        try {
            resolveKickoff(copy, dice, nullptr);
        } catch (const CoachChoicePending& p) {
            return p;
        }
        ADD_FAILURE() << "otázka nepřišla";
        return CoachChoicePending(CoachQuestion::REROLL, -9, -9, -9, -9, 0);
    };
    const CoachChoicePending first = ask({});
    EXPECT_EQ(first.question, CoachQuestion::USE_DIVING_CATCH);
    EXPECT_EQ(first.playerId, receiver.id) << "napřed přijímající (je na tahu)";
    EXPECT_EQ(first.otherId, -1);
    const CoachChoicePending second = ask({CoachAnswer::TEAM});
    EXPECT_EQ(second.question, CoachQuestion::USE_DIVING_CATCH);
    EXPECT_EQ(second.playerId, kicker);
    EXPECT_EQ(second.otherId, receiver.id) << "kopající ví, že přijímající už skáče";
}

// P239a (uživatel 2.11.2026): kopající AI na lajně skočí, PRÁVĚ KDYŽ už skáče přijímající. Sama by skokem
// dala touchback (test AKickingDivingCatchPlayerOnTheLineDoesNotDiveIntoATouchback), ale proti skákajícímu
// přijímajícímu jsou to dva pokusy ⇒ nechytá nikdo (ř. 8069-8071), touchback nevznikne, míč dopadne na (12,7)
// a odrazí se (D8 7 ⇒ (11,7)). Dřív: přijímající chytil sám (kostka 7 ≥ cíl).
TEST(KickoffLanding, AiKickerOnTheLineDivesWhenTheReceiverAlreadyDives) {
    auto gs = kickingDiverOnTheLine();
    playerAt(gs, {11, 8}).skills.add(SkillName::DivingCatch);
    FixedDiceRoller dice({5, 3, 1, 1, 7, 1, 1, 1});
    std::vector<GameEvent> ev;
    resolveKickoff(gs, dice, &ev);
    EXPECT_FALSE(gs.ball.isHeld) << "dva pokusy ⇒ nikdo";
    EXPECT_EQ(gs.ball.position, (Position{11, 7}));
}

// Přijímající je člověk: „ano“ ⇒ kopající AI skočí taky (nikdo nechytá); „ne“ ⇒ kopající AI neskočí
// (žádný touchback), míč dopadne a odrazí se.
TEST(KickoffLanding, AiKickerAnswersTheHumanReceiversDive) {
    auto base = kickingDiverOnTheLine();
    Player& receiver = playerAt(base, {11, 8});
    receiver.skills.add(SkillName::DivingCatch);
    const TeamSide receiving = receiver.teamSide;
    for (int answer : {CoachAnswer::TEAM, CoachAnswer::NONE}) {
        GameState gs = base;
        FixedDiceRoller dice({5, 3, 1, 1, 7, 1, 1, 1});
        std::vector<GameEvent> ev;
        {
            CoachChoiceScope scope(receiving, {answer});
            resolveKickoff(gs, dice, &ev);
        }
        int dives = 0;
        for (const GameEvent& e : ev)
            if (e.type == GameEvent::Type::SKILL_USED && e.roll == static_cast<int>(SkillName::DivingCatch)) ++dives;
        EXPECT_EQ(dives, 0) << "odpověď " << answer;
        EXPECT_FALSE(gs.ball.isHeld) << "odpověď " << answer;
        EXPECT_EQ(gs.ball.position, (Position{11, 7})) << "odpověď " << answer;
    }
}

// P239b: při výkopu se týmový přehoz nepočítá ani přijímajícím (ř. 1261-1263, `attemptRoll`), i když ho mají
// v zásobě ⇒ AG3 s Catch (3/4) skočí před AG4 bez Catch (2/3; s přehozem by měl 8/9). Kostka chytání 4.
TEST(KickoffLanding, AiReceiverChoiceIgnoresTheTeamRerollAtTheKickoff) {
    auto gs = receivingDiverNextToTheLanding();
    Player& first = playerAt(gs, {4, 8});
    first.stats.agility = 3;
    first.skills.add(SkillName::Catch);
    gs.getTeamState(first.teamSide).rerolls = 1;
    Player* other = nullptr;
    for (auto& p : gs.players)
        if (p.teamSide == first.teamSide && p.isOnPitch() && p.id != first.id) other = &p;
    ASSERT_NE(other, nullptr);
    other->position = {5, 8};
    other->state = PlayerState::STANDING;
    other->stats.agility = 4;
    other->skills.add(SkillName::DivingCatch);
    other->skills.remove(SkillName::Catch);   // ve fixture ho má
    ASSERT_EQ(countTacklezones(gs, {5, 8}, other->teamSide), 0);
    ASSERT_EQ(countTacklezones(gs, {4, 8}, first.teamSide), 0);
    const int firstId = first.id;
    FixedDiceRoller dice({1, 3, 1, 1, 4});
    resolveKickoff(gs, dice, nullptr);
    ASSERT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, firstId);
}

// P287 (10.11.2026): Get the Ref (ř. 1270-1282) — každý tým dostane úplatek; dřív bez účinku.
TEST(KickoffHandler, P287GetTheRefGivesEachTeamABribe) {
    auto gs = makeKickoffState();
    FixedDiceRoller dice({4, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1});   // rozptyl, tabulka 1+1 = 2
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.bribes, 1);
    EXPECT_EQ(gs.awayTeam.bribes, 1);
}

// P287: vyhozený hlavní trenér −1 na Brilliant Coaching (ř. 1097-1099).
TEST(KickoffHandler, P287EjectedHeadCoachLosesBrilliantCoachingTie) {
    auto gs = makeKickoffState();
    gs.homeTeam.headCoachEjected = true;
    const int home = gs.homeTeam.rerolls, away = gs.awayTeam.rerolls;
    FixedDiceRoller dice({4, 3, 4, 4, 6, 6, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1});   // tabulka 8; D3 3 a 3, domácí −1
    resolveKickoff(gs, dice, nullptr);
    EXPECT_EQ(gs.homeTeam.rerolls, home);
    EXPECT_EQ(gs.awayTeam.rerolls, away + 1);
}

// P407c (T5.13c, uživatel 24.08.: „kopat tak, ať není touchback“): AI s hráčem s Kick (na povoleném místě) míří 5 polí od
//   zadní lajny přijímajících (3 rozptyl po půlení + 1 poryv + 1 odraz), krátký kop proti rychlým 5 polí od poloviny;
//   bez Kick beze změny (3 / 22 hluboko). PHP `chooseKickTarget` totéž (KickTargetChoiceTest).
TEST(KickoffHandler, P407cKickTargetLeavesRoomForScatterGustAndBounce) {
    auto aimed = [](const TeamRoster& kicking, const TeamRoster& receiving, TeamSide kickSide) {
        GameState gs;
        const TeamRoster& home = kickSide == TeamSide::HOME ? kicking : receiving;
        const TeamRoster& away = kickSide == TeamSide::HOME ? receiving : kicking;
        setupHalf(gs, home, away, kickSide);
        for (auto& p : gs.players) p.skills.remove(SkillName::KickOffReturn);
        std::vector<GameEvent> ev;
        FixedDiceRoller dice(std::vector<int>(40, 3));
        resolveKickoff(gs, dice, &ev);
        for (const auto& e : ev)
            if (e.type == GameEvent::Type::KICKOFF) return e.from;
        return Position{-1, -1};
    };
    const TeamRoster& dwarf = *getDevelopedRoster("dwarf", 1500);    // pomalí přijímající, Kick má Runner
    const TeamRoster& orc = *getDevelopedRoster("orc", 1500);
    const TeamRoster& skaven = *getDevelopedRoster("skaven", 1500);  // rychlí
    EXPECT_EQ(aimed(orc, dwarf, TeamSide::AWAY), (Position{5, 7})) << "hluboko, 5 od zadní lajny domácích";
    EXPECT_EQ(aimed(orc, dwarf, TeamSide::HOME), (Position{20, 7})) << "hluboko, 5 od zadní lajny hostů";
    EXPECT_EQ(aimed(orc, skaven, TeamSide::AWAY), (Position{7, 7})) << "krátko proti rychlým (beze změny)";
    EXPECT_EQ(aimed(orc, skaven, TeamSide::HOME), (Position{18, 7}));
    // pozitivní kontrola: bez Kick dál 3 / 22
    EXPECT_EQ(aimed(getHumanRoster(), dwarf, TeamSide::AWAY), (Position{3, 7})) << "bez Kick beze změny";
    EXPECT_EQ(aimed(getHumanRoster(), dwarf, TeamSide::HOME), (Position{22, 7}));
}

// P407c, kontrola N1 (23.12.2026): pole zadané předem se spotřebuje i výkopem, který se nekoná (přijímajícím nezbylo kolo,
//   ř. 1033-1035) — dřív zůstalo a převzal ho další výkop, od P407c i výkop AI (cíl x 3 místo 5).
TEST(KickoffHandler, P407cManualTargetDoesNotLeakPastAKickoffThatNeverHappens) {
    auto kickAim = [](GameState gs) {
        std::vector<GameEvent> ev;
        FixedDiceRoller dice(std::vector<int>(40, 3));
        resolveKickoff(gs, dice, &ev);
        for (const auto& e : ev)
            if (e.type == GameEvent::Type::KICKOFF) return e.from;
        return Position{-1, -1};
    };
    auto gs = korFixture();   // hosté kopají, nejhlubší má Kick, nikdo nemá Kick-Off Return
    EXPECT_EQ(kickAim(gs), (Position{5, 7})) << "AI s Kick míří 5 od zadní lajny";
    setManualKickTarget({3, 7});
    GameState last = gs;
    last.homeTeam.turnNumber = 8;   // přijímajícím nezbylo kolo ⇒ výkop se nekoná
    EXPECT_EQ(kickAim(last), (Position{-1, -1})) << "výkop se nekonal";
    EXPECT_EQ(kickAim(gs), (Position{5, 7})) << "zadané pole neuniklo do dalšího výkopu";
    setManualKickTarget({3, 7});
    EXPECT_EQ(kickAim(gs), (Position{3, 7})) << "pozitivní kontrola: zadané pole platí pro nejbližší výkop";
}
