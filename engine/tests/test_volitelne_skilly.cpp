// Volitelné dovednosti jako otázka kouči (uživatel 14.12.2026: „bb nachystej všech 5 bodů na to at jsou správně
// implementované jako volitelné“) — Shadowing, Dodge na Defender Stumbles, Break Tackle, Kick, Dump-Off. AI rozhoduje
// heuristikou, kouč v živé partii odpovídá (CoachChoiceScope). PHP protějšky: ShadowingKoucTest a další.
#include <gtest/gtest.h>
#include "test_support.h"
#include "bb/move_handler.h"
#include "bb/helpers.h"
#include "bb/coach_choice.h"
#include "bb/block_handler.h"
#include "bb/pathfinder.h"

using namespace bb;
using bb::test::placePlayer;

namespace {

// Domácí AG 3 MA 6 (id 1) na (5,5) uhýbá na (4,5) (cíl 3+, hod 4 projde); hosté se Shadowing MA 6 (id 12) na (6,5).
GameState shadowState(bool two = false) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::Shadowing);
    if (two) {
        placePlayer(gs, 13, {6, 6}, TeamSide::AWAY);
        gs.getPlayer(13).skills.add(SkillName::Shadowing);
        gs.getPlayer(13).stats.movement = 7;
    }
    return gs;
}

}  // namespace

// Shadowing (ř. 8455-8469): AI vstoupí; kouč po úspěšném hodu (1+1 + 6 − 6 = 2 ≤ 7) smí zůstat.
TEST(VolitelneShadowing, AiFollowsCoachMayStay) {
    {
        auto gs = shadowState();
        FixedDiceRoller dice({4, 1, 1});
        resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
    }
    {
        auto gs = shadowState();
        FixedDiceRoller dice({4, 1, 1});
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_SHADOWING);
            EXPECT_EQ(q.playerId, 12);
            EXPECT_EQ(q.target, 505);
        }
    }
    auto gs = shadowState();
    FixedDiceRoller dice({4, 1, 1});
    CoachChoiceScope scope(TeamSide::AWAY, {0});
    resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{6, 5})) << "kouč: zůstat";
    EXPECT_EQ(gs.getPlayer(1).position, (Position{4, 5}));
}

// Dva stínující: zkusí jen jeden (ř. 8468-8469). AI vyšší MA; kouč odmítne prvního (MA 7) a vezme druhého.
TEST(VolitelneShadowing, OnlyOneOfTwoAttempts) {
    {
        auto gs = shadowState(true);
        FixedDiceRoller dice({4, 1, 1});
        resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(13).position, (Position{5, 5})) << "AI: MA 7";
        EXPECT_EQ(gs.getPlayer(12).position, (Position{6, 5}));
    }
    auto gs = shadowState(true);
    FixedDiceRoller dice({4, 1, 1});
    CoachChoiceScope scope(TeamSide::AWAY, {0, 1, 1});   // 13 ne, 12 zkusí, vstoupí
    resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
    EXPECT_EQ(gs.getPlayer(13).position, (Position{6, 6}));
}

// Break Tackle (ř. 7987-7991 „MAY use his Strength … once per turn“): ST 4, AG 2 na (5,5) → (4,5): s AG 4+, se ST 2+;
// hod 2. AI použije; kouč smí šetřit (pak pád a Break Tackle zůstane). Volí se PO hodu (uživatel 15.12.2026).
namespace {
GameState breakTackleState() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    gs.getPlayer(1).stats.strength = 4;
    gs.getPlayer(1).stats.agility = 2;
    gs.getPlayer(1).skills.add(SkillName::BreakTackle);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    return gs;
}
}  // namespace

TEST(VolitelneBreakTackle, AiUsesCoachMaySave) {
    {
        auto gs = breakTackleState();
        FixedDiceRoller dice({2});
        EXPECT_FALSE(resolveMoveStep(gs, 1, {4, 5}, dice, nullptr).turnover);
        EXPECT_TRUE(gs.getPlayer(1).breakTackleUsedThisTurn);
    }
    {
        auto gs = breakTackleState();
        FixedDiceRoller dice({2});
        CoachChoiceScope scope(TeamSide::HOME, {});
        try {
            resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_BREAK_TACKLE);
            EXPECT_EQ(q.roll, 2) << "otázka až po hodu";
            EXPECT_EQ(q.target, 4) << "cíl bez Break Tackle";
        }
    }
    auto gs = breakTackleState();
    gs.getTeamState(TeamSide::HOME).rerolls = 1;
    FixedDiceRoller dice({2, 1, 1, 1, 1});
    CoachChoiceScope scope(TeamSide::HOME, {0, 0});   // šetřit; přehoz nechat — a na týž hod se znovu neptá
    EXPECT_TRUE(resolveMoveStep(gs, 1, {4, 5}, dice, nullptr).turnover);
    EXPECT_FALSE(gs.getPlayer(1).breakTackleUsedThisTurn);
}

// Po hodu (uživatel 15.12.2026: „break tackle can be used after dodge roll for seeing if it actually helps“): hod 5
// projde i s AG ⇒ Break Tackle zůstane a kouče se nikdo neptá; hod 1 neprojde ani se ST ⇒ taky ne. Po přehozu Dodge
// (1 → 3) ho AI použije na přehozený hod.
TEST(VolitelneBreakTackle, DecidedAfterTheRollOnlyWhenItHelps) {
    {
        auto gs = breakTackleState();
        FixedDiceRoller dice({5});
        CoachChoiceScope scope(TeamSide::HOME, {});
        EXPECT_FALSE(resolveMoveStep(gs, 1, {4, 5}, dice, nullptr).turnover);
        EXPECT_FALSE(gs.getPlayer(1).breakTackleUsedThisTurn);
    }
    {
        auto gs = breakTackleState();
        gs.getPlayer(1).skills.add(SkillName::Dodge);
        FixedDiceRoller dice({1, 3});
        EXPECT_FALSE(resolveMoveStep(gs, 1, {4, 5}, dice, nullptr).turnover);
        EXPECT_TRUE(gs.getPlayer(1).breakTackleUsedThisTurn);
        EXPECT_TRUE(gs.getPlayer(1).dodgeRerollUsedThisTurn);
    }
}

// Kick (ř. 8211-8213 „you MAY choose to halve the number of squares that the ball scatters“): AI půlí, kouč kopajících
// volí po hodu rozptylu (zná obě místa dopadu). Hosté kopou, kopáč s Kick na (18,7) mimo lajnu a křídla.
#include "bb/kickoff_handler.h"
namespace {
GameState kickState() {
    GameState gs;
    gs.phase = GamePhase::KICKOFF;
    gs.kickingTeam = TeamSide::AWAY;
    gs.activeTeam = TeamSide::AWAY;
    placePlayer(gs, 12, {18, 7}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::Kick);
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    return gs;
}
int kickDist(const std::vector<GameEvent>& ev) {
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::KICKOFF) return e.roll;
    return -1;
}
}  // namespace

