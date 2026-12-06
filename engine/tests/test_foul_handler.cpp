#include <gtest/gtest.h>
#include <algorithm>
#include "bb/foul_handler.h"
#include "bb/helpers.h"
#include "bb/coach_choice.h"

using namespace bb;

static void placePlayer(GameState& gs, int id, Position pos, TeamSide side,
                         int ma = 6, int st = 3, int ag = 3, int av = 8) {
    Player& p = gs.getPlayer(id);
    EXPECT_EQ(p.teamSide, side) << "placePlayer: id " << id << " patří druhé straně (strana se bere z id, R10 6.12.)";
    p.state = PlayerState::STANDING;
    p.position = pos;
    p.stats = {static_cast<int8_t>(ma), static_cast<int8_t>(st),
               static_cast<int8_t>(ag), static_cast<int8_t>(av)};
    p.movementRemaining = static_cast<int8_t>(ma);
}

TEST(FoulHandler, BasicFoulArmourNotBroken) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // Armor: 3+3=6 ≤ 8, not broken. Not doubles.
    FixedDiceRoller dice({3, 4});
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE); // unchanged
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_TRUE(gs.homeTeam.foulUsedThisTurn);
}

TEST(FoulHandler, FoulBreaksArmour) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // Armor: 5+4=9 > 8, broken. Injury: 3+3=6 → stunned
    FixedDiceRoller dice({5, 4, 3, 4});  // 3,4 (ne 3,3): dublet na ZRANĚNÍ nově vylučuje, BB2016 l. 1878
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STUNNED);
}

TEST(FoulHandler, DirtyPlayerBonus) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::DirtyPlayer);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // Armor: 4+4+1(DP)=9 > 8, broken. Injury: 3+3=6 → stunned
    FixedDiceRoller dice({4, 4, 3, 4, 3});   // + protest Argue the call 3 = nic (P287)  // 3,4 (ne 3,3): dublet na ZRANĚNÍ nově vylučuje, BB2016 l. 1878
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STUNNED);
}

TEST(FoulHandler, DoublesEjection) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // Armor: 3+3=6 (doubles!), not broken. Fouler ejected.
    FixedDiceRoller dice({3, 3, 3});   // + protest Argue the call 3 = nic (P287)
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED);
}

TEST(FoulHandler, SneakyGitPreventsEjection) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::SneakyGit);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // Armor: 3+3=6 (doubles), not broken. SneakyGit prevents ejection.
    FixedDiceRoller dice({3, 3});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_NE(gs.getPlayer(1).state, PlayerState::EJECTED);
}

TEST(FoulHandler, FoulAssists) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME); // fouler
    placePlayer(gs, 2, {11, 6}, TeamSide::HOME); // assist (adj to target, no enemy TZ)
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // +1 assist. Armor: 4+3+1=8 ≤ 8, not broken (need > AV)
    FixedDiceRoller dice({4, 3});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE);
}

TEST(FoulHandler, FoulOnStunnedTarget) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::STUNNED;
    // Valid target
    FixedDiceRoller dice({5, 4, 3, 4}); // broken + stunned  // 3,4 (ne 3,3): dublet na ZRANĚNÍ nově vylučuje, BB2016 l. 1878
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_TRUE(result.success);
}

TEST(FoulHandler, FoulOnStandingFails) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({});
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_FALSE(result.success);
}

TEST(FoulHandler, FoulEmitsInjuryEvent) {
    // 2026-07-24 (item 3.6): FOUL used to reimplement injury resolution
    // inline and never emit an INJURY event, unlike every other injury-
    // causing path (BLOCK, bomb, ball-and-chain). Now delegates to the
    // shared resolveInjuryRoll helper -- assert the event actually shows up.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // Armor: 5+4=9 > 8, broken. Injury: 3+4=7 → stunned (dřív 3+3=6; 3,3 je
    // nově dublet a vyloučilo by faulujícího, BB2016 l. 1878).
    FixedDiceRoller dice({5, 4, 3, 4});  // 3,4 (ne 3,3): dublet na ZRANĚNÍ nově vylučuje, BB2016 l. 1878
    std::vector<GameEvent> events;
    auto result = resolveFoul(gs, 1, 12, dice, &events);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STUNNED);
    auto it = std::find_if(events.begin(), events.end(), [](const GameEvent& e) {
        return e.type == GameEvent::Type::INJURY;
    });
    ASSERT_NE(it, events.end());
    EXPECT_EQ(it->playerId, 12);
    EXPECT_EQ(it->roll, 7);
    EXPECT_EQ(it->die1, 3);
    EXPECT_EQ(it->die2, 4);

    // FOUL and ARMOR_BREAK events also carry the individual armour dice.
    auto foulEvt = std::find_if(events.begin(), events.end(), [](const GameEvent& e) {
        return e.type == GameEvent::Type::FOUL;
    });
    ASSERT_NE(foulEvt, events.end());
    EXPECT_EQ(foulEvt->die1, 5);
    EXPECT_EQ(foulEvt->die2, 4);
}