TEST(VolitelneKick, AiHalvesCoachMayNot) {
    {
        auto gs = kickState();
        FixedDiceRoller dice(std::vector<int>(40, 6));
        std::vector<GameEvent> ev;
        resolveKickoff(gs, dice, &ev);
        EXPECT_EQ(kickDist(ev), 3) << "AI: 6 → 3";
    }
    {
        auto gs = kickState();
        FixedDiceRoller dice(std::vector<int>(40, 6));
        CoachChoiceScope scope(TeamSide::AWAY, {0});   // P376: napřed pole výkopu (0 = pole enginu)
        try {
            resolveKickoff(gs, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_KICK);
            EXPECT_EQ(q.roll, 6);
            EXPECT_NE(q.target, q.otherId) << "dvě různá místa dopadu";
        }
    }
    auto gs = kickState();
    FixedDiceRoller dice(std::vector<int>(40, 6));
    CoachChoiceScope scope(TeamSide::AWAY, {0, 0}, /*bothSides=*/false);   // pole enginu; celý rozptyl
    std::vector<GameEvent> ev;
    try {
        resolveKickoff(gs, dice, &ev);
    } catch (const CoachChoicePending&) {
        // další otázky výkopu (tabulka …) test nezajímají
    }
    EXPECT_EQ(kickDist(ev), 6) << "kouč: celý rozptyl";
}

// P376 (uživatel 15.12.2026 „2 ano“; ř. 261-264 „the coach of the kicking team places the ball in any square in the
// opponent's half“): kouč kopajících pole zadá (`setManualKickTarget`), jinak otázka KICK_TARGET s polem enginu.
// AI se neptá nikdo. Pole mimo půlku přijímajících (20,7) se nepoužije ⇒ otázka. PHP KickTargetKoucTest.
static Position kickAimedAt(const std::vector<GameEvent>& ev) {
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::KICKOFF) return e.from;
    return {-1, -1};
}

TEST(VolitelneKick, CoachPlacesTheBall) {
    {
        auto gs = kickState();
        FixedDiceRoller dice(std::vector<int>(40, 6));
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolveKickoff(gs, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::KICK_TARGET);
            EXPECT_EQ(q.target / 100, 5) << "pole enginu v půlce domácích (P407c: s Kick 5 od zadní lajny)";
        }
    }
    {   // pole zadané předem ⇒ bez otázky na pole; Kick: půlit (1)
        auto gs = kickState();
        FixedDiceRoller dice(std::vector<int>(40, 6));
        setManualKickTarget({4, 3});
        CoachChoiceScope scope(TeamSide::AWAY, {1}, /*bothSides=*/false);
        std::vector<GameEvent> ev;
        try {
            resolveKickoff(gs, dice, &ev);
        } catch (const CoachChoicePending&) {
            // další otázky výkopu test nezajímají
        }
        EXPECT_EQ(kickAimedAt(ev), (Position{4, 3}));
    }
    auto gs = kickState();   // mimo půlku přijímajících se nepoužije ⇒ otázka
    FixedDiceRoller dice(std::vector<int>(40, 6));
    setManualKickTarget({20, 7});
    CoachChoiceScope scope(TeamSide::AWAY, {});
    try {
        resolveKickoff(gs, dice, nullptr);
        FAIL() << "čekala se otázka";
    } catch (const CoachChoicePending& q) {
        EXPECT_EQ(q.question, CoachQuestion::KICK_TARGET);
    }
}

// Dump-Off (ř. 8093-8103; P375 — dřív v C++ chyběl, P311): AI hází, jen když je riziko přihrávky menší než riziko
// bloku; kouč nosiče volí komu / nic. Útočník domácí (5,5), nosič hostů s Dump-Off AG 3 (6,5), spoluhráči (8,5) a (8,7).
#include "bb/block_handler.h"
#include "bb/pathfinder.h"
namespace {
GameState dumpOffState(int attST, bool carrierBlock) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    gs.getPlayer(1).stats.strength = static_cast<int8_t>(attST);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::DumpOff);
    if (carrierBlock) gs.getPlayer(12).skills.add(SkillName::Block);
    placePlayer(gs, 13, {8, 5}, TeamSide::AWAY);
    placePlayer(gs, 14, {8, 7}, TeamSide::AWAY);
    gs.ball = BallState::carried({6, 5}, 12);
    return gs;
}
bool dumped(const std::vector<GameEvent>& ev) {
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::SKILL_USED && e.roll == static_cast<int>(SkillName::DumpOff)) return true;
    return false;
}
}  // namespace

TEST(VolitelneDumpOff, AiThrowsOnlyWhenTheBlockIsRiskier) {
    {
        auto gs = dumpOffState(3, true);   // stejná síla, nosič s Block ⇒ blok méně riskantní
        FixedDiceRoller dice(std::vector<int>(20, 3));
        std::vector<GameEvent> ev;
        resolveBlock(gs, BlockParams{1, 12, false, false}, dice, &ev);
        EXPECT_FALSE(dumped(ev));
    }
    auto gs = dumpOffState(7, false);   // 3 kostky, volí útočník
    FixedDiceRoller dice({4, 4, 3, 3, 3, 3, 3, 3});   // přihrávka 4 (cíl 4+), chytání 4 (3+), blok Pushed
    std::vector<GameEvent> ev;
    resolveBlock(gs, BlockParams{1, 12, false, false}, dice, &ev);
    EXPECT_TRUE(dumped(ev));
    EXPECT_EQ(gs.ball.carrierId, 13);
}

TEST(VolitelneDumpOff, CoachChoosesWhomOrNobody) {
    {
        auto gs = dumpOffState(7, false);
        FixedDiceRoller dice(std::vector<int>(20, 3));
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolveBlock(gs, BlockParams{1, 12, false, false}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::DUMP_OFF_TARGET);
            EXPECT_EQ(q.roll, 2);
            EXPECT_EQ(q.target, 1) << "AI doporučí prvního";
        }
    }
    {
        auto gs = dumpOffState(7, false);
        FixedDiceRoller dice(std::vector<int>(20, 3));
        CoachChoiceScope scope(TeamSide::AWAY, {0});
        std::vector<GameEvent> ev;
        resolveBlock(gs, BlockParams{1, 12, false, false}, dice, &ev);
        EXPECT_FALSE(dumped(ev));
    }
    auto gs = dumpOffState(7, false);
    FixedDiceRoller dice({4, 4, 3, 3, 3, 3, 3, 3});
    CoachChoiceScope scope(TeamSide::AWAY, {2});
    resolveBlock(gs, BlockParams{1, 12, false, false}, dice, nullptr);
    EXPECT_EQ(gs.ball.carrierId, 14);
}

// P377 (uživatel 15.12.2026: „AI may opt to not use for preventing surf“): AI obránce s Dodge na Defender Stumbles
// (kostka 5) Dodge nepoužije, když by vestoje zůstal na krajní řadě v dosahu další rány. Útočník (10,2) tlačí hosta
// z (10,1) na řadu 0; domácí id 3 na (14,5) ještě nehrál a blitz je volný ⇒ dojde. Brnění 1+1 drží.
namespace {
GameState surfState() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 2}, TeamSide::HOME);
    placePlayer(gs, 3, {14, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {10, 1}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::Dodge);
    return gs;
}
PlayerState stumble(GameState& gs) {
    FixedDiceRoller dice({5, 1, 1, 1, 1});
    BlockParams params{1, 12, false, false};
    resolveBlock(gs, params, dice, nullptr);
    return gs.getPlayer(12).state;
}
}  // namespace

TEST(VolitelneDodgeSurf, AiDeclinesDodgeOnTheEdgeWithinReach) {
    takeDodgeDeclinedForSurf();
    auto gs = surfState();
    EXPECT_EQ(stumble(gs), PlayerState::PRONE) << "na kraji v dosahu blitzu: radši ležet";
    EXPECT_EQ(gs.getPlayer(12).position.y, 0);
    EXPECT_EQ(takeDodgeDeclinedForSurf(), 1);
}

TEST(VolitelneDodgeSurf, AiKeepsDodgeWhenNobodyCanHitAgain) {
    {
        auto gs = surfState();
        gs.getTeamState(TeamSide::HOME).blitzUsedThisTurn = true;   // id 3 daleko, blitz pryč
        EXPECT_EQ(stumble(gs), PlayerState::STANDING);
    }
    {
        auto gs = surfState();
        gs.getPlayer(3).hasActed = true;
        EXPECT_EQ(stumble(gs), PlayerState::STANDING);
    }
    {
        auto gs = surfState();   // mimo kraj: z (10,6) na řadu 7
        gs.getPlayer(1).position = {10, 5};
        gs.getPlayer(12).position = {10, 6};
        EXPECT_EQ(stumble(gs), PlayerState::STANDING);
    }
    {
        auto gs = surfState();   // nosič: sražený míč ztratí jistě ⇒ Dodge
        gs.ball.isHeld = true;
        gs.ball.carrierId = 12;
        gs.ball.position = {10, 1};
        EXPECT_EQ(stumble(gs), PlayerState::STANDING);
    }
    {
        auto gs = surfState();   // Stand Firm: do davu ho nikdo nepošle
        gs.getPlayer(12).skills.add(SkillName::StandFirm);
        EXPECT_EQ(stumble(gs), PlayerState::STANDING);
    }
}

// Frenzy útočník bez dalších soupeřů: po povinném follow-upu druhý blok z kraje do davu ⇒ Dodge ne.
TEST(VolitelneDodgeSurf, FrenzyFollowUpCounts) {
    auto gs = surfState();
    gs.getPlayer(3).hasActed = true;
    gs.getPlayer(1).skills.add(SkillName::Frenzy);
    EXPECT_EQ(stumble(gs), PlayerState::PRONE);
}

// Rána z úhlopříčky od lajny posune podél lajny (volné pole na hřišti má přednost, ř. 639, 650-651) ⇒ Dodge ano.
// Ork id 5 (nehrál) na (12,1), blitz pryč: z žádného pole kolem dopadu rána do davu nepošle. Úniková pole obsazená
// (orkové 6, 7 už hráli na (9,0), (11,0)) a ork 5 na (11,1) ⇒ z úhlopříčky do davu ⇒ Dodge ne. PHP týmiž testy.
TEST(VolitelneDodgeSurf, OnlySquaresThatPushIntoTheCrowdCount) {
    {
        auto gs = surfState();
        gs.getPlayer(3).hasActed = true;
        gs.getTeamState(TeamSide::HOME).blitzUsedThisTurn = true;
        placePlayer(gs, 5, {12, 1}, TeamSide::HOME);
        EXPECT_EQ(stumble(gs), PlayerState::STANDING);
    }
    auto gs = surfState();
    gs.getPlayer(3).hasActed = true;
    gs.getTeamState(TeamSide::HOME).blitzUsedThisTurn = true;
    placePlayer(gs, 5, {11, 1}, TeamSide::HOME);
    placePlayer(gs, 6, {9, 0}, TeamSide::HOME);
    placePlayer(gs, 7, {11, 0}, TeamSide::HOME);
    gs.getPlayer(6).hasActed = true;
    gs.getPlayer(7).hasActed = true;
    EXPECT_EQ(stumble(gs), PlayerState::PRONE);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{10, 0}));
}

// P379 (uživatel 15.12.2026: „crowd push … proveď“): AI chystá odtlačení do davu (ř. 639, 650-651). PHP PripravaDavuTest.
#include "bb/action_resolver.h"
namespace {
// Domácí 1 (12,2) bije hosta 12 (12,1), kostka 3 = Pushed; (11,0) a (13,0) drží domácí, kteří už hráli ⇒ host na (12,0).
// Domácí 3 na (15,4) ještě nehrál a blitz je volný ⇒ z uvolněného (12,1) ho rána pošle do davu.
GameState surfSetupState(bool blitzGone) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {12, 2}, TeamSide::HOME);
    placePlayer(gs, 12, {12, 1}, TeamSide::AWAY);
    placePlayer(gs, 3, {15, 4}, TeamSide::HOME);
    placePlayer(gs, 4, {11, 0}, TeamSide::HOME);
    placePlayer(gs, 5, {13, 0}, TeamSide::HOME);
    gs.getPlayer(4).hasActed = true;
    gs.getPlayer(5).hasActed = true;
    gs.getTeamState(TeamSide::HOME).blitzUsedThisTurn = blitzGone;
    return gs;
}
}  // namespace

TEST(PripravaDavu, NoFollowUpFromTheSidelineWhenATeammateCanHitFromInside) {
    for (const bool blitzGone : {false, true}) {
        auto gs = surfSetupState(blitzGone);
        FixedDiceRoller dice({3, 1, 1});
        BlockParams params{1, 12, false, false};
        resolveBlock(gs, params, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(12).position, (Position{12, 0}));
        EXPECT_EQ(gs.getPlayer(1).position, blitzGone ? (Position{12, 1}) : (Position{12, 2}))
            << (blitzGone ? "bez blitzu nikdo nedojde ⇒ follow-up" : "pole zevnitř zůstává volné");
    }
}

// Host stojí na lajně (12,0); blitzující z (15,3) dojde bez hodu na (13,1), (13,0) i (12,1). Jen rána z (12,1) pošle
// do davu; z úhlopříčky / podél lajny jde host na volné (11,0).
TEST(PripravaDavu, BlitzBlocksFromTheSquareThatPushesIntoTheCrowd) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {15, 3}, TeamSide::HOME);
    placePlayer(gs, 12, {12, 0}, TeamSide::AWAY);
    Position sq;
    ASSERT_TRUE(surfBlitzSquare(gs, gs.getPlayer(1), {12, 0}, 0, sq));
    EXPECT_EQ(sq, (Position{12, 1}));
    FixedDiceRoller dice({3, 1, 1, 1, 1, 1, 1});
    Action a;
    a.type = ActionType::BLITZ; a.playerId = 1; a.targetId = 12;
    resolveAction(gs, a, dice, nullptr);
    EXPECT_FALSE(gs.getPlayer(12).position.isOnPitch()) << "host v davu";
}