TEST(FoulHandler, FoulDecayDoesNotAffectTheInjuryRoll) {
    // 2026-07-24 (item 3.6) wired hasDecay through resolveFoul; 2026-08-10
    // rules parity then established that Decay must not touch the Injury
    // roll at all (CRP: it doubles the CASUALTY roll after a Casualty
    // result). This keeps the delegation covered while asserting the
    // corrected contract.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    gs.getPlayer(12).skills.add(SkillName::Decay);
    // Armour: 5+4=9 > 8, broken. Injury: 3+3=6 -> Stunned, and that stands;
    // the trailing 5,4 must not be consumed as a second injury roll.
    FixedDiceRoller dice({5, 4, 3, 4, 5, 4});  // 3,4 (ne 3,3): dublet na ZRANĚNÍ nově vylučuje, BB2016 l. 1878
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STUNNED);
}

// BB2016 ř. 1878-1882: "if the Armour AND/OR Injury roll is a doubles (i.e.
// two 1s, or two 2s, etc), the referee has spotted the foul, and the player
// taking the Foul Action is sent off... In addition, his team suffers a
// turnover." Do 21.08. se koukalo JEN na armour kostky, protože hod na
// zranění dělá sdílená BLOKOVÁ funkce, která kostky nevracela.
TEST(FoulHandler, DoublesOnInjuryRollEjectsAndCausesTurnover) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;

    // armour 5+4 = 9 > AV 8 => prorazí; zranění 3+3 = DUBLET
    FixedDiceRoller dice({5, 4, 3, 3, 3});   // + protest Argue the call 3 = nic (P287)
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);

    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED) << "dublet na zranění vylučuje";
    EXPECT_TRUE(result.turnover) << "a tým má turnover";
}

TEST(FoulHandler, GuardDoesNotAssistAFoul) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);      // faulující
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;      // oběť
    // náš asistent vedle oběti, ale V TZ stojícího soupeře => bez Guardu neasistuje
    placePlayer(gs, 2, {11, 8}, TeamSide::HOME);
    gs.getPlayer(2).skills.add(SkillName::Guard);
    placePlayer(gs, 13, {12, 8}, TeamSide::AWAY);     // markuje našeho asistenta

    // armour 4+4 = 8, AV 8 => neprorazí BEZ asistence; s Guardem by bylo 9 a prorazilo
    FixedDiceRoller dice({4, 4, 3});   // + protest Argue the call 3 = nic (P287)
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE)
        << "BB2016 ř. 8160: Guard se u faulu použít NESMÍ";
}

// --- P65 (port PHP d0c6e1d7): a defender next to the FOULER gives -1, even
// though he stands in the fouler's own tackle zone (BB2016 l. 1847-1850).
TEST(FoulHandler, DefensiveAssistNextToFoulerCounts) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);      // fouler
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;      // victim
    placePlayer(gs, 13, {9, 7}, TeamSide::AWAY);      // defender next to the fouler
    // armour 5+4 = 9 > AV8 would break; the defensive assist makes it 8 => holds
    FixedDiceRoller dice({5, 4});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE)
        << "obranna asistence vedle faulujiciho ma dat -1 (r. 1847-1850)";
}

TEST(FoulHandler, DefensiveAssistCancelledByAnotherMarker) {
    // Control: the same defender, but ALSO in the zone of a second home
    // player -- he may not assist, so the armour breaks. Shows that the
    // exclusion is only the fouler himself, not "any tackle zone".
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    placePlayer(gs, 13, {9, 7}, TeamSide::AWAY);
    placePlayer(gs, 3, {8, 7}, TeamSide::HOME);       // marks the defender
    FixedDiceRoller dice({5, 4, 3, 4});               // 9 breaks; injury 7 => stunned
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STUNNED);
}

// P75 (30.09.2026), port PHP 78bf7601. r. 8006-8008: "A player armed with a
// chainsaw may take a Foul Action, and adds 3 to the Armour roll, but must
// roll for kick back as described above."
TEST(FoulHandler, P75ChainsawFoulAddsThreeToArmour) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Chainsaw);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;

    // zpetny raz 3 (ne) · brneni 3+4 = 7 (+3 = 10 > 8) · zraneni 2+3 = omracen
    FixedDiceRoller dice({3, 3, 4, 2, 3, 3, 3});
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STUNNED) << "faul pilou bez +3";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
}