// P379b (uživatel 16.12.2026: „sražení nosiče > surf nosiče > surf jiného > vše ostatní“; „1 ano“ = surf se počítá jako
// úspěch stejně jako sražení). Z pole rány do davu (ř. 639, 650-651) uspěje každá stěna, která obránce odtlačí: Defender
// Down, Defender Stumbles, Pushed ×2 = 4/6 (uživatel 16.12.: „ta šance je 4/6“; Both Down nikoho neodtlačí). Jinde bez
// dovedností sražení DD, DS, BD = 3/6.
#include "bb/macro_actions.h"
namespace {
// Host 12 na lajně (12,0). Domácí 2 z (9,1) dojde bez hodu jen na (11,1): host jde na volné (13,0), do davu ne; pole
// (12,1) by stálo úhyb (zóny hosta 12, nebo hosta 14 na (11,3)) ⇒ P379 tam nejde. Domácí 3
// z (15,3) dojde bez hodu na (12,1), odkud rána pošle do davu. Nikdo nesousedí s cílem ⇒ žádné asistence, 1 kostka. Míč drží host 13 daleko (3,10), nebo host 12 (nosič).
GameState surfPickState(bool targetCarries) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 2, {9, 1}, TeamSide::HOME);
    placePlayer(gs, 14, {11, 3}, TeamSide::AWAY);
    placePlayer(gs, 3, {15, 3}, TeamSide::HOME);
    placePlayer(gs, 12, {12, 0}, TeamSide::AWAY);
    placePlayer(gs, 13, {3, 10}, TeamSide::AWAY);
    gs.ball.isHeld = true;
    gs.ball.carrierId = targetCarries ? 12 : 13;
    gs.ball.position = gs.getPlayer(gs.ball.carrierId).position;
    return gs;
}
int whoBlitzed(GameState gs) {
    FixedDiceRoller dice(std::vector<int>(40, 4));
    greedyExpandMacro(gs, Macro{MacroType::BLITZ, -1, 12, {-1, -1}}, dice);
    if (gs.getPlayer(3).position != Position{15, 3}) return 3;
    return gs.getPlayer(2).position != Position{9, 1} ? 2 : 0;
}
}  // namespace

TEST(PripravaDavu, SurfCountsAsSuccessOfTheBlitz) {
    auto gs = surfPickState(false);
    EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(3), gs.getPlayer(12)), 4.0 / 6.0, 1e-9) << "z pole rány do davu";
    const double plain = blitzKnockOddsForTest(gs, gs.getPlayer(2), gs.getPlayer(12));
    gs.getPlayer(12).skills.add(SkillName::StandFirm);
    EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(3), gs.getPlayer(12)), 3.0 / 6.0, 1e-9) << "Stand Firm: dav ne";
    EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(2), gs.getPlayer(12)), plain, 1e-9)
        << "z pole, odkud rána do davu nepošle, se nic nemění";
}

TEST(PripravaDavu, BlitzerWhoSurfsIsPicked) {
    EXPECT_EQ(whoBlitzed(surfPickState(false)), 3) << "surf jiného hráče: 4/6 proti 3/6";
    auto gs = surfPickState(true);
    EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(3), gs.getPlayer(12)), 3.0 / 6.0, 1e-9)
        << "na nosiče rozhoduje sražení, surf jen při shodě";
    EXPECT_EQ(whoBlitzed(gs), 3) << "stejná šance srazit nosiče ⇒ přednost má ten, kdo ho pošle do davu";
    // Domácí 2 ST 3 proti 2 = 2 kostky (sražení 3/4); domácí 3 se ST 2 jen 1 kostka (sražení 1/2, surf 4/6)
    //   ⇒ sražení nosiče má přednost před surfem nosiče.
    gs.getPlayer(12).stats.strength = 2;
    gs.getPlayer(3).stats.strength = 2;
    EXPECT_EQ(whoBlitzed(gs), 2);
}

// P379c (nezávislá kontrola P379b 19.12.2026, situace S6/S6b; uživatel 18.12.: „surf protihráče před sražením — souhlasím“):
// na ne-nosiče má přednost blitzující, který ho pošle do davu (domácí 3 z (12,1), 1 kostka, surf 4/6), před tím, kdo ho
// spíš srazí, ale do davu nepošle (domácí 2 stojí vedle na (11,0) ⇒ odtlačí ho podél lajny; ST 4 = 2 kostky, ST 7 = 3 kostky).
TEST(PripravaDavu, SurfOfOtherPlayerBeatsLikelierKnockdown) {
    for (int8_t st : {int8_t{4}, int8_t{7}}) {
        GameState gs = surfPickState(false);
        gs.getPlayer(2).position = {11, 0};
        gs.getPlayer(2).stats.strength = st;
        gs.getPlayer(3).stats.strength = 2;   // domácí 3: ST 2 ⇒ 1 kostka, surf 4/6
        ASSERT_GT(blitzKnockOddsForTest(gs, gs.getPlayer(2), gs.getPlayer(12)),
                  blitzKnockOddsForTest(gs, gs.getPlayer(3), gs.getPlayer(12)))
            << "situace musí stavět vyšší šanci sražení proti surfu (ST " << int{st} << ")";
        FixedDiceRoller dice(std::vector<int>(40, 4));
        greedyExpandMacro(gs, Macro{MacroType::BLITZ, -1, 12, {-1, -1}}, dice);
        EXPECT_NE(gs.getPlayer(3).position, (Position{15, 3})) << "blitzuje ten, kdo surfuje (ST " << int{st} << ")";
    }
}

// P379b: v obraně nabídka BLITZ (dva cíle) v pořadí nosič > surf jiného hráče > ostatní. Host 15 (ST 2, 2 kostky, u kraje
// na (17,2)) dřív předběhl hosta 12, kterého domácí 3 z (12,1) pošle do davu. Domácí 4 sousedí s nosičem (blok zdarma
// ⇒ P249 nabídku nezužuje jen na nosiče).
TEST(PripravaDavu, OfferPutsTheCarrierFirstThenTheSurf) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 3, {15, 3}, TeamSide::HOME);
    placePlayer(gs, 12, {12, 0}, TeamSide::AWAY);
    placePlayer(gs, 13, {16, 7}, TeamSide::AWAY);
    placePlayer(gs, 15, {17, 2}, TeamSide::AWAY);
    gs.getPlayer(15).stats.strength = 2;
    placePlayer(gs, 4, {17, 8}, TeamSide::HOME);
    gs.ball.isHeld = true;
    gs.ball.carrierId = 13;
    gs.ball.position = {16, 7};
    std::vector<Macro> macros;
    getAvailableMacros(gs, macros);
    std::vector<int> targets;
    for (const Macro& m : macros)
        if (m.type == MacroType::BLITZ) targets.push_back(m.targetId);
    EXPECT_EQ(targets, (std::vector<int>{13, 12}));
}

// ───────────── P385 A4 (uživatel 19.12.2026 „doplň otázky kouči“): tři volby kouče, které PHP web má ─────────────
#include "bb/kickoff_handler.h"
#include "bb/pass_handler.h"
#include "bb/ball_and_chain_handler.h"
namespace {
// Přijímající domácí: id 1 (3,7) nejhlouběji, id 2 (10,7) blíž lajně, id 3 (5,5) No Hands. Kopající hosté.
GameState touchbackState() {
    GameState gs;
    gs.phase = GamePhase::KICKOFF;
    gs.kickingTeam = TeamSide::AWAY;
    gs.activeTeam = TeamSide::AWAY;
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 3, {5, 5}, TeamSide::HOME);
    gs.getPlayer(3).skills.add(SkillName::NoHands);
    placePlayer(gs, 12, {18, 7}, TeamSide::AWAY);
    return gs;
}
}  // namespace

// Ř. 280-282 „the receiving coach … must give the ball to any player in his team“: AI dá nejhlubšímu, kouč volí sám.
TEST(KoucTouchback, CoachGivesTheBallToAnyStandingPlayerWithHands) {
    {
        auto gs = touchbackState();
        FixedDiceRoller dice({});
        awardTouchback(gs, TeamSide::HOME, dice, nullptr);
        EXPECT_EQ(gs.ball.carrierId, 1) << "AI: nejhlubší";
    }
    {
        auto gs = touchbackState();
        FixedDiceRoller dice({});
        CoachChoiceScope scope(TeamSide::HOME, {});
        try {
            awardTouchback(gs, TeamSide::HOME, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::TOUCHBACK_PLAYER);
            EXPECT_EQ(q.roll, 2) << "No Hands míč nést nesmí";
            EXPECT_EQ(q.target, 1);
        }
    }
    EXPECT_EQ(touchbackCandidates(touchbackState(), TeamSide::HOME), (std::vector<int>{1, 2}));
    auto gs = touchbackState();
    FixedDiceRoller dice({});
    CoachChoiceScope scope(TeamSide::HOME, {2});
    awardTouchback(gs, TeamSide::HOME, dice, nullptr);
    EXPECT_EQ(gs.ball.carrierId, 2);
}

// Ř. 8338-8342 „is allowed to move“: kouč hráče s Pass Block volí cíl (nebo zůstat); AI jde do nejlepšího.
// Házeč domácí (5,5) → chytající (11,5); host s Pass Block (8,8). Kostky 1 = zachycení nevyjde.
TEST(KoucPassBlock, CoachChoosesTheDestinationOrStays) {
    auto setup = [] {
        GameState gs;
        gs.phase = GamePhase::PLAY;
        gs.activeTeam = TeamSide::HOME;
        placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
        placePlayer(gs, 2, {11, 5}, TeamSide::HOME);
        gs.ball = BallState::carried({5, 5}, 1);
        placePlayer(gs, 12, {8, 8}, TeamSide::AWAY);
        gs.getPlayer(12).skills.add(SkillName::PassBlock);
        return gs;
    };
    const auto offer = passBlockTargets(setup(), setup().getPlayer(12), {5, 5}, {11, 5});
    ASSERT_GE(offer.targets.size(), 2u);
    EXPECT_TRUE(offer.aiMoves);
    {
        auto gs = setup();
        FixedDiceRoller dice(std::vector<int>(20, 4));
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolvePass(gs, 1, {11, 5}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::PASS_BLOCK_TARGET);
            EXPECT_EQ(q.playerId, 12);
            EXPECT_EQ(q.roll, static_cast<int>(offer.targets.size()));
            EXPECT_EQ(q.target, 1);
            ASSERT_EQ(q.squares.size(), offer.targets.size());
            EXPECT_EQ(q.squares[1], offer.targets[1].at);
        }
    }
    {
        auto gs = setup();
        FixedDiceRoller dice({1, 4, 4, 4, 4, 4, 4});
        CoachChoiceScope scope(TeamSide::AWAY, {0}, /*bothSides=*/false);
        resolvePass(gs, 1, {11, 5}, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(12).position, (Position{8, 8})) << "0 = zůstat";
    }
    auto gs = setup();
    FixedDiceRoller dice({1, 4, 4, 4, 4, 4, 4});
    CoachChoiceScope scope(TeamSide::AWAY, {2}, /*bothSides=*/false);
    resolvePass(gs, 1, {11, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, offer.targets[1].at) << "druhý cíl nabídky";
}

// Ř. 7810-7812: šablonu B&C natáčí kouč. B&C (10,7) MA 1, soupeř daleko na (20,7) ⇒ AI míří +x (směr 1); kouč zvolí
// −x (směr 2), kostka 3 = rovně ⇒ (9,7).
TEST(KoucBallAndChain, CoachTurnsTheTemplate) {
    auto setup = [] {
        GameState gs;
        gs.phase = GamePhase::PLAY;
        gs.activeTeam = TeamSide::HOME;
        placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 1, 7, 1, 8);
        gs.getPlayer(1).skills.add(SkillName::BallAndChain);
        gs.getPlayer(1).skills.add(SkillName::NoHands);
        placePlayer(gs, 12, {20, 7}, TeamSide::AWAY);
        return gs;
    };
    {
        auto gs = setup();
        FixedDiceRoller dice({3});
        CoachChoiceScope scope(TeamSide::HOME, {});
        try {
            resolveBallAndChain(gs, 1, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::BNC_ORIENTATION);
            EXPECT_EQ(q.target, 1) << "AI k soupeři (+x)";
        }
    }
    {
        auto gs = setup();
        FixedDiceRoller dice({3});
        CoachChoiceScope scope(TeamSide::HOME, {0, 0});   // směr AI; GFI ne
        resolveBallAndChain(gs, 1, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
    }
    auto gs = setup();
    FixedDiceRoller dice({3});
    CoachChoiceScope scope(TeamSide::HOME, {2, 0});
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{9, 7}));
}

// ───────────── P380 (nález 16.12., review P379c nález 3): kostky a stěny blitzu z pole, kam blitz DOJDE ─────────────
// Dřív `estimateBlitzOdds` brala pole dopadu ze staré hladové cesty (`estimateApproachFailChance`), hra jde
// `blitzLandingSquare` (P379 pole rány do davu). S13 nezávislé kontroly: domácí 3 (15,3) ST3 blitzuje hosta 12 na
// krajní řadě (12,0); host 16 na (14,0). Hladová cesta končí na (13,1) vedle 16 ⇒ asistence obránce, 2 kostky volí
// obránce (4/6)² = 0,444; hra dojde na (12,1), kde 16 nesousedí ⇒ 1 kostka, surf 4/6.
TEST(BlitzZPoleDopadu, DiceFromTheSquareTheBlitzReaches) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 3, {15, 3}, TeamSide::HOME);
    placePlayer(gs, 12, {12, 0}, TeamSide::AWAY);
    placePlayer(gs, 16, {14, 0}, TeamSide::AWAY);
    placePlayer(gs, 13, {3, 10}, TeamSide::AWAY);
    gs.ball = BallState::carried({3, 10}, 13);
    Position landing;
    ASSERT_TRUE(blitzLandingSquare(gs, gs.getPlayer(3), {12, 0}, landing));
    ASSERT_EQ(landing.distanceTo({14, 0}), 2) << "fixture: hra dojde na pole bez asistence obránce";
    EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(3), gs.getPlayer(12)), 4.0 / 6.0, 1e-9);
}