TEST(FoulHandler, P75ChainsawFoulKickbackHitsTheFouler) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Chainsaw);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;

    // zpetny raz 1 · brneni NOSITELE 3+4 = 7 (+3 = 10 > 8) · zraneni 2+3
    FixedDiceRoller dice({1, 3, 4, 2, 3, 3, 3});
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);

    EXPECT_TRUE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STUNNED);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE) << "obet ma zustat netknuta";
    EXPECT_TRUE(gs.homeTeam.foulUsedThisTurn);
}

// P77 (30.09.2026), port PHP 6a6537ef. Dirty Player, r. 8080-8085: "Add 1 to
// any Armour roll OR Injury roll ... you may only modify one of the dice
// rolls". C++ daval +1 vzdy na brneni, na zraneni nikdy.
TEST(FoulHandler, P77DirtyPlayerGoesToInjuryWhenArmourBreaksWithoutIt) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::DirtyPlayer);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // brneni 5+4 = 9 > 8 i bez bonusu · zraneni 3+4 = 7, +1 = 8 = KO
    FixedDiceRoller dice({5, 4, 3, 4, 3, 3});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::KO) << "+1 nesel na zraneni";
}

TEST(FoulHandler, P77DirtyPlayerStillBreaksArmourWhenThatIsWhatItTakes) {
    // Hlidaci test: kdyz +1 rozhodne o brneni, jde na brneni.
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::DirtyPlayer);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // brneni 3+5 = 8, +1 = 9 > 8 · zraneni 2+3 = 5 = omracen
    FixedDiceRoller dice({3, 5, 2, 3, 3, 3});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STUNNED);
}

// ---------------------------------------------------------------------------
// T5.26 (audit parity 08.10.2026) — VYLOUČENÝ NOSIČ PŘI FAULU. Pravidla ř. 1882-1884: „If the sent
// off player was holding the ball, the ball bounces FROM THE SQUARE HE WAS STANDING IN when sent
// off.“ Dřív se pozice hráče nastavila na (−1,−1) dřív, než se míč pustil, takže se odrážel z pole
// mimo hřiště. Kostky: brnění 3+3 = dublet (neprorazí AV 8) ⇒ vyloučen; D8 = 7 (západ) ⇒ z (10,7)
// na (9,7). Stará mechanika: z (−1,−1) na západ = mimo hřiště ⇒ vhazování.
// ---------------------------------------------------------------------------
TEST(FoulHandler, T526EjectedCarriersBallBouncesFromHisSquare) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    gs.ball = BallState::carried({10, 7}, 1);

    FixedDiceRoller dice({3, 3, 3, 7});   // + protest Argue the call 3 = nic (P287)
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);

    ASSERT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED);
    EXPECT_TRUE(result.turnover);
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{9, 7}));
    EXPECT_EQ(dice.remaining(), 0u) << "jediný odraz, žádné vhazování";
}

// P192 review (1), 13.10.2026 -- vyloučený nosič: míč „bounces from the square he
// was standing in when sent off“ (ř. 1882-1884). Hráč je v tu chvíli už pryč;
// vrátí-li se míč na jeho pole, je prázdné a míč tam zůstane. Dřív tam vyloučený
// ještě STÁL, míč chytil a odnesl ho ze hřiště.
TEST(FoulHandler, P192BallBouncingBackToTheSquareOfASentOffCarrierIsNotCaughtByHim) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    gs.ball = BallState::carried({10, 7}, 1);
    // brnění 3+3 (dvojice => vyloučen). Odraz D8 = 3 (východ) -> (11,7), leží tam
    // faulovaný => odraz D8 = 7 (západ) -> (10,7), prázdné pole. (Kostka 6 je pro
    // starou mechaniku: vyloučený by chytal.)
    FixedDiceRoller dice({3, 3, 3, 3, 7, 6});   // + protest Argue the call 3 = nic (P287)
    resolveFoul(gs, 1, 12, dice, nullptr);
    ASSERT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED);
    EXPECT_FALSE(gs.ball.isHeld) << "vyloučený hráč míč nechytá";
    EXPECT_EQ(gs.ball.position, (Position{10, 7}));
    EXPECT_EQ(dice.remaining(), 1u);
}

// P287 (audit goblinů 10.11.2026): úplatek (ř. 2871-2879) a Argue the call (ř. 1091-1102) při vyloučení za faul.
TEST(FoulHandler, P287BribeCancelsTheSendOffAndTheTurnover) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    gs.homeTeam.bribes = 1;
    FixedDiceRoller dice({3, 3, 4});   // dublet, brnění drží; úplatek 4 ⇒ účinný
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.homeTeam.bribes, 0);
}