// Juggernaut + Wrestle na nosiče na krajní řadě (ř. 8191-8195): Both Down jako Pushed, když odtlačení pošle nosiče do
// davu (`juggernautWrestleKeepsBothDown`) — náhled odtlačení se dívá z pole rány. Domácí 3 (16,0) jde k nosiči 12 na
// (12,0): hra bije z pole, odkud odtlačení míří do davu ⇒ Both Down = Pushed, sražení jen DD + DS = 2/6. Dřív náhled
// z PŮVODNÍHO pole (16,0) (tlačí podél řady na volné pole ⇒ bez davu) ⇒ Wrestle, Both Down = oba k zemi = 3/6.
TEST(BlitzZPoleDopadu, JuggernautPreviewFromTheLandingSquare) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 3, {16, 0}, TeamSide::HOME);
    gs.getPlayer(3).skills.add(SkillName::Juggernaut);
    gs.getPlayer(3).skills.add(SkillName::Wrestle);
    placePlayer(gs, 12, {12, 0}, TeamSide::AWAY);
    gs.ball = BallState::carried({12, 0}, 12);
    Position landing;
    ASSERT_TRUE(blitzLandingSquare(gs, gs.getPlayer(3), {12, 0}, landing));
    GameState at = gs;
    at.getPlayer(3).position = landing;
    ASSERT_TRUE(blockPushesIntoCrowd(at, landing, {12, 0})) << "fixture: z pole dopadu do davu";
    EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(3), gs.getPlayer(12)), 2.0 / 6.0, 1e-9);
}

// ───────────── P381 měřidlo (obrana před surfem): pozitivní kontrola ─────────────
// Domácí 2 na krajní řadě (12,0), domácí 3 uvnitř (12,5); hosté na tahu: 12 na (12,3) dojde k (12,1) a rána z něj
// pošle domácího 2 do davu. Stand Firm (bez Juggernautu soupeře) surf zastaví ⇒ na kraji, ale ne v dosahu.
TEST(P381Meridlo, EdgeExposureCountsOnlySurfableEdgePlayers) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::AWAY;
    placePlayer(gs, 2, {12, 0}, TeamSide::HOME);
    placePlayer(gs, 3, {12, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {12, 3}, TeamSide::AWAY);
    gs.ball = BallState::carried({12, 0}, 2);
    EdgeExposure e = edgeSurfExposure(gs, TeamSide::HOME);
    EXPECT_EQ(e.onEdge, 1);
    EXPECT_EQ(e.exposed, 1);
    EXPECT_TRUE(e.carrierExposed);
    gs.getPlayer(2).skills.add(SkillName::StandFirm);
    e = edgeSurfExposure(gs, TeamSide::HOME);
    EXPECT_EQ(e.onEdge, 1);
    EXPECT_EQ(e.exposed, 0);
    EXPECT_TRUE(e.carrierOnEdge);
    EXPECT_FALSE(e.carrierExposed);
}

// P381 rozpad (19.12.2026): PROČ hráč v dosahu surfu na kraji stojí — sám tam došel (hasMoved), jednal bez pohybu
// (blok z místa), nejednal a je v soupeřově zóně (utéct = úhyb), nejednal a byl volný (mohl odejít bez hodu).
TEST(P381Meridlo, ExposureSplitsByWhyThePlayerStaysOnTheEdge) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::AWAY;
    placePlayer(gs, 2, {3, 0}, TeamSide::HOME);    // došel
    placePlayer(gs, 3, {9, 0}, TeamSide::HOME);    // blokoval z místa
    placePlayer(gs, 4, {15, 0}, TeamSide::HOME);   // nejednal, v zóně hosta 14
    placePlayer(gs, 5, {21, 0}, TeamSide::HOME);   // nejednal, volný
    placePlayer(gs, 12, {3, 3}, TeamSide::AWAY);
    placePlayer(gs, 13, {9, 3}, TeamSide::AWAY);
    placePlayer(gs, 14, {15, 1}, TeamSide::AWAY);
    placePlayer(gs, 15, {21, 3}, TeamSide::AWAY);
    gs.getPlayer(2).hasMoved = gs.getPlayer(2).hasActed = true;
    gs.getPlayer(3).hasActed = true;
    const EdgeExposure e = edgeSurfExposure(gs, TeamSide::HOME);
    EXPECT_EQ(e.exposed, 4);
    EXPECT_EQ(e.exposedMoved, 1);
    EXPECT_EQ(e.exposedActedStill, 1);
    EXPECT_EQ(e.exposedIdleMarked, 1);
    EXPECT_EQ(e.exposedIdleFree, 1);
}

// ───────────── Nezávislá kontrola A4 + P380 (19.12.2026): nálezy 1–4 v odhadu blitzu ─────────────
#include <random>
// Nález 1: přehrání „dojde“ i s vyčerpaným pohybem i GFI — blok v blitzu stojí pole (ř. 550), hra ho nehodí.
// Domácí 1 (5,2) MA4 Block + Dodge na hosta 12 (0,3); host 13 na (4,2), domácí na (1,0), (0,1), (0,2): hra jde obchůzkou
// (6,3) … (1,3) s oběma GFI a blok nehodí.
TEST(KontrolaBlitzu, ArrivingWithoutMovementLeftThrowsNoBlock) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 2}, TeamSide::HOME, 4, 4, 4, 8);
    gs.getPlayer(1).skills.add(SkillName::Block);
    gs.getPlayer(1).skills.add(SkillName::Dodge);
    placePlayer(gs, 12, {0, 3}, TeamSide::AWAY);
    placePlayer(gs, 13, {4, 2}, TeamSide::AWAY);
    placePlayer(gs, 2, {1, 0}, TeamSide::HOME);
    placePlayer(gs, 3, {0, 1}, TeamSide::HOME);
    placePlayer(gs, 4, {0, 2}, TeamSide::HOME);
    Position landing;
    EXPECT_FALSE(blitzLandingSquare(gs, gs.getPlayer(1), {0, 3}, landing)) << "bez pohybu na blok = nedojde";
    EXPECT_DOUBLE_EQ(blitzKnockOddsForTest(gs, gs.getPlayer(1), gs.getPlayer(12)), 0.0);
}

// Nález 2: kde hra k cíli nedojde, odhad dával úspěch z pole hladové cesty (0,347). Domácí 1 (22,14) MA5 ST4 Block +
// Tackle na hosta 12 (15,12); hosté (16,13), (19,13), (19,9), (20,7).
TEST(KontrolaBlitzu, UnreachableTargetHasNoSuccess) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {22, 14}, TeamSide::HOME, 5, 4, 3, 8);
    gs.getPlayer(1).skills.add(SkillName::Block);
    gs.getPlayer(1).skills.add(SkillName::Tackle);
    placePlayer(gs, 12, {15, 12}, TeamSide::AWAY);
    placePlayer(gs, 13, {16, 13}, TeamSide::AWAY);
    placePlayer(gs, 14, {19, 13}, TeamSide::AWAY);
    placePlayer(gs, 15, {19, 9}, TeamSide::AWAY);
    placePlayer(gs, 16, {20, 7}, TeamSide::AWAY);
    Position landing;
    ASSERT_FALSE(blitzLandingSquare(gs, gs.getPlayer(1), {15, 12}, landing)) << "fixture: hra nedojde";
    EXPECT_DOUBLE_EQ(blitzKnockOddsForTest(gs, gs.getPlayer(1), gs.getPlayer(12)), 0.0);
}

// Nález 4: ležící vedle cíle s MA 2 / 3 — vstání (MA < 3: hod 4+, ř. 690-695) a blok za GFI (ř. 550). Hra hodí blok
// v 15/36 (MA 2), 30/36 (MA 3); dřív odhad bez obojího. Domácí 1 (10,7) ST3 proti hostovi 12 (11,7) ST3: 1 kostka.
TEST(KontrolaBlitzu, ProneNextToTheTargetStandsAndGoesForIt) {
    for (int ma : {2, 3, 4}) {
        GameState gs;
        gs.phase = GamePhase::PLAY;
        gs.activeTeam = TeamSide::HOME;
        placePlayer(gs, 1, {10, 7}, TeamSide::HOME, ma, 3, 3, 8);
        gs.getPlayer(1).state = PlayerState::PRONE;
        placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
        const double knock = 3.0 / 6.0;   // Defender Down, Stumbles, Both Down (obránce bez Block padá)
        const double blockThrown = ma == 2 ? 15.0 / 36.0 : ma == 3 ? 30.0 / 36.0 : 1.0;
        EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(1), gs.getPlayer(12)), blockThrown * knock, 1e-9) << "MA " << ma;
        // Nezávislá kontrola P387 (LOW): ve vánici GFI padá na 1–2 (ř. 1701-1703) — dřív pevně 1/6.
        gs.weather = Weather::BLIZZARD;
        const double blockThrownBlizzard = ma == 2 ? 12.0 / 36.0 : ma == 3 ? 24.0 / 36.0 : 1.0;
        EXPECT_NEAR(blitzKnockOddsForTest(gs, gs.getPlayer(1), gs.getPlayer(12)), blockThrownBlizzard * knock, 1e-9)
            << "vánice, MA " << ma;
    }
}

// Nález 3b: práh kostek P227 (`blitzDiceAllowed`) přehrával doběh bez stropu úhybu, makro hraje se stropem
// (`expandBlitz`). Deterministické hledání (pevné semínko) situace, kde strop změní pole dopadu a s ním výrok prahu;
// výrok makra musí odpovídat poli se stropem, greedy (bez stropu) poli bez stropu.
TEST(KontrolaBlitzu, DiceThresholdReplaysWithTheSameDodgeCapAsTheGame) {
    std::mt19937 rng(20261219);
    auto R = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };
    auto passes = [](const GameState& s, const Player& b, const Player& t, Position at) {
        GameState o = s;
        o.getPlayer(b.id).position = at;
        return blockDiceCount(o, o.getPlayer(b.id), o.getPlayer(t.id)) > -2;   // bez Horns / Dauntless (nikdo je nemá)
    };
    int found = 0;
    for (int it = 0; it < 4000 && found < 1; ++it) {
        GameState gs;
        gs.phase = GamePhase::PLAY;
        gs.activeTeam = TeamSide::HOME;
        gs.getTeamState(TeamSide::HOME).turnNumber = 3;
        auto free = [&](Position p) { return gs.getPlayerAtPosition(p) == nullptr; };
        const Position t{static_cast<int8_t>(R(1, 24)), static_cast<int8_t>(R(0, 14))};
        placePlayer(gs, 12, t, TeamSide::AWAY, 6, R(2, 4), 3, 8);
        Position b;
        do {
            b = {static_cast<int8_t>(std::clamp(t.x + R(-6, 6), 0, 25)), static_cast<int8_t>(std::clamp(t.y + R(-6, 6), 0, 14))};
        } while (!free(b) || b.distanceTo(t) <= 1);
        placePlayer(gs, 1, b, TeamSide::HOME, R(5, 8), 3, R(2, 4), 8);
        for (int k = 0; k < R(3, 9); ++k) {
            const Position p{static_cast<int8_t>(std::clamp(t.x + R(-4, 4), 0, 25)), static_cast<int8_t>(std::clamp(t.y + R(-4, 4), 0, 14))};
            if (!free(p)) continue;
            const bool own = R(0, 1) == 1;
            placePlayer(gs, own ? 2 + k : 13 + k, p, own ? TeamSide::HOME : TeamSide::AWAY);
        }
        placePlayer(gs, 11, {static_cast<int8_t>(t.x > 12 ? 0 : 25), static_cast<int8_t>(t.y > 7 ? 0 : 14)}, TeamSide::HOME);
        gs.ball = BallState::carried(gs.getPlayer(11).position, 11);
        setDodgeCapEnabled(true);
        const int cap = activationsStillAvailable(gs, TeamSide::HOME, 1) > 0 ? 4 : 0;   // dodgeCapFor (cíl nenese míč)
        if (cap == 0) continue;
        Position withCap, noCap;
        if (!blitzLandingSquare(gs, gs.getPlayer(1), t, withCap, cap) || !blitzLandingSquare(gs, gs.getPlayer(1), t, noCap, 0)) continue;
        const bool pCap = passes(gs, gs.getPlayer(1), gs.getPlayer(12), withCap);
        const bool pNo = passes(gs, gs.getPlayer(1), gs.getPlayer(12), noCap);
        if (pCap == pNo) continue;
        ++found;
        EXPECT_EQ(blitzDiceAllowed(gs, gs.getPlayer(1), gs.getPlayer(12), true), pCap) << "it " << it;
        EXPECT_EQ(blitzDiceAllowed(gs, gs.getPlayer(1), gs.getPlayer(12), false), pNo) << "it " << it;
    }
    EXPECT_GE(found, 1) << "pozitivní kontrola: hledání našlo situaci, kde strop mění výrok prahu";
}

// Nezávislá kontrola P382+P387 (19.12.2026): oprava 3a pustila BLITZ_AND_SCORE doběh se stropem úhybu, ale výběr
// blitzujícího strop nehlídal (`pickBlitzer` ano, `blitzDodgeCapped`) ⇒ kde cesta pod stropem není, hra vrátí neúspěch
// až po označení blitzu týmu (action_resolver.cpp) a blitz propadne: 453 × 18 „bez cesty“ na 2 504 rozbaleních.
// Požadavek: strop úhybu nesmí přidat propadlé blitzy — stejné pozice se stropem a bez něj.
namespace {
long basWastedNoPath(bool capOn) {
    setDodgeCapEnabled(capOn);
    std::mt19937 rng(4242);
    auto R = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };
    auto put = [](GameState& gs, int id, Position p, int ma, int st, int ag) {
        Player& q = gs.getPlayer(id);
        q.state = PlayerState::STANDING; q.position = p;
        q.stats = {(int8_t)ma, (int8_t)st, (int8_t)ag, 8}; q.movementRemaining = (int8_t)ma; q.cost = 50;
    };
    long wasted = 0;
    for (int it = 0; it < 120; ++it) {
        GameState gs; gs.phase = GamePhase::PLAY; gs.activeTeam = TeamSide::HOME;
        gs.getTeamState(TeamSide::HOME).turnNumber = 3;
        bool occ[26][15] = {};
        auto freeSq = [&](int x, int y) { return x >= 0 && x < 26 && y >= 0 && y < 15 && !occ[x][y]; };
        const int cx = R(17, 22), cy = R(2, 12);
        put(gs, 1, {(int8_t)cx, (int8_t)cy}, 6, 3, 3); occ[cx][cy] = true;
        gs.ball = BallState::carried({(int8_t)cx, (int8_t)cy}, 1);
        for (int id = 2; id <= 6; ++id) { int x, y; do { x = cx + R(-5, 3); y = cy + R(-4, 4); } while (!freeSq(x, y)); occ[x][y] = true; put(gs, id, {(int8_t)x, (int8_t)y}, R(4, 8), R(2, 4), R(2, 4)); }
        for (int id = 12; id <= 18; ++id) { int x, y; do { x = cx + R(-2, 4); y = cy + R(-4, 4); } while (!freeSq(x, y)); occ[x][y] = true; put(gs, id, {(int8_t)x, (int8_t)y}, 6, R(2, 4), 3); }
        for (int id = 12; id <= 18; ++id) {
            const Player& d = gs.getPlayer(id);
            if (!(d.position.x > cx && std::abs(d.position.y - cy) <= 2 && std::abs(d.position.x - cx) <= 2)) continue;
            GameState s = gs.clone();
            DiceRoller dice(1000 + it * 31 + id);
            long w[6]; takeBlitzWastedBreakdown(w);
            Macro m; m.type = MacroType::BLITZ_AND_SCORE; m.playerId = 1; m.targetId = id;
            greedyExpandMacro(s, m, dice);
            takeBlitzWastedBreakdown(w);
            wasted += w[0];
        }
    }
    setDodgeCapEnabled(true);
    return wasted;
}
}  // namespace