TEST(FoulHandler, P287ArgueTheCallSixSendsToReservesButStillTurnover) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    FixedDiceRoller dice({3, 3, 6});   // bez úplatku; protest 6 ⇒ do rezerv (ř. 1094-1096), turnover (ř. 1100-1101)
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_TRUE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH);
}

TEST(FoulHandler, P287ArgueTheCallOneEjectsTheHeadCoach) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    FixedDiceRoller dice({3, 3, 1});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED);
    EXPECT_TRUE(gs.homeTeam.headCoachEjected);
}

// P291 (uživatel 10.11.2026: „udělej ať se zeptá — člověk může některého hráče preferovat, ať zůstane“). Úplatek
// (ř. 2871-2879 „may use“) a Argue the call (ř. 1091-1102 „may argue“) volí kouč. Odpověď: bit 1 = úplatek,
// bit 2 = protest (0 nic, 1 úplatek, 2 protest, 3 obojí). Ptá se jen, když je co volit.
static GameState refereeFoulState(int bribes) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    gs.getTeamState(TeamSide::HOME).bribes = bribes;
    return gs;
}

TEST(FoulHandler, P291RozhodciSeZeptaKouce) {
    GameState gs = refereeFoulState(1);
    FixedDiceRoller dice({3, 3});
    CoachChoiceScope scope(TeamSide::HOME, {});
    try {
        resolveFoul(gs, 1, 12, dice, nullptr);
        FAIL() << "čekala se otázka";
    } catch (const CoachChoicePending& q) {
        EXPECT_EQ(q.question, CoachQuestion::REFEREE_CALL);
        EXPECT_EQ(q.playerId, 1);
        EXPECT_EQ(q.options, 0b1111) << "nic / úplatek / protest / obojí";
    }
}

TEST(FoulHandler, P291OdpovedNicHracVyloucenUplatekZustane) {
    GameState gs = refereeFoulState(1);
    FixedDiceRoller dice({3, 3});
    CoachChoiceScope scope(TeamSide::HOME, {0});
    auto r = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getTeamState(TeamSide::HOME).bribes, 1);
}

TEST(FoulHandler, P291OdpovedUplatekHracZustane) {
    GameState gs = refereeFoulState(1);
    FixedDiceRoller dice({3, 3, 4});
    CoachChoiceScope scope(TeamSide::HOME, {1});
    auto r = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_NE(gs.getPlayer(1).state, PlayerState::EJECTED);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getTeamState(TeamSide::HOME).bribes, 0);
}

TEST(FoulHandler, P291BezUplatkuNabidneJenProtest) {
    GameState gs = refereeFoulState(0);
    FixedDiceRoller dice({3, 3});
    CoachChoiceScope scope(TeamSide::HOME, {});
    try {
        resolveFoul(gs, 1, 12, dice, nullptr);
        FAIL() << "čekala se otázka";
    } catch (const CoachChoicePending& q) {
        EXPECT_EQ(q.options, (1 << 0) | (1 << 2));
    }
}

TEST(FoulHandler, P291SoupereSeNeptaAUplatekPouzije) {
    GameState gs = refereeFoulState(0);
    gs.getTeamState(TeamSide::AWAY).bribes = 1;
    gs.getPlayer(1).teamSide = TeamSide::AWAY;   // faulující AWAY, kouč HOME
    gs.getPlayer(12).teamSide = TeamSide::HOME;
    FixedDiceRoller dice({3, 3, 4});
    CoachChoiceScope scope(TeamSide::HOME, {});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getTeamState(TeamSide::AWAY).bribes, 0);
}

// Zbytky auditu parity 08.10.2026 (P182, nález 20), 19.11.2026. Sneaky Git ř. 8484-8486: „not ejected for
// rolling doubles on the Armour roll UNLESS THE ARMOUR ROLL WAS SUCCESSFUL“. Dřív Sneaky Git chránil vždy.
TEST(FoulHandler, SneakyGitEjectedWhenDoublesBreakArmour) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::SneakyGit);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // brnění 5+5 = 10 > 8 (dublet), zranění 3+4 = 7 omráčen, protest 3 = nic (P287)
    FixedDiceRoller dice({5, 5, 3, 4, 3});
    auto result = resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED);
    EXPECT_TRUE(result.turnover);
}

// Dublet na ZRANĚNÍ Sneaky Git nezmiňuje ⇒ běžné vyloučení (ř. 1877-1878); brnění navíc prorazilo.
TEST(FoulHandler, SneakyGitEjectedOnInjuryDoubles) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::SneakyGit);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    // brnění 6+4 = 10 > 8, zranění 3+3 = 6 (dublet) omráčen, protest 3 = nic
    FixedDiceRoller dice({6, 4, 3, 3, 3});
    resolveFoul(gs, 1, 12, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::EJECTED);
}