// Nabídka: BLITZ_AND_SCORE se nabízí, jen když na blokujícího smí aspoň jeden blitzující — i pod stropem úhybu, jinak
// je v nabídce makro, které se nerozbalí do blitzu. Na stejných náhodných pozicích každé nabízené musí blitz obsahovat.
TEST(KontrolaBlitzu, OfferedBlitzAndScoreAlwaysBlitzes) {
    std::mt19937 rng(4242);
    auto R = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };
    auto put = [](GameState& gs, int id, Position p, int ma, int st, int ag) {
        Player& q = gs.getPlayer(id);
        q.state = PlayerState::STANDING; q.position = p;
        q.stats = {(int8_t)ma, (int8_t)st, (int8_t)ag, 8}; q.movementRemaining = (int8_t)ma; q.cost = 50;
    };
    int offered = 0, withoutBlitz = 0;
    for (int it = 0; it < 80; ++it) {
        GameState gs; gs.phase = GamePhase::PLAY; gs.activeTeam = TeamSide::HOME;
        gs.getTeamState(TeamSide::HOME).turnNumber = 3;
        bool occ[26][15] = {};
        auto freeSq = [&](int x, int y) { return x >= 0 && x < 26 && y >= 0 && y < 15 && !occ[x][y]; };
        const int cx = R(17, 22), cy = R(2, 12);
        put(gs, 1, {(int8_t)cx, (int8_t)cy}, 6, 3, 3); occ[cx][cy] = true;
        gs.ball = BallState::carried({(int8_t)cx, (int8_t)cy}, 1);
        for (int id = 2; id <= 6; ++id) { int x, y; do { x = cx + R(-5, 3); y = cy + R(-4, 4); } while (!freeSq(x, y)); occ[x][y] = true; put(gs, id, {(int8_t)x, (int8_t)y}, R(4, 8), R(2, 4), R(2, 4)); }
        for (int id = 12; id <= 18; ++id) { int x, y; do { x = cx + R(-2, 4); y = cy + R(-4, 4); } while (!freeSq(x, y)); occ[x][y] = true; put(gs, id, {(int8_t)x, (int8_t)y}, 6, R(2, 4), 3); }
        std::vector<Macro> macros;
        getAvailableMacros(gs, macros);
        for (const Macro& m : macros) {
            if (m.type != MacroType::BLITZ_AND_SCORE) continue;
            ++offered;
            GameState s = gs.clone();
            DiceRoller dice(7 + it);
            const MacroExpansionResult r = greedyExpandMacro(s, m, dice);
            bool blitz = false;
            for (const Action& a : r.actions) blitz = blitz || a.type == ActionType::BLITZ;
            if (!blitz) ++withoutBlitz;
        }
    }
    EXPECT_GT(offered, 20);   // pozitivní kontrola: makro se v těchto pozicích nabízí
    EXPECT_EQ(withoutBlitz, 0) << "z " << offered << " nabízených";
}

TEST(KontrolaBlitzu, BlitzAndScoreDodgeCapAddsNoWastedBlitz) {
    const long withCap = basWastedNoPath(true);
    const long noCap = basWastedNoPath(false);
    EXPECT_LE(withCap, noCap) << "se stropem " << withCap << ", bez stropu " << noCap;
}

// P417 (23.12.2026, kontrola P407c nález 1): živá hra — kouč zadá pole výkopu (`vykoppole`), engine ho spotřebuje a hned
//   se ptá USE_KICK; přehrání po odpovědi (python `runCoached`: vrátí stav, kostky a volby kouče) muselo pole vrátit.
//   Dřív se nevracelo ⇒ znovu KICK_TARGET a odpověď 1 = „neni mezi moznostmi“. Emulace runCoached: smyčka
//   uložit → zkusit → při otázce vrátit, přidat odpověď → znovu.
TEST(VolitelneKick, P417CoachKickTargetSurvivesTheReplayAfterAQuestion) {
    auto coachedKick = [](bool restoreChoices) {
        auto gs = kickState();
        FixedDiceRoller dice(std::vector<int>(40, 6));
        setManualKickTarget({4, 3});
        std::vector<int> answers;
        std::vector<CoachQuestion> asked;
        for (int round = 0; round < 10; ++round) {
            const GameState before = gs;
            const FixedDiceRoller diceBefore = dice;
            const ManualBlockChoices manual = saveManualBlockChoices();
            std::vector<GameEvent> ev;
            try {
                CoachChoiceScope scope(TeamSide::AWAY, answers, /*bothSides=*/false);
                resolveKickoff(gs, dice, &ev);
                return std::make_pair(kickAimedAt(ev), asked);
            } catch (const CoachChoicePending& q) {
                gs = before;
                dice = diceBefore;
                if (restoreChoices) restoreManualBlockChoices(manual);
                asked.push_back(q.question);
                answers.push_back(q.question == CoachQuestion::USE_KICK ? 1 : 0);
            } catch (const std::exception&) {
                return std::make_pair(Position{-2, -2}, asked);   // odpověď mimo masku
            }
        }
        return std::make_pair(Position{-3, -3}, asked);
    };
    const auto [aim, asked] = coachedKick(true);
    EXPECT_EQ(aim, (Position{4, 3})) << "výkop na pole kouče i po otázce USE_KICK";
    ASSERT_FALSE(asked.empty());
    EXPECT_EQ(asked.front(), CoachQuestion::USE_KICK) << "na pole se už neptá";
    for (CoachQuestion q : asked) EXPECT_NE(q, CoachQuestion::KICK_TARGET);
    // pozitivní kontrola: bez vrácení voleb (stav před P417 — pole mimo ManualBlockChoices) se pole ztratí
    setManualKickTarget({-1, -1});
    clearManualBlockChoices();
    const auto lost = coachedKick(false);
    EXPECT_NE(lost.first, (Position{4, 3})) << "bez vrácení se pole ztratí — měřidlo vadu vidí";
    setManualKickTarget({-1, -1});
}
