#include <random>
#include <optional>
#include <gtest/gtest.h>
#include "bb/macro_actions.h"
#include "bb/macro_mcts.h"     // N23: kořen hledání
#include "bb/block_handler.h"   // SSOT 5.11.: defenderWouldWrestle
#include "bb/game_state.h"
#include "bb/game_simulator.h"
#include "bb/roster.h"
#include "bb/dice.h"
#include "bb/action_features.h"
#include "bb/helpers.h"
#include "bb/move_handler.h"      // Q3: měřidlo provedeného vstání
#include "bb/action_resolver.h"   // Q3: resolveAction
#include "bb/foul_handler.h"      // měřidlo exkluzivity faulu
#include "bb/pathfinder.h"
#include "bb/cage_advance.h"   // P248: blitzThreat
#include "bb/policies.h"      // P227: greedyPolicy (záchrana makro AI)
#include "bb/kickoff_handler.h"   // P196: resolveKickoff        // KLEC/K5: pathFailProb -- cena ústupu nosiče
#include <algorithm>
#include <set>

using namespace bb;

namespace {

// Minimal state with one home player and one away player
GameState makeMinimalState() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;

    Player& p1 = state.getPlayer(1);
    p1.id = 1;
    p1.teamSide = TeamSide::HOME;
    p1.state = PlayerState::STANDING;
    p1.position = {10, 7};
    p1.stats = {6, 3, 3, 8};
    p1.movementRemaining = 6;
    p1.hasMoved = false;
    p1.hasActed = false;

    Player& p2 = state.getPlayer(12);
    p2.id = 12;
    p2.teamSide = TeamSide::AWAY;
    p2.state = PlayerState::STANDING;
    p2.position = {20, 7};
    p2.stats = {6, 3, 3, 8};
    p2.movementRemaining = 6;

    state.ball = BallState::onGround({13, 7});

    return state;
}

// State with carrier near endzone
GameState makeScoringState() {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.position = {23, 7};
    p1.movementRemaining = 6;
    state.ball = BallState::carried({23, 7}, 1);
    return state;
}

// State with carrier deep in own half
GameState makeAdvanceState() {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.position = {5, 7};
    p1.movementRemaining = 6;
    state.ball = BallState::carried({5, 7}, 1);
    return state;
}

bool hasMacroType(const std::vector<Macro>& macros, MacroType type) {
    for (auto& m : macros) {
        if (m.type == type) return true;
    }
    return false;
}

int countMacroType(const std::vector<Macro>& macros, MacroType type) {
    int count = 0;
    for (auto& m : macros) {
        if (m.type == type) count++;
    }
    return count;
}

} // anonymous namespace

// =============================================================
// Macro Generation Tests
// =============================================================

TEST(MacroActions, AlwaysHasEndTurn) {
    GameState state = makeMinimalState();
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::END_TURN));
}

// --- B2 (25.08.2026): cena bloku proti obránci s WRESTLE -------------------
//
// Do 25.08. znal `blockDieBadFraction` jen ÚTOČNÍKŮV Block a vracel 1/6.
// BB2016 ř. 8670-8676 ale Wrestle klade OBA hráče "even if one or both have
// the Block skill" -- proti Wrestle jsou tedy špatné OBĚ tváře, 2/6.
// M7 (25.08., 6 000 her): 5,45 bloku na hru míří na obránce s Wrestle, 15,1 %
// z nich padne Both Down, a VŠECHNY položily i naše tělo.
//
// Funkce jsou file-local, takže se testují přes rameno a jeho čítač: tiká jen
// tam, kde se obě odpovědi LIŠÍ -- tedy když útočník Block má.
TEST(MacroActions, WrestlePricingAppliesForABlockAttackerVsWrestleDefender) {
    GameState state = makeMinimalState();
    state.getPlayer(1).skills.add(SkillName::Block);
    state.getPlayer(12).skills.add(SkillName::Wrestle);
    state.getPlayer(12).position = {11, 7};   // sousedí -> blitz se ocení

    takeWrestleDefenderPricedInSearch();       // vynuluj
    // ⚠️ Cena se počítá až při ROZVINUTÍ makra BLITZ (estimateBlitzFailChance
    // v expandBlitz), ne při jeho vypsání -- první verze testu volala
    // getAvailableMacros a nechytila nic (25.08.).
    FixedDiceRoller dice(std::vector<int>(40, 4));
    Macro blitz{MacroType::BLITZ, 1, 12, {11, 7}};
    greedyExpandMacro(state, blitz, dice);

    EXPECT_GT(takeWrestleDefenderPricedInSearch(), 0)
        << "cena proti obránci, který Wrestle POUŽIJE, se musí lišit";
}

// Review 16.10.2026: od P196 sestavení nabídky volá pickBlitzer (proveditelnost) — čítač ceny ale
// patří jen rozbalení, jak říká komentář výše; vypsání nabídky ho tikat nesmí.
TEST(MacroActions, WrestlePricingCounterDoesNotTickWhenBuildingTheOffer) {
    GameState state = makeMinimalState();
    state.getPlayer(1).skills.add(SkillName::Block);
    state.getPlayer(12).skills.add(SkillName::Wrestle);
    state.getPlayer(12).position = {11, 7};
    std::vector<Macro> macros;
    takeWrestleDefenderPricedInSearch();
    getAvailableMacros(state, macros);
    EXPECT_EQ(takeWrestleDefenderPricedInSearch(), 0) << "nabídka nic neoceňuje, ocení až rozbalení";
}

TEST(MacroActions, WrestlePricingDoesNotApplyWithoutWrestle) {
    GameState state = makeMinimalState();
    state.getPlayer(1).skills.add(SkillName::Block);
    state.getPlayer(12).position = {11, 7};    // obránce Wrestle NEMÁ

    takeWrestleDefenderPricedInSearch();
    FixedDiceRoller dice(std::vector<int>(40, 4));
    Macro blitz{MacroType::BLITZ, 1, 12, {11, 7}};
    greedyExpandMacro(state, blitz, dice);

    EXPECT_EQ(takeWrestleDefenderPricedInSearch(), 0)
        << "bez Wrestle na obránci se nic měnit nesmí";
}

TEST(MacroActions, WrestlePricingIgnoresADefenderWhoWouldNotWrestle) {
    // ⛔ PŘEPSÁNO 5.11.2026 (revize P249, SSOT). Do dneška test tvrdil: obránce s Block I Wrestle proti útočníkovi
    //   s Block Wrestle NEPOUŽIJE (stav 27.08.). Uživatel 16.10.2026 rozhodl opak — „pokud má obránce wrestle a útočník
    //   block — tak obránce použije“ — a resolver to tak má od 16.10.; zelený zůstal jen proto, že zastaralou podmínku
    //   nesl i odhad (a test tak hlídal tvar odhadu, ne rozhodnutí). Záměr testu zůstává: obránce, který Wrestle
    //   NEPOUŽIJE, se do ceny nepočítá. Ten případ dnes nastává u Juggernauta na blitzu (Wrestle proti němu nesmí).
    GameState state = makeMinimalState();
    state.getPlayer(1).skills.add(SkillName::Block);
    Player& def = state.getPlayer(12);
    def.position = {11, 7};
    def.skills.add(SkillName::Wrestle);
    def.skills.add(SkillName::Block);
    state.ball = BallState::onGround({20, 1});

    auto priced = [&]() {
        takeWrestleDefenderPricedInSearch();
        FixedDiceRoller dice(std::vector<int>(40, 4));
        Macro blitz{MacroType::BLITZ, 1, 12, {11, 7}};
        GameState s = state;
        greedyExpandMacro(s, blitz, dice);
        return takeWrestleDefenderPricedInSearch();
    };
    EXPECT_EQ(priced(), 1) << "16.10.: obránce s Wrestle proti útočníkovi s Block Wrestle použije ⇒ cena se mění";
    state.getPlayer(1).skills.add(SkillName::Juggernaut);
    EXPECT_EQ(priced(), 0) << "Juggernaut na blitzu: obránce Wrestle použít nesmí ⇒ cena se měnit nesmí";
}

TEST(MacroActions, BlitzAndScoreIsNotOfferedOutOfReach) {
    // T5.35a (27.08.2026): brána nabízela BLITZ_AND_SCORE do `MA + 2 GFI + 3`.
    // Krok 2 toho makra ale nosiče DOVEDE DO ENDZÓNY, takže „skoro dojde"
    // nedává TD. Na korpusu 25.08. bylo VŠECH 944 kol, kde je tohle jediná
    // skórující cesta, mimo dosah (průměr 10,0 pole) a TD tam padlo 0,6 %,
    // ať nosič udělal cokoli. Test hlídá, aby se to `+3` nevrátilo.
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.movementRemaining = 6;                 // MA 6 + 2 GFI = dosah 8

    Player& def = state.getPlayer(12);             // blokující mezi nosičem a EZ
    def.state = PlayerState::STANDING;

    // (1) NA HRANICI DOSAHU: x=17 => dist 8 == 6 + 2  ⇒ nabídnout SE MÁ
    carrier.position = {17, 7};
    state.ball = BallState::carried({17, 7}, 1);
    def.position = {19, 7};
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::BLITZ_AND_SCORE))
        << "na hranici dosahu se nabídnout MUSÍ -- zúžení nesmí ubrat legální tah";

    // (2) O JEDNO POLE DÁL: x=16 => dist 9 > 8  ⇒ nabídnout SE NESMÍ
    carrier.position = {16, 7};
    state.ball = BallState::carried({16, 7}, 1);
    def.position = {18, 7};
    macros.clear();
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::BLITZ_AND_SCORE))
        << "mimo dosah je to nabídka tahu, který v tom kole NELZE dokončit";

    // (3) SPRINT dává třetí GFI, takže tomutéž hráči se ze stejného pole
    //     nabídnout MÁ -- zúžení se počítá stejně jako rules_engine.cpp:36.
    carrier.skills.add(SkillName::Sprint);
    macros.clear();
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::BLITZ_AND_SCORE))
        << "se Sprintem je dosah 6+3=9 a tah dokončitelný je";
}

TEST(MacroActions, EmptyInNonPlayPhase) {
    GameState state = makeMinimalState();
    state.phase = GamePhase::GAME_OVER;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(macros.empty());
}

TEST(MacroActions, ScoreAvailableWhenCarrierNearEndzone) {
    GameState state = makeScoringState();
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::SCORE));
}

TEST(MacroActions, ScoreNotAvailableWhenCarrierFar) {
    GameState state = makeAdvanceState();
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_FALSE(hasMacroType(macros, MacroType::SCORE));
}

TEST(MacroActions, AdvanceAvailableWhenCarrierCantScore) {
    GameState state = makeAdvanceState();
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::ADVANCE));
}

TEST(MacroActions, AdvanceNotAvailableWhenCanScore) {
    GameState state = makeScoringState();
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // ADVANCE shouldn't appear when SCORE is possible (within MA+2)
    EXPECT_FALSE(hasMacroType(macros, MacroType::ADVANCE));
}

TEST(MacroActions, PickupAvailableWhenBallOnGround) {
    GameState state = makeMinimalState();
    // Ball on ground, player nearby
    state.ball = BallState::onGround({11, 7});

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::PICKUP));
}

TEST(MacroActions, PickupNotAvailableWhenBallHeld) {
    GameState state = makeScoringState(); // carrier has ball
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_FALSE(hasMacroType(macros, MacroType::PICKUP));
}

// Regression for master-list item 7 (top-2 PICKUP pickers): with two
// comparable pickers in reach, generation must emit BOTH, best-first.
// The best-first ORDER is a contract the prior-floor split in
// macro_mcts.cpp relies on -- the order assertions below pin it.
// NEGATIVE CONTROL: pre-patch generation emits a single bestPicker, so
// countMacroType == 1 and this test fails.
TEST(MacroActions, PickupEmitsTopTwoPickersBestFirst) {
    GameState state = makeMinimalState();  // ball on ground at {13,7}
    // Player 1: dist 3, AG3, clear ball -> 67% - 15 = 52 (secondary).
    state.getPlayer(1).position = {10, 7};
    // Player 2: dist 2, AG3 -> 67% - 10 = 57 (primary).
    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {15, 7};
    p2.stats = {6, 3, 3, 8};
    p2.movementRemaining = 6;
    p2.hasMoved = false;
    p2.hasActed = false;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    ASSERT_EQ(countMacroType(macros, MacroType::PICKUP), 2);
    std::vector<int> pickerIds;
    for (auto& m : macros) {
        if (m.type == MacroType::PICKUP) pickerIds.push_back(m.playerId);
    }
    EXPECT_EQ(pickerIds[0], 2);  // higher score first (best-first contract)
    EXPECT_EQ(pickerIds[1], 1);
}

// Guard (passes pre- and post-patch): a categorically worse second picker
// (score gap > 25) must NOT be emitted -- no floored prior mass for a
// picker that is strictly dominated on the pickup itself.
TEST(MacroActions, PickupSecondPickerGatedByScoreGap) {
    GameState state = makeMinimalState();
    // Player 1: dist 1, AG4, clear ball -> 83% - 5 = 78.
    state.getPlayer(1).position = {12, 7};
    state.getPlayer(1).stats = {6, 3, 4, 8};
    // Player 2: dist 8 (reach 6+2 -- still eligible), AG2 -> 50% - 40 = 10.
    // Gap 68 > 25 -> gated out.
    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {5, 7};
    p2.stats = {6, 3, 2, 8};
    p2.movementRemaining = 6;
    p2.hasMoved = false;
    p2.hasActed = false;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    ASSERT_EQ(countMacroType(macros, MacroType::PICKUP), 1);
    for (auto& m : macros) {
        if (m.type == MacroType::PICKUP) { EXPECT_EQ(m.playerId, 1); }
    }
}

// Guard (passes pre- and post-patch): a single eligible picker keeps
// today's behavior bit-exactly -- one PICKUP macro, no phantom second.
TEST(MacroActions, PickupSinglePickerUnchanged) {
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {10, 7};   // dist 3, in reach
    // (only home player near the ball; player 12 is AWAY at {20,7})

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    ASSERT_EQ(countMacroType(macros, MacroType::PICKUP), 1);
}

TEST(MacroActions, BlockAvailableWithFavorableDice) {
    GameState state = makeMinimalState();
    // Place ST4 player adjacent to ST3 enemy
    state.getPlayer(1).stats.strength = 4;
    state.getPlayer(1).position = {10, 7};
    state.getPlayer(12).stats.strength = 3;
    state.getPlayer(12).position = {11, 7};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::BLOCK));
}

TEST(MacroActions, BlockNotAvailableWith1Die) {
    GameState state = makeMinimalState();
    // Equal strength adjacent — 1 die, not 2+
    state.getPlayer(1).stats.strength = 3;
    state.getPlayer(1).position = {10, 7};
    state.getPlayer(12).stats.strength = 3;
    state.getPlayer(12).position = {11, 7};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_FALSE(hasMacroType(macros, MacroType::BLOCK));
}

// P304 bod 2 (uživatel 17.11.2026 „ano“): makro-AI nabídne blok z lehu s Jump Up (ř. 8199-8204: hod AG +2, neúspěch
// = akce propadne a hráč zůstane ležet, NENÍ to turnover). Dřív nabídka začínala `canAct()` (jen stojící) ⇒ nikdy.
TEST(MacroActions, P304ProneJumpUpPlayerIsOfferedTheBlock) {
    GameState state = makeMinimalState();
    Player& att = state.getPlayer(1);
    att.stats.strength = 4;
    att.position = {10, 7};
    att.state = PlayerState::PRONE;
    state.getPlayer(12).stats.strength = 3;
    state.getPlayer(12).position = {11, 7};
    auto offered = [&] {
        std::vector<Macro> macros;
        getAvailableMacros(state, macros);
        return std::any_of(macros.begin(), macros.end(), [](const Macro& m) {
            return m.type == MacroType::BLOCK && m.playerId == 1 && m.targetId == 12;
        });
    };
    EXPECT_FALSE(offered()) << "ležící bez Jump Up blokovat nesmí";
    att.skills.add(SkillName::JumpUp);
    EXPECT_TRUE(offered()) << "ležící s Jump Up smí ohlásit Block Action";
    att.usedBlitz = true;
    EXPECT_FALSE(offered()) << "v blitzu z lehu ne (ř. 8197-8199: volné vstání jen při jiné akci než blok)";
}

TEST(MacroActions, P304ProneBlockRiskCountsOnlyTheBlockAfterAJumpUpThatWorks) {
    GameState state = makeMinimalState();
    Player& att = state.getPlayer(1);
    att.stats = {6, 4, 3, 8};                       // AG3: Jump Up na 7 − 3 − 2 = 2+
    att.position = {10, 7};
    att.skills.add(SkillName::JumpUp);
    state.getPlayer(12).stats.strength = 3;
    state.getPlayer(12).position = {11, 7};
    const Macro block{MacroType::BLOCK, 1, 12, {-1, -1}};
    const double standing = macroDirectRisk(state, block);
    ASSERT_GT(standing, 0.0);
    att.state = PlayerState::PRONE;
    EXPECT_NEAR(macroDirectRisk(state, block), 5.0 / 6.0 * standing, 1e-9)
        << "neúspěšný Jump Up není turnover ⇒ riziko bloku jen po úspěšném hodu (2+)";
    att.stats.agility = 1;                           // 7 − 1 − 2 = 4+
    EXPECT_NEAR(macroDirectRisk(state, block), 3.0 / 6.0 * standing, 1e-9);
}

TEST(MacroActions, BlitzAvailable) {
    // P219 (agilní blitz jen při šanci srazit × odskočit ≥ 0,5) by tu blitz nenabídl — test hlídá jiné pravidlo
    GameState state = makeMinimalState();
    state.homeTeam.blitzUsedThisTurn = false;
    // P196 (15.10.2026): dřív na cíl nikdo nedosáhl (blitz, který se rozbalí do prázdna) — test
    // prošel na makru, které nejde provést. Geometrie posunuta tak, aby blitz šel.
    state.getPlayer(12).position = {14, 7};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::BLITZ));
}

// ⭐⭐⭐ KOHO BLITZOVAT V ÚTOKU: SOUSEDA NAŠEHO NOSIČE (uživatel 10.09.2026:
//   „koho blitzovat -- je odpověď: souseda našeho nosiče, ať nosič trpaslík
//   nemusí dodgovat.")
// ⛔ Do 10.09. mělo `distanceTo(carrier) <= 2` prémii +2, takže soupeř dávající
//   nosiči blok ZDARMA měl stejnou váhu jako ten o dvě pole dál. A protože se
//   v útoku nabízí JEN JEDEN cíl (`maxBlitz = 1`), nešlo markera vůbec vybrat.
// ⭐ Fixtura má vlastní pojistky: oba soupeři musí být blitzovatelní a jejich
//   vzdálenosti od nosiče musí být 1 a 2, jinak test měří jinou geometrii.
TEST(MacroActions, OffenseBlitzPicksTheOpponentMarkingOurCarrier) {
    GameState state = makeMinimalState();
    state.homeTeam.blitzUsedThisTurn = false;
    // náš nosič: trpaslík AG 2 -- pro něj je dodge 4+, tedy 50% ztráta míče
    Player& car = state.getPlayer(1);
    car.position = {10, 7};
    car.stats = {6, 3, 2, 8};
    state.ball = BallState::carried({10, 7}, 1);
    // blitzující, který má na oba cíle dosáhnout
    Player& mine = state.getPlayer(2);
    mine.id = 2; mine.teamSide = TeamSide::HOME;
    mine.state = PlayerState::STANDING; mine.position = {13, 10};
    mine.stats = {6, 3, 3, 8}; mine.movementRemaining = 6;
    mine.hasMoved = false; mine.hasActed = false;
    // MARKER: soused nosiče (blok zdarma)
    Player& marker = state.getPlayer(12);
    marker.position = {11, 7};
    // KONKURENT: schválně tak, aby ho STARÝ vzorec preferoval.
    // ⭐⭐ Fixtura musí izolovat JEDINÝ člen skóre, jinak neměří nic:
    //   · oba cíle mají **stejný počet kostek** -- marker sousedí jen s naším
    //     nosičem, ale ten je sám v jeho tacklezóně, takže NEASISTUJE;
    //     konkurent nemá vedle sebe nikoho našeho. Obojí tedy 1 kostka.
    //   · konkurent je **u lajny** (`y <= 2` ⇒ +3), marker je uprostřed (+0)
    //   ⇒ STARÝ vzorec: marker 2+0+2 = 4 · konkurent 2+3+0 = 5 ⇒ vyhrává
    //     KONKURENT. Nová prémie za sousedství (8) to musí otočit.
    // ⛔ První verze tohohle testu tuhle izolaci NEMĚLA a prošla i se starým
    //   vzorcem -- odhalila to až pozitivní kontrola, ne fixtura sama.
    Player& rival = state.getPlayer(13);
    rival.id = 13; rival.teamSide = TeamSide::AWAY;
    rival.state = PlayerState::STANDING; rival.position = {12, 2};
    rival.stats = {6, 3, 3, 8}; rival.movementRemaining = 6;
    mine.position = {12, 5};
    // ⚠️ A DOROVNAT KOSTKY: nosič markerovi ASISTUJE (být v tacklezóně
    //   BLOKOVANÉHO cíle asistenci nebrání), takže marker má 2 kostky.
    //   Bez stejné asistence u konkurenta by rozdíl dělaly kostky, ne ten
    //   člen, který test měří -- a test by prošel i se starým vzorcem.
    //   (Přesně to se stalo dvakrát, než to pozitivní kontrola odhalila.)
    Player& helper = state.getPlayer(3);
    helper.id = 3; helper.teamSide = TeamSide::HOME;
    helper.state = PlayerState::STANDING; helper.position = {13, 2};
    helper.stats = {6, 3, 3, 8}; helper.movementRemaining = 6;

    // --- POJISTKY NA FIXTURU ---
    ASSERT_EQ(marker.position.distanceTo(car.position), 1);
    ASSERT_GT(rival.position.distanceTo(car.position), 2)
        << "konkurent spada do pasma <=2, takze by dostal starou premii taky";
    ASSERT_LE(rival.position.y, 2) << "konkurent nema bonus u lajny (+3)";
    ASSERT_GT(marker.position.y, 4) << "marker ma bonus u lajny taky -- neizolovano";
    ASSERT_EQ(calculateDodgeTarget(state, car, {9, 7}, car.position), 4)
        << "AG2 nosic ma mit dodge na 4+ (6-AG+TZ); jinak neplati odvod vahy";
    ASSERT_EQ(helper.position.distanceTo(rival.position), 1)
        << "konkurent nema asistenci -- kostky se lisi a test meri neco jineho";

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    int offered = 0, targetId = -1;
    for (const Macro& m : macros)
        if (m.type == MacroType::BLITZ) { ++offered; targetId = m.targetId; }
    ASSERT_EQ(offered, 1) << "v utoku se ma nabizet jediny cil (maxBlitz = 1)";
    EXPECT_EQ(targetId, marker.id)
        << "nabidl se jiny cil nez ten, kdo nosici dava blok ZDARMA";
}

TEST(MacroActions, BlitzNotAvailableWhenUsed) {
    GameState state = makeMinimalState();
    state.homeTeam.blitzUsedThisTurn = true;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_FALSE(hasMacroType(macros, MacroType::BLITZ));
}

TEST(MacroActions, FoulAvailableWithProneEnemy) {
    GameState state = makeMinimalState();
    state.getPlayer(12).state = PlayerState::PRONE;
    state.getPlayer(12).position = {11, 7}; // adjacent
    state.homeTeam.foulUsedThisTurn = false;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::FOUL));
}

// P316 (uživatel 24.11.: „1 vše, 2 ano, 3 ano“): ležící „may take any Action other than a Block Action“ (ř. 670-676)
// ⇒ AI nabídne faul i ležícímu (resolver ho napřed postaví). Dřív `canAct()` = jen stojící.
TEST(MacroActions, P316ProneFoulerIsOfferedAFoul) {
    GameState state = makeMinimalState();
    state.getPlayer(1).state = PlayerState::PRONE;
    state.getPlayer(12).state = PlayerState::PRONE;
    state.getPlayer(12).position = {11, 7};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_TRUE(hasMacroType(macros, MacroType::FOUL));
}

TEST(MacroActions, FoulNotAvailableWhenUsed) {
    GameState state = makeMinimalState();
    state.getPlayer(12).state = PlayerState::PRONE;
    state.getPlayer(12).position = {11, 7};
    state.homeTeam.foulUsedThisTurn = true;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_FALSE(hasMacroType(macros, MacroType::FOUL));
}

// P126 (02.10.2026): klec je jedna a řídí ji CageController mimo search;
// MCTS makro CAGE nabízet nesmí (dřív tenhle test hlídal opak).
TEST(MacroActions, CageIsNeverOfferedToSearch) {
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {10, 7};
    state.ball = BallState::carried({10, 7}, 1);

    // Add a second home player that is free
    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {8, 5};
    p2.stats = {6, 3, 3, 8};
    p2.movementRemaining = 6;
    p2.hasMoved = false;
    p2.hasActed = false;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_FALSE(hasMacroType(macros, MacroType::CAGE));
}

TEST(MacroActions, RepositionForFreePlayer) {
    GameState state = makeMinimalState();
    // Player 1 has no adjacent enemies → free to reposition
    state.getPlayer(12).position = {20, 7}; // far away

    // Ball held by someone else to avoid PICKUP macro
    // P196 (15.10.2026): dřív `carried({15, 7}, 12)` při nosiči na (20, 7) a hráč 1 dostal jen
    // REPOSITION na vlastní pole — makro bez jediné akce, které test počítal jako „přesun“.
    state.ball = BallState::carried({20, 7}, 12);
    state.getPlayer(1).position = {2, 2};   // daleko od místa, kam ho obrana pošle

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    bool realMove = false;
    for (const auto& m : macros)
        if (m.type == MacroType::REPOSITION && m.playerId == 1 && m.targetPos != state.getPlayer(1).position)
            realMove = true;
    EXPECT_TRUE(realMove) << "volný hráč má dostat přesun, který ho opravdu někam pošle";
}

TEST(MacroActions, RepositionNotForEngagedPlayer) {
    GameState state = makeMinimalState();
    // Place enemy adjacent to player 1
    state.getPlayer(12).position = {11, 7};
    state.ball = BallState::carried({15, 7}, 12);

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // Player 1 is engaged — no REPOSITION for them
    bool hasRepoForP1 = false;
    for (auto& m : macros) {
        if (m.type == MacroType::REPOSITION && m.playerId == 1) {
            hasRepoForP1 = true;
        }
    }
    EXPECT_FALSE(hasRepoForP1);
}

// P211 (uživatel 15.10.2026): „s gutter runnery utéct z dosahu, ať se nenechají mlátit — stejné
// pravidlo platí i pro elfy s Dodge, obecně agilní“; „útěk z kontaktu až na konec tahu — a taky
// elfové mají utíkat z kontaktu do 2col obrany“ (P132: přední řada s jedním prázdným polem od
// soupeře, druhá hned za ní).
namespace {
// Gutter runner (MA9 AG4 Dodge) na (10,7) v kontaktu s jediným soupeřem 12 na (11,7) (MA6 + 2 GFI).
GameState p211State(bool weHaveTheBall) {
    GameState state = makeMinimalState();
    Player& gr = state.getPlayer(1);
    gr.stats = {9, 2, 4, 7};
    gr.movementRemaining = 9;
    gr.skills.add(SkillName::Dodge);
    state.getPlayer(12).position = {11, 7};
    if (weHaveTheBall) {
        Player& c = state.getPlayer(2);
        c.id = 2; c.teamSide = TeamSide::HOME; c.state = PlayerState::STANDING;
        c.position = {3, 12}; c.stats = {6, 3, 3, 8}; c.movementRemaining = 6;
        state.ball = BallState::carried({3, 12}, 2);
    } else {
        // Míč má soupeř, ale jiný než ten v kontaktu (16.10.2026: od nosiče se neutíká — viz
        // DefenderMarkingTheCarrierDoesNotEscape); dřív nesl míč právě soupeř 12 vedle hráče.
        Player& c = state.getPlayer(13);
        c.id = 13; c.teamSide = TeamSide::AWAY; c.state = PlayerState::STANDING;
        c.position = {22, 2}; c.stats = {6, 3, 3, 8}; c.movementRemaining = 6;
        state.ball = BallState::carried({22, 2}, 13);
    }
    return state;
}
}  // namespace

TEST(MacroActions, P211EscapeIsNotOfferedDuringTheTurn) {
    const GameState state = p211State(false);
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    for (const auto& m : macros)
        EXPECT_FALSE(m.type == MacroType::REPOSITION && m.playerId == 1) << "útěk až na konci tahu";
}

// ⭐ N2 (uživatel 25.11.2026: „1 A - vyhodnocení blitzu pro klec má vždy přednost“). V útoku se nabízí jediný cíl
//   blitzu. Soupeř v pruhu postupu klece (2 sloupce před nosičem, o řadu vedle) má přednost před soupeřem u lajny
//   (+3), který stojí mimo pruh. Do 25.11. vyhrával ten u lajny (pruh +2 za vzdálenost 2 < kraj +3; rozbor M11, g0035).
// ⭐ P388/P389 (uživatel 19.12.2026: „pokud je na jednu kostku -- přidejme útočníkovi pomocníka -- ať jsou ty kostky
//   dvě … pokud však ten blitz nevyjde tak jsem pro surf a další cíle podle priorit“; „kostky … vždy musí počítat z místa
//   sousedícího s cílem blocku při blitzu … v plánu i exekuci“): přednost pruhu jen na 2+ kostky z pole dopadu, nebo
//   s pomocníkem k ruce. Na 1 kostku bez pomoci vyhrává surf soupeře na lajně jako bez N2.
namespace {
GameState n2State(int laneStrength, bool helper) {
    GameState state = makeMinimalState();
    state.homeTeam.blitzUsedThisTurn = false;
    Player& car = state.getPlayer(1);
    car.position = {10, 7};
    car.stats = {4, 3, 2, 9};
    state.ball = BallState::carried({10, 7}, 1);
    Player& mine = state.getPlayer(2);
    mine.id = 2; mine.teamSide = TeamSide::HOME;
    mine.state = PlayerState::STANDING; mine.position = {12, 5};
    mine.stats = {6, 3, 3, 8}; mine.movementRemaining = 6;
    mine.hasMoved = false; mine.hasActed = false;
    Player& lane = state.getPlayer(12);
    lane.position = {12, 8};
    lane.stats.strength = static_cast<int8_t>(laneStrength);
    Player& rival = state.getPlayer(13);
    rival.id = 13; rival.teamSide = TeamSide::AWAY;
    rival.state = PlayerState::STANDING; rival.position = {12, 0};   // na lajně: rána z (12,1) ho pošle do davu (surf)
    rival.stats = {6, 3, 3, 8}; rival.movementRemaining = 6;
    if (helper) {   // pomocník dojde bez hodu na (13,9) vedle cíle v pruhu (ne vedle nosiče) ⇒ asistence
        Player& h = state.getPlayer(3);
        h.id = 3; h.teamSide = TeamSide::HOME;
        h.state = PlayerState::STANDING; h.position = {15, 11};
        h.stats = {6, 3, 3, 8}; h.movementRemaining = 6;
        h.hasMoved = false; h.hasActed = false;
    }
    return state;
}
int offeredBlitzTarget(const GameState& s) {
    std::vector<Macro> macros;
    getAvailableMacros(s, macros);
    int n = 0, id = -1;
    for (const Macro& m : macros)
        if (m.type == MacroType::BLITZ) { ++n; id = m.targetId; }
    EXPECT_EQ(n, 1) << "v útoku jediný cíl";
    return id;
}
}  // namespace

TEST(MacroActions, N2OffenseBlitzGoesToTheOpponentInTheCageLane) {
    const GameState state = n2State(2, false);
    ASSERT_EQ(state.getPlayer(12).position.distanceTo(state.getPlayer(1).position), 2) << "cíl v pruhu nesousedí s nosičem";
    ASSERT_EQ(state.getPlayer(13).position.y, 0) << "konkurent na lajně = surf";
    ASSERT_GT(std::abs(state.getPlayer(13).position.y - state.getPlayer(1).position.y), 2) << "konkurent mimo pruh";
    ASSERT_EQ(blitzDiceFromLanding(state, state.getPlayer(2), state.getPlayer(12)), 2) << "na cíl v pruhu 2 kostky";
    setExtraFeaturesOff(kN2CageLaneBlitz);
    const int before = offeredBlitzTarget(state);
    setExtraFeaturesOff(0);
    EXPECT_EQ(before, 13) << "pozitivní kontrola: bez N2 vyhrává surf";
    EXPECT_EQ(offeredBlitzTarget(state), 12) << "N2: blitz na soupeře v pruhu klece";
}

TEST(MacroActions, N2LaneOnOneDieWithoutAHelperHasNoPriority) {
    const GameState state = n2State(3, false);
    ASSERT_EQ(blitzDiceFromLanding(state, state.getPlayer(2), state.getPlayer(12)), 1);
    EXPECT_EQ(offeredBlitzTarget(state), 13) << "pruh na 1 kostku bez pomocníka ⇒ další priority (surf)";
}

// P389 (kontrola, H1): přednost pruhu platí, jen když ji potvrdí výběr blitzujícího, kterým hra blitz rozbalí. Tady má
//   2 kostky na soupeře v pruhu jen roh klece (2 na (11,8)), a ten blitz bez jména nehraje (P169) — hrál by hráč 3 na
//   1 kostku a pomocník není (roh se nepočítá). Nabídka proto musí jít na surf, ne do pruhu.
TEST(MacroActions, N2LanePriorityNeedsTheBlitzerThatWillActuallyBlitz) {
    GameState state = n2State(3, false);
    Player& corner = state.getPlayer(2);
    corner.position = {11, 8}; corner.stats = {6, 4, 3, 8};
    Player& other = state.getPlayer(3);
    other.id = 3; other.teamSide = TeamSide::HOME;
    other.state = PlayerState::STANDING; other.position = {14, 4};
    other.stats = {6, 2, 3, 8}; other.movementRemaining = 6;
    other.hasMoved = false; other.hasActed = false;
    state.getPlayer(12).stats.strength = 3;
    state.getPlayer(13).stats.strength = 2;
    ASSERT_EQ(blitzDiceFromLanding(state, state.getPlayer(2), state.getPlayer(12)), 2) << "roh klece: 2 kostky";
    ASSERT_EQ(blitzDiceFromLanding(state, state.getPlayer(3), state.getPlayer(12)), 1) << "hráč 3: 1 kostka";
    ASSERT_EQ(blitzDiceFromLanding(state, state.getPlayer(3), state.getPlayer(13)), 1) << "hráč 3 na surf: 1 kostka";
    // pozitivní kontrola: když roh klece rohem není (nosič jinde), pruh přednost má
    GameState free = state.clone();
    free.getPlayer(1).position = {10, 8}; free.ball = BallState::carried({10, 8}, 1);   // 2 na (11,8) vedle nosiče, ne v rohu
    ASSERT_TRUE(inCageLaneForTest(free.getPlayer(12), free.getPlayer(1))) << "cíl dál v pruhu";
    EXPECT_EQ(offeredBlitzTarget(free), 12) << "pozitivní kontrola: blitzující se 2 kostkami ⇒ pruh";
    EXPECT_EQ(offeredBlitzTarget(state), 13) << "2 kostky jen u rohu klece ⇒ bez přednosti pruhu, surf";
}

// Kontrola P389 č. 3 (MEDIUM): riziko pruhu počítá i hod na vstání — ležící s MA < 3 vstává na 4+ (pravidla ř. 690-695),
//   nevyjde ⇒ blitz se nestane. Pozice nezávislé kontroly: nosič (10,7), ležící blitzující MA 2 ST 4 na (11,4), asistent
//   (13,5), cíl v pruhu (12,5). Chůze sama 1/6 (GFI za blok), s vstáním 1 − 5/6 · 1/2 > 0,5 ⇒ bez přednosti.
//   Pozitivní kontrola: týž hráč s MA 5 vstane bez hodu ⇒ přednost (Dice).
static GameState proneLaneState(int ma) {
    GameState s;
    s.phase = GamePhase::PLAY; s.half = 1; s.activeTeam = TeamSide::HOME;
    s.homeTeam.turnNumber = 3; s.awayTeam.turnNumber = 3;
    for (int id = 1; id <= 22; ++id) {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = id <= 11 ? TeamSide::HOME : TeamSide::AWAY;
        p.state = PlayerState::OFF_PITCH; p.position = {-1, -1};
    }
    auto put = [&](int id, int x, int y, int pma, int st) -> Player& {
        Player& p = s.getPlayer(id);
        p.position = {static_cast<int8_t>(x), static_cast<int8_t>(y)}; p.state = PlayerState::STANDING;
        p.stats = {static_cast<int8_t>(pma), static_cast<int8_t>(st), 3, 8};
        p.movementRemaining = static_cast<int8_t>(pma);
        return p;
    };
    put(1, 10, 7, 6, 3);
    s.ball = BallState::carried({10, 7}, 1);
    put(2, 11, 4, ma, 4).state = PlayerState::PRONE;
    put(3, 13, 5, 6, 3);
    put(12, 12, 5, 6, 3);
    put(13, 20, 12, 6, 3);
    return s;
}

TEST(MacroActions, N2LaneRiskCountsTheStandUpRoll) {
    const GameState slow = proneLaneState(2);
    ASSERT_GE(blitzDiceFromLanding(slow, slow.getPlayer(2), slow.getPlayer(12)), 2);
    ASSERT_LE(blitzApproachWalkFail(slow, slow.getPlayer(2), slow.getPlayer(12).position, 0), 0.5) << "chůze sama projde";
    EXPECT_EQ(laneTierForTest(slow, slow.getPlayer(2), slow.getPlayer(12)), 0) << "vstání na 4+ ⇒ riziko > 0,5";
    const GameState fast = proneLaneState(5);
    EXPECT_EQ(laneTierForTest(fast, fast.getPlayer(2), fast.getPlayer(12)), 1) << "MA 5 vstane bez hodu";
}

// Kontrola P389 č. 3 (LOW): zakořeněný hráč (MA 0, GFI ne, pravidla ř. 8577-8578) vedle cíle blitz nehodí — hra ho
//   nenabídne, blok v blitzu stojí pole (ř. 550). Dřív přehrání doběhu hlásilo „dojde“ bez kontroly rozpočtu.
//   Pozitivní kontrola: týž strom nezakořeněný dojde.
TEST(MacroActions, RootedPlayerNextToTheTargetDoesNotReachForABlitz) {
    GameState s = proneLaneState(6);
    Player& t = s.getPlayer(2);
    t.position = {11, 6}; t.state = PlayerState::STANDING; t.stats = {2, 5, 1, 9};
    t.skills.add(SkillName::TakeRoot); t.rooted = true; t.movementRemaining = 0;
    s.getPlayer(12).position = {12, 6};
    Position landing;
    EXPECT_FALSE(blitzLandingSquare(s, s.getPlayer(2), s.getPlayer(12).position, landing, 0)) << "nedojde";
    EXPECT_LT(blitzApproachWalkFail(s, s.getPlayer(2), s.getPlayer(12).position, 0), 0.0) << "riziko: nedojde";
    EXPECT_EQ(laneTierForTest(s, s.getPlayer(2), s.getPlayer(12)), 0);
    GameState free = s.clone();
    free.getPlayer(2).rooted = false; free.getPlayer(2).movementRemaining = 2;
    EXPECT_TRUE(blitzLandingSquare(free, free.getPlayer(2), free.getPlayer(12).position, landing, 0)) << "dojde";
    EXPECT_GE(blitzApproachWalkFail(free, free.getPlayer(2), free.getPlayer(12).position, 0), 0.0) << "nezakořeněný dojde";
}

// P395a (uživatel 22.12.2026): odhad doběhu počítá přehoz Sure Feet (ř. 8536-8541, jednou za kolo) — jeden přehoz na celou
//   řadu GFI. Vánice (GFI na 3+, ř. 1489-1491): blitzující MA 6 z (12,13) k cíli (12,5) = 7 polí + blok = 2 GFI.
//   Bez Sure Feet selže 1 − (4/6)² = 0,556 > 0,5 ⇒ bez přednosti pruhu; se Sure Feet 1 − (4/6)²·(1 + 2·2/6) = 0,259 ⇒
//   přednost. Pozitivní kontroly: Sure Feet už použitý v kole ⇒ jako bez; rameno vypnuté ⇒ jako bez; čítač převrácení
//   pruhu (místo 2) tikne jen u hráče se Sure Feet.
TEST(MacroActions, P395aLaneWalkRiskCountsSureFeet) {
    GameState s = proneLaneState(6);
    s.weather = Weather::BLIZZARD;
    Player& b = s.getPlayer(2);
    b.position = {12, 13}; b.state = PlayerState::STANDING; b.stats = {6, 4, 3, 8}; b.movementRemaining = 6;
    const Position t = s.getPlayer(12).position;
    ASSERT_GE(blitzDiceFromLanding(s, s.getPlayer(2), s.getPlayer(12)), 2);
    const double sv = 4.0 / 6.0, pf = 2.0 / 6.0;
    EXPECT_NEAR(blitzApproachWalkFail(s, s.getPlayer(2), t, 0), 1.0 - sv * sv, 1e-9) << "bez Sure Feet";
    EXPECT_EQ(laneTierForTest(s, s.getPlayer(2), s.getPlayer(12)), 0);

    GameState sf = s.clone();
    sf.getPlayer(2).skills.add(SkillName::SureFeet);
    EXPECT_NEAR(blitzApproachWalkFail(sf, sf.getPlayer(2), t, 0), 1.0 - sv * sv * (1.0 + 2.0 * pf), 1e-9) << "se Sure Feet";
    long before[kP395aCounters], after[kP395aCounters];
    p395aSnapshot(before);
    EXPECT_EQ(laneTierForTest(sf, sf.getPlayer(2), sf.getPlayer(12)), 1) << "riziko 0,259 ⇒ přednost";
    p395aSnapshot(after);
    EXPECT_EQ(after[2] - before[2], 1) << "měřidlo: převrácená přednost pruhu";

    GameState used = sf.clone();
    used.getPlayer(2).sureFeetRerollUsedThisTurn = true;
    EXPECT_NEAR(blitzApproachWalkFail(used, used.getPlayer(2), t, 0), 1.0 - sv * sv, 1e-9) << "Sure Feet už použitý";

    const bool prev = setP395aSureFeet(false);
    EXPECT_NEAR(blitzApproachWalkFail(sf, sf.getPlayer(2), t, 0), 1.0 - sv * sv, 1e-9) << "rameno vypnuté";
    setP395aSureFeet(prev);

    p395aSnapshot(before);
    laneTierForTest(s, s.getPlayer(2), s.getPlayer(12));
    p395aSnapshot(after);
    EXPECT_EQ(after[2] - before[2], 0) << "bez Sure Feet se nic nepřevrací";

    // Kontrola P395a nález 6: hráč se Sure Feet, kterému Sure Feet rozhodnutí nezmění (pěkné počasí: 0,306 i 0,074 ≤ 0,5
    //   ⇒ přednost tak jako tak), se jako převrácení nepočítá.
    GameState nice = sf.clone();
    nice.weather = Weather::NICE;
    p395aSnapshot(before);
    EXPECT_EQ(laneTierForTest(nice, nice.getPlayer(2), nice.getPlayer(12)), 1);
    p395aSnapshot(after);
    EXPECT_EQ(after[2] - before[2], 0) << "Sure Feet nic nezměnil ⇒ bez převrácení";
}

// Kontrola P389 č. 4 (L2): Tentacles (ř. 8586-8591) drží utíkajícího při úhybu — 2D6 + ST utíkajícího − ST chapadláka,
//   5 a méně ⇒ stojí, blitz se nestane. Riziko doběhu pro přednost pruhu je dřív nepočítalo (Monte Carlo 0,609 proti
//   chůzi 0,444). ST 3 proti ST 5: odejde na 2D6 ≥ 8 = 15/36.
TEST(MacroActions, LaneWalkRiskCountsTentacles) {
    GameState plain = proneLaneState(6);
    Player& b = plain.getPlayer(2);
    b.position = {15, 5}; b.state = PlayerState::STANDING; b.stats = {6, 3, 3, 8}; b.movementRemaining = 6;
    Player& o = plain.getPlayer(14);
    o.id = 14; o.teamSide = TeamSide::AWAY; o.state = PlayerState::STANDING; o.position = {16, 5};
    o.stats = {4, 5, 2, 9}; o.movementRemaining = 4;
    GameState tent = plain.clone();
    tent.getPlayer(14).skills.add(SkillName::Tentacles);
    const Position t = plain.getPlayer(12).position;
    const double fPlain = blitzApproachWalkFail(plain, plain.getPlayer(2), t, 0);
    const double fTent = blitzApproachWalkFail(tent, tent.getPlayer(2), t, 0);
    ASSERT_GT(fPlain, 0.0) << "pozitivní kontrola: doběh začíná úhybem";
    ASSERT_LE(fPlain, 0.5);
    EXPECT_NEAR(1.0 - fTent, (1.0 - fPlain) * 15.0 / 36.0, 1e-9) << "úspěch × šance vyprostit se";
    ASSERT_GE(blitzDiceFromLanding(plain, plain.getPlayer(2), plain.getPlayer(12)), 2);
    EXPECT_EQ(laneTierForTest(plain, plain.getPlayer(2), plain.getPlayer(12)), 1) << "bez Tentacles přednost";
    EXPECT_EQ(laneTierForTest(tent, tent.getPlayer(2), tent.getPlayer(12)), 0) << "s Tentacles riziko > 0,5";
}

// Kontrola P389 č. 4 (L3; oprava z kontroly č. 3): stupeň pruhu v nabídce se počítá z kostek bez Dauntless, jako ho
//   potvrdí výběr blitzujícího (`laneBlitzerPick`). Dauntless hráč ST 3 na ST 4 s asistencí: s Dauntless 2 kostky,
//   bez něj 1 — a pomocník není ⇒ přednost nemá ani v nabídce. Pozitivní kontrola: cíl ST 3 ⇒ 2 kostky i bez Dauntless.
TEST(MacroActions, OfferLaneTierIgnoresDauntlessLikeTheConfirmation) {
    GameState s = proneLaneState(6);
    Player& b = s.getPlayer(2);
    b.position = {12, 2}; b.state = PlayerState::STANDING; b.stats = {6, 3, 3, 8}; b.movementRemaining = 6;
    b.skills.add(SkillName::Dauntless);
    s.getPlayer(3).hasMoved = true; s.getPlayer(3).hasActed = true;   // asistuje z (13,5), sám nepomáhá ani neblitzuje
    s.getPlayer(12).stats.strength = 4;
    ASSERT_TRUE(inCageLaneForTest(s.getPlayer(12), s.getPlayer(1))) << "cíl v pruhu klece";
    ASSERT_EQ(blitzDiceFromLanding(s, s.getPlayer(2), s.getPlayer(12), true), 2) << "s Dauntless 2 kostky";
    ASSERT_EQ(blitzDiceFromLanding(s, s.getPlayer(2), s.getPlayer(12), false), 1) << "bez Dauntless 1";
    EXPECT_EQ(laneTierForTest(s, s.getPlayer(2), s.getPlayer(12)), 0) << "potvrzení: 1 kostka bez pomocníka";
    EXPECT_EQ(offerLaneTierForTest(s, s.getPlayer(2), s.getPlayer(12)), 0) << "nabídka jako potvrzení";
    GameState weak = s.clone();
    weak.getPlayer(12).stats.strength = 3;
    EXPECT_EQ(offerLaneTierForTest(weak, weak.getPlayer(2), weak.getPlayer(12)), 1) << "pozitivní kontrola: 2 kostky";
}

// P389 (kontrola č. 2, nález 1; pozice z jejího generátoru, semínko 363): přednost pruhu dostal blitz, který k bloku
//   dojde jen asi ve 31 % (2 000 běhů s náhodnými kostkami). Riziko doběhu (0,333) sedí — blitzující 18 má ale Really
//   Stupid bez spoluhráče vedle (4+), takže polovina blitzů propadne už na aktivaci. Riziko pro přednost pruhu teď
//   = doběh po chůzi hry × hod na aktivaci; proti „3 ano“ uživatele (riskantní blitz přednost nemá).
TEST(MacroActions, N2LaneRiskCountsTheActivationRoll) {
    GameState s;
    s.phase = GamePhase::PLAY; s.activeTeam = TeamSide::AWAY; s.half = 1;
    s.homeTeam.turnNumber = 3; s.awayTeam.turnNumber = 3; s.weather = Weather::NICE;
    s.awayTeam.blitzUsedThisTurn = false;
    auto put = [&](int id, TeamSide side, Position pos, int ma, int st, int ag, std::initializer_list<SkillName> sk,
                   bool prone = false, bool moved = false) {
        Player& q = s.getPlayer(id);
        q.id = id; q.teamSide = side; q.position = pos;
        q.state = prone ? PlayerState::PRONE : PlayerState::STANDING;
        q.stats = {static_cast<int8_t>(ma), static_cast<int8_t>(st), static_cast<int8_t>(ag), 8};
        q.movementRemaining = static_cast<int8_t>(ma); q.hasMoved = moved; q.hasActed = moved;
        for (SkillName k : sk) q.skills.add(k);
    };
    const TeamSide H = TeamSide::HOME, A = TeamSide::AWAY;
    put(1, H, {5, 0}, 3, 3, 4, {});
    put(2, H, {6, 0}, 8, 3, 4, {});
    put(3, H, {7, 0}, 9, 3, 5, {});
    put(4, H, {7, 6}, 3, 3, 2, {SkillName::Dodge}, true);
    put(5, H, {3, 7}, 3, 3, 2, {SkillName::Tackle});
    put(6, H, {1, 1}, 9, 3, 3, {});
    put(12, A, {8, 2}, 3, 4, 2, {});
    put(13, A, {7, 1}, 9, 5, 2, {}, true);
    put(14, A, {7, 3}, 6, 5, 1, {});
    put(15, A, {9, 1}, 8, 3, 2, {});
    put(16, A, {9, 3}, 4, 5, 2, {SkillName::Tackle}, true, true);
    put(17, A, {12, 1}, 8, 3, 1, {});
    put(18, A, {2, 6}, 6, 5, 3, {SkillName::Dodge, SkillName::StandFirm, SkillName::ReallyStupid});
    s.getPlayer(2).skills.add(SkillName::Sprint);
    s.getPlayer(3).skills.add(SkillName::Guard);
    s.getPlayer(5).skills.add(SkillName::Sprint);
    s.getPlayer(13).skills.add(SkillName::BreakTackle);
    s.getPlayer(14).skills.add(SkillName::TakeRoot);
    s.getPlayer(16).skills.add(SkillName::ReallyStupid); s.getPlayer(16).skills.add(SkillName::Sprint);
    s.getPlayer(17).skills.add(SkillName::StandFirm);
    s.ball = BallState::carried({8, 2}, 12);
    const Player& b = s.getPlayer(18);
    const Player& t = s.getPlayer(2);
    ASSERT_TRUE(inCageLaneForTest(t, s.getPlayer(12))) << "cíl 2 v pruhu klece";
    ASSERT_EQ(blitzDiceFromLanding(s, b, t), 2) << "2 kostky z pole dopadu";
    const double walk = blitzApproachWalkFail(s, b, t.position, 0);
    EXPECT_LE(walk, 0.5) << "doběh sám pod půlkou";
    // Monte Carlo na chůzi hry: rozbalení blitzu s náhodnými kostkami — jak často se hodí blok
    int reached = 0;
    const int runs = 600;
    for (int k = 0; k < runs; ++k) {
        GameState sim = s.clone();
        struct Counting : DiceRollerBase {
            DiceRoller r;
            bool block = false;
            explicit Counting(uint32_t seed) : r(seed) {}
            int rollD6() override { return r.rollD6(); }
            int rollD8() override { return r.rollD8(); }
            BlockDiceFace rollBlockDie() override { block = true; return BlockDiceFace::PUSHED; }
        } dice(static_cast<uint32_t>(9000 + k));
        greedyExpandMacro(sim, Macro{MacroType::BLITZ, -1, 2, {-1, -1}}, dice);
        if (dice.block) ++reached;
    }
    const double mcFail = 1.0 - static_cast<double>(reached) / runs;
    EXPECT_GT(mcFail, 0.5) << "rozbalení: blitz spíš propadne";
    EXPECT_NEAR(mcFail, 1.0 - (1.0 - walk) * 0.5, 0.08) << "doběh × Really Stupid 4+ sedí na skutečné rozbalení";
    EXPECT_EQ(laneTierForTest(s, b, t), 0) << "riskantní blitz do pruhu bez přednosti";
    GameState calm = s.clone();
    calm.getPlayer(18).skills.remove(SkillName::ReallyStupid);
    EXPECT_EQ(laneTierForTest(calm, calm.getPlayer(18), calm.getPlayer(2)), 1)
        << "pozitivní kontrola: bez hodu na aktivaci přednost pruhu (2 kostky)";
}

TEST(MacroActions, N2LaneOnOneDieWithAHelperFirstBringsTheHelper) {
    const GameState state = n2State(3, true);
    EXPECT_EQ(offeredBlitzTarget(state), 12) << "s pomocníkem k ruce má pruh přednost";

    GameState s = state.clone();
    struct Sixes : DiceRollerBase {
        int rollD6() override { return 6; }
        int rollD8() override { return 1; }
    } dice;
    long before[kP389Counters], after[kP389Counters];
    p389Snapshot(before);
    const MacroExpansionResult r = greedyExpandMacro(s, Macro{MacroType::BLITZ, -1, 12, {-1, -1}}, dice);
    p389Snapshot(after);
    EXPECT_EQ(after[0] - before[0], 1) << "čítač: napřed pomocník";
    EXPECT_EQ(after[3] - before[3], 0) << "čítač pojistky: výběr pomocníka v rozbalení = stupeň pruhu (kontrola č. 6)";
    ASSERT_FALSE(r.actions.empty());
    int blitzer = -1;
    for (const Action& a : r.actions) if (a.type == ActionType::BLITZ) blitzer = a.playerId;
    ASSERT_GT(blitzer, 0) << "blitz se zahraje";
    const int helper = blitzer == 2 ? 3 : 2;
    EXPECT_EQ(r.actions.front().playerId, helper) << "napřed pomocník";
    EXPECT_EQ(s.getPlayer(helper).position.distanceTo(state.getPlayer(12).position), 1) << "pomocník vedle cíle";
    EXPECT_GT(s.getPlayer(helper).position.distanceTo(state.getPlayer(1).position), 1) << "ne vedle nosiče";
    // kostky z pole dopadu s pomocníkem na místě = 2 (týž výpočet jako plán)
    GameState placed = state.clone();
    placed.getPlayer(helper).position = s.getPlayer(helper).position;
    placed.getPlayer(helper).hasMoved = placed.getPlayer(helper).hasActed = true;
    EXPECT_EQ(blitzDiceFromLanding(placed, placed.getPlayer(blitzer), placed.getPlayer(12)), 2);
}

// P389 (uživatel 19.12.2026 „3 ano“): riskantní blitz (doběh pod 50 %) přednost pruhu klece nemá — jde se dál podle
//   priorit (surf). Blitzující 2 z (12,3) v zóně hosta na (13,3): úhyb 3+ (riziko 1/3) — pozitivní kontrola, pruh.
//   S MA 3 k tomu 2 GFI (jedno na poslední pole, jedno za blok) ⇒ selže v 1 − 2/3 · 25/36 = 0,537 ⇒ bez přednosti, surf.
//   OPRAVENO 19.12. (kontrola P389 č. 2): dřív hosté na (11,5) a (13,5) a riziko 0,875 z hladové cesty — hra jde jinudy
//   a úhybům se vyhne (0,167), takže ten blitz riskantní nebyl. Riziko teď z chůze hry (`blitzApproachWalkFail`).
TEST(MacroActions, N2RiskyApproachToTheLaneHasNoPriority) {
    auto withMarkers = [](std::initializer_list<Position> ps) {
        GameState s = n2State(2, false);
        s.getPlayer(2).position = {12, 3};
        int id = 14;
        for (Position p : ps) {
            Player& e = s.getPlayer(id);
            e.id = id++; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
            e.position = p; e.stats = {6, 3, 3, 8};
        }
        return s;
    };
    const GameState safe = withMarkers({{13, 3}});
    ASSERT_NEAR(blitzApproachWalkFail(safe, safe.getPlayer(2), safe.getPlayer(12).position, 0), 1.0 / 3.0, 1e-9);
    EXPECT_EQ(offeredBlitzTarget(safe), 12) << "pozitivní kontrola: doběh nad 50 % ⇒ pruh";
    GameState risky = withMarkers({{13, 3}});
    risky.getPlayer(2).stats.movement = 3;
    risky.getPlayer(2).movementRemaining = 3;
    ASSERT_NEAR(blitzApproachWalkFail(risky, risky.getPlayer(2), risky.getPlayer(12).position, 0),
                1.0 - (2.0 / 3.0) * (25.0 / 36.0), 1e-9);
    ASSERT_EQ(blitzDiceFromLanding(risky, risky.getPlayer(2), risky.getPlayer(12)), 2) << "kostky by pruhu stačily";
    EXPECT_EQ(offeredBlitzTarget(risky), 13) << "doběh pod 50 % ⇒ bez přednosti pruhu, surf";
    // Hosté na (11,5) a (13,5): hladová cesta mezi nimi hlásí 0,875, hra je obejde (0,306) ⇒ přednost pruhu ano.
    const GameState around = withMarkers({{11, 5}, {13, 5}});
    ASSERT_GT(blitzApproachRiskForTest(around, around.getPlayer(2), around.getPlayer(12)), 0.5) << "hladová cesta";
    ASSERT_LT(blitzApproachWalkFail(around, around.getPlayer(2), around.getPlayer(12).position, 0), 0.5) << "chůze hry";
    EXPECT_EQ(offeredBlitzTarget(around), 12) << "riziko z chůze hry, ne z hladové cesty ⇒ pruh";
}

// P389 (uživatel 19.12.2026: „vždy musí počítat z místa sousedícího s cílem blocku při blitzu … v plánu i exekuci“):
//   příznak kostek blitzu (makro i surová akce) z pole dopadu. Host 13 stojí vedle startu blitzujícího (asistence obránci
//   na startu, ř. 1662-1669), na poli dopadu u cíle už ne ⇒ ze startu −2, z pole dopadu 1 kostka.
TEST(MacroActions, BlitzDiceFeatureComesFromTheLandingSquare) {
    GameState state = makeMinimalState();
    Player& b = state.getPlayer(1);
    b.position = {8, 7};
    Player& t = state.getPlayer(12);
    t.position = {12, 7};
    Player& e = state.getPlayer(13);
    e.id = 13; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
    e.position = {8, 8}; e.stats = {6, 3, 3, 8};
    state.ball = BallState::onGround({1, 1});
    ASSERT_EQ(blockDiceCount(state, b, t), -2) << "ze startu asistence obránci";
    ASSERT_EQ(blitzDiceFromLanding(state, b, t), 1) << "z pole dopadu bez ní";

    float mf[NUM_ACTION_FEATURES] = {};
    extractMacroFeatures(state, Macro{MacroType::BLITZ, 1, 12, {-1, -1}}, mf);
    EXPECT_FLOAT_EQ(mf[11], 1.0f / 3.0f) << "makro BLITZ: kostky z pole dopadu";
    float af[NUM_ACTION_FEATURES] = {};
    extractActionFeatures(state, Action{ActionType::BLITZ, 1, 12, t.position}, af);
    EXPECT_FLOAT_EQ(af[11], 1.0f / 3.0f) << "akce BLITZ: kostky z pole dopadu";
}

TEST(MacroActions, P211OnOffenseTheEscapeGoesOutOfBlitzReach) {
    const GameState state = p211State(true);
    Macro esc;
    ASSERT_TRUE(endOfTurnEscape(state, esc)) << "agilní hráč v kontaktu má na konci tahu kam utéct";
    EXPECT_EQ(esc.playerId, 1);
    EXPECT_EQ(countTacklezones(state, esc.targetPos, TeamSide::HOME), 0);
    EXPECT_GT(esc.targetPos.distanceTo({11, 7}), 8) << "mimo dosah blitzu soupeře";
    EXPECT_TRUE(esc.targetPos.y > 0 && esc.targetPos.y < 14) << "ne na kraj hřiště";

    GameState s = state.clone();
    FixedDiceRoller dice(std::vector<int>(40, 6));
    const MacroExpansionResult r = greedyExpandMacro(s, esc, dice);
    ASSERT_FALSE(r.actions.empty());
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(s.getPlayer(1).position, esc.targetPos) << "přesun dojde na nabídnuté pole";
}

// Review 16.10.2026: roh klece (vedle našeho nosiče) na konci tahu neutíká, i když je agilní a v kontaktu.
TEST(MacroActions, CageCornerNextToOurCarrierDoesNotEscape) {
    GameState state = p211State(true);
    const Position gr = state.getPlayer(1).position;
    const Position cp{static_cast<int8_t>(gr.x - 1), static_cast<int8_t>(gr.y + 1)};
    state.getPlayer(2).position = cp;                    // nosič hned vedle (diagonálně) ⇒ hráč 1 je roh
    state.ball = BallState::carried(cp, 2);
    Macro esc;
    EXPECT_FALSE(endOfTurnEscape(state, esc)) << "roh klece neopouští nosiče";
}

// Uživatel 16.10.2026: „od nosiče a míče utíkat nemá“. Hráč 1 značí soupeřova nosiče 12 ⇒ zůstává.
TEST(MacroActions, DefenderMarkingTheCarrierDoesNotEscape) {
    GameState state = p211State(false);
    state.ball = BallState::carried({11, 7}, 12);                  // nosič soupeře 12 hned vedle
    Macro ctrl;
    ASSERT_TRUE(endOfTurnEscape(p211State(false), ctrl)) << "pozitivní kontrola: vedle nenosiče utíká";
    Macro esc;
    EXPECT_FALSE(endOfTurnEscape(state, esc)) << "značení nosiče má přednost před útěkem";
}

// Volný míč vedle hráče: útěk (jinak do dvou sloupců za soupeřem) ho od míče nevzdálí.
TEST(MacroActions, EscapeNeverMovesAwayFromALooseBall) {
    GameState state = p211State(false);
    const Position gr = state.getPlayer(1).position;
    // míč na straně soupeře (vedle něj): obvyklý útěk dozadu do dvou sloupců by od míče vzdálil
    state.ball = BallState::onGround({static_cast<int8_t>(gr.x + 1), static_cast<int8_t>(gr.y + 1)});
    Macro esc;
    if (endOfTurnEscape(state, esc)) {
        EXPECT_LE(esc.targetPos.distanceTo(state.ball.position), gr.distanceTo(state.ball.position))
            << "od volného míče se neutíká";
    }
}

// V obraně (míč má soupeř) do dvou sloupců: čelo soupeře x=11, naše zóna x=0 ⇒ přední řada x=9
// (jedno prázdné pole mezi), druhá x=8 — ne „co nejdál“.
TEST(MacroActions, P211OnDefenseTheEscapeGoesIntoTheTwoColumnLine) {
    const GameState state = p211State(false);
    Macro esc;
    ASSERT_TRUE(endOfTurnEscape(state, esc));
    EXPECT_EQ(esc.targetPos.x, 9) << "přední řada s jedním prázdným polem od soupeře";
    EXPECT_EQ(countTacklezones(state, esc.targetPos, TeamSide::HOME), 0);
}

// V obraně co nejkratší odskok, ne pole se slabší odpovědí o řady stranou: pomalý soupeř 13 s Mighty
// Blow (MA3, dosah 5) dosáhne na sloupec x=9 kolem y=7, ne na y≤3 — dřív tam hráč utekl a nechal díru.
TEST(MacroActions, P211OnDefenseTheEscapeStaysInItsRow) {
    GameState state = p211State(false);
    Player& mb = state.getPlayer(13);
    mb.id = 13; mb.teamSide = TeamSide::AWAY; mb.state = PlayerState::STANDING;
    mb.position = {6, 10}; mb.stats = {3, 4, 2, 9}; mb.movementRemaining = 3;
    mb.skills.add(SkillName::MightyBlow);
    Macro esc;
    ASSERT_TRUE(endOfTurnEscape(state, esc));
    EXPECT_EQ(esc.targetPos.x, 9);
    EXPECT_LE(std::abs(esc.targetPos.y - 7), 1) << "odskok o pole, ne o řady stranou";
}

// Doktrína P131 (uživatel 03.10.2026: „nestoupat na kraj hřiště - a když mám frenzy tak ne ani o jedno vedle“) platí
//   i pro odskok na konci tahu (review 8.12.2026, týž princip jako P345 zaostalec): dřív jen „ne na řadu 0/14“.
//   Běžec u horního kraje (10,1) v kontaktu se soupeřem (11,1); obrana odskakuje do sloupce 9. Ležící soupeři
//   (bez zón) zaberou (9,2)–(9,4) ⇒ ve sloupci 9 zbývá jen (9,1). Bez Frenzy tam odskočí (pozitivní kontrola, že
//   deska pravidla rozliší); soupeř s Frenzy ⇒ jinam aspoň na řadu 2, nebo vůbec.
TEST(MacroActions, P211EscapeKeepsTwoRowsFromTheSidelineAgainstFrenzy) {
    auto escape = [](bool frenzy) {
        GameState state = p211State(false);
        state.getPlayer(1).position = {10, 1};
        state.getPlayer(12).position = {11, 1};
        if (frenzy) state.getPlayer(12).skills.add(SkillName::Frenzy);
        int id = 14;
        for (int8_t y = 2; y <= 4; ++y) {
            Player& pr = state.getPlayer(id++);
            pr.id = static_cast<int>(id - 1); pr.teamSide = TeamSide::AWAY; pr.state = PlayerState::PRONE;
            pr.position = {9, y}; pr.stats = {6, 3, 3, 8};
        }
        Macro esc;
        return endOfTurnEscape(state, esc) ? esc.targetPos : Position{-1, -1};
    };
    const Position plain = escape(false);
    ASSERT_EQ(plain, (Position{9, 1})) << "předpoklad: bez Frenzy odskok na řadu 1 (" << int(plain.x) << "," << int(plain.y) << ")";
    const Position fr = escape(true);
    EXPECT_TRUE(fr.x < 0 || (fr.y >= 2 && fr.y <= 12)) << "proti Frenzy odskok u kraje (" << int(fr.x) << "," << int(fr.y) << ")";
}

// Hráč bez Dodge s AG 3 v kontaktu neutíká (RepositionNotForEngagedPlayer výš) — a agilní hráč
// neuteče, když všechna pole v dosahu leží v cizí tacklezoně.
TEST(MacroActions, P211NoEscapeWhenEverySquareIsCovered) {
    GameState state = makeMinimalState();
    Player& gr = state.getPlayer(1);
    gr.stats = {1, 2, 4, 7};   // jediné pole pohybu
    gr.movementRemaining = 1;
    gr.skills.add(SkillName::Dodge);
    const Position ring[] = {{11, 7}, {9, 7}, {10, 9}, {10, 5}};
    int id = 12;
    for (const Position& pos : ring) {
        Player& e = state.getPlayer(id);
        e.id = id; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
        e.position = pos; e.stats = {6, 3, 3, 8}; e.movementRemaining = 6;
        ++id;
    }
    state.ball = BallState::carried({11, 7}, 12);
    Macro esc;
    EXPECT_FALSE(endOfTurnEscape(state, esc));
}

TEST(MacroActions, P211PlayerWithoutAgilityDoesNotEscape) {
    GameState state = p211State(false);
    state.getPlayer(1).stats = {6, 3, 3, 8};
    state.getPlayer(1).skills = {};
    Macro esc;
    EXPECT_FALSE(endOfTurnEscape(state, esc));
}

// Regression for Strategy 0.5 (intercept lane, research_fable_20260709
// section 3b): on defense the first goal-side defender must be sent into
// the carrier's ACTUAL Y lane, between the carrier and the defended
// endzone -- not to a fixed-Y spot.
// NEGATIVE CONTROL: pre-patch the defensive chain can only emit fixed Ys
// (safety y=7, guards y=5/9, screen y in {3,5,7,9,11}) or the carrier's
// own square as marker ({8,2} here); the intercept point {4,2} is emitted
// by nothing, and this defender gets the safety spot {0,7} instead -- the
// EXPECT_TRUE below fails without the patch.
TEST(MacroActions, DefensiveRepositionTargetsCarrierLane) {
    GameState state = makeMinimalState();
    // AWAY carrier sprinting the flank at y=2, attacking toward x=0.
    state.getPlayer(12).position = {8, 2};
    state.ball = BallState::carried({8, 2}, 12);
    // Free HOME defender (MA6), goal-side of the carrier, off the lane.
    state.getPlayer(1).position = {5, 7};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // Intercept point = {(8 + 0) / 2, clamp(2, 1, 13)} = {4, 2}.
    bool hasLaneIntercept = false;
    for (auto& m : macros) {
        if (m.type == MacroType::REPOSITION && m.playerId == 1 &&
            m.targetPos.x == 4 && m.targetPos.y == 2) {
            hasLaneIntercept = true;
        }
    }
    EXPECT_TRUE(hasLaneIntercept);
}

// Doktrína P131 (uživatel 03.10.2026: „a když mám frenzy tak ne ani o jedno vedle“) i pro obranný průsek (review
//   8.12.2026, týž princip jako P345): řada průseku se ořezávala vždy na 1..13 a pole mimo kontakt (P211e) bralo
//   i řadu 1. Nosič soupeře na řadě 1 ⇒ průsek (4,1); s Frenzy (4,2). Ve druhé části stojí soupeř #13 (3,3) u (4,2)
//   ⇒ P211e hledá nejbližší pole mimo kontakt — nejblíž obránci (6,0) je (5,1) na řadě 1, proti Frenzy zakázané.
TEST(MacroActions, InterceptLaneKeepsTwoRowsFromTheSidelineAgainstFrenzy) {
    auto laneTarget = [](bool frenzy, bool contact) {
        GameState state = makeMinimalState();
        state.getPlayer(12).position = {8, 1};
        state.ball = BallState::carried({8, 1}, 12);
        state.getPlayer(1).position = contact ? Position{6, 0} : Position{5, 7};
        if (frenzy) state.getPlayer(12).skills.add(SkillName::Frenzy);
        if (contact) {
            Player& o = state.getPlayer(13);
            o.id = 13; o.teamSide = TeamSide::AWAY; o.state = PlayerState::STANDING;
            o.position = {3, 3}; o.stats = {6, 3, 3, 8}; o.movementRemaining = 6;
        }
        std::vector<Macro> macros;
        getAvailableMacros(state, macros);
        Position t{-1, -1};
        for (auto& m : macros)
            if (m.type == MacroType::REPOSITION && m.playerId == 1) t = m.targetPos;
        return t;
    };
    EXPECT_EQ(laneTarget(false, false), (Position{4, 1})) << "pozitivní kontrola: bez Frenzy průsek na řadě 1";
    EXPECT_EQ(laneTarget(true, false), (Position{4, 2})) << "proti Frenzy průsek aspoň na řadě 2";
    const Position c = laneTarget(true, true);
    EXPECT_TRUE(c.y >= 2 && c.y <= 12) << "P211e proti Frenzy u kraje (" << int(c.x) << "," << int(c.y) << ")";
}

// Guard (passes pre- and post-patch): a defender already beaten by the
// carrier (not goal-side) must NOT chase the intercept lane; it falls
// through to Strategy 1 (safety) exactly as before the patch.
TEST(MacroActions, DefensiveRepositionInterceptRequiresGoalSide) {
    GameState state = makeMinimalState();
    // Same flank carrier, but the defender starts 4 squares BEHIND the
    // play (carrier attacks toward x=0, defender at x=12): not goal-side.
    state.getPlayer(12).position = {8, 2};
    state.ball = BallState::carried({8, 2}, 12);
    state.getPlayer(1).position = {12, 7};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    bool hasSafety = false;
    for (auto& m : macros) {
        if (m.type != MacroType::REPOSITION || m.playerId != 1) continue;
        EXPECT_NE(m.targetPos.y, 2);
        if (m.targetPos.x == 0 && m.targetPos.y == 7) hasSafety = true;
    }
    EXPECT_TRUE(hasSafety);
}

// W-DOSAH INVARIANT (04.09.2026, uzivatel 02.09.: "2 nesmi existovat"). Cil,
// na ktery se neda dojit ani do konce pule, se nesmi nabidnout VUBEC -- bez
// ohledu na to, jak byl vypocitan. Safety spot je PEVNA souradnice
// {myEndzone, 7}: hrac na opacnem konci hriste v poslednim kole pule na ni
// nedojde, ani s GFI, ani se zbylym casem (zadny uz nezbyva).
TEST(MacroActions, RepositionNeverOffersTargetUnreachableByEndOfHalf) {
    GameState state = makeMinimalState();
    // AWAY carries the ball mid-field (not on the flank) -- keeps HOME's
    // defender out of both the cage-tag and intercept-lane strategies, so
    // generation falls through to Strategy 1 (safety, {myEndzone, 7}).
    state.getPlayer(12).position = {12, 7};
    state.ball = BallState::carried({12, 7}, 12);
    // HOME defender at the far touchline, movement already spent, on the
    // half's LAST turn: even GFI plus every remaining turn's full MA cannot
    // cover the 24 squares back to the safety spot at {0, 7}.
    Player& p1 = state.getPlayer(1);
    p1.position = {24, 7};
    p1.movementRemaining = 0;  // isFreeToAct() needs !hasMoved, so this stays false
    state.homeTeam.turnNumber = 8;  // turnsLeft == 1

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    for (auto& m : macros) {
        if (m.type != MacroType::REPOSITION || m.playerId != 1) continue;
        FAIL() << "REPOSITION offered an unreachable target ("
               << static_cast<int>(m.targetPos.x) << ","
               << static_cast<int>(m.targetPos.y) << ")";
    }
}

// W-GFI (04.09.2026, NASAZENO 09.09.2026, nepodmineny). Pred timhle
// rozhodnutim expandReposition NIKDY nedovolil volnemu hraci GFI (hardcoded
// +0 headroom) -- chuze se zastavila o pole driv i kdyz bylo riziko levne.
// Ted, kdyz uz neni koho ztratit, cena P_fail * zbyvajici je vzdy < 1, takze
// se GFI povoli; fixni 6 ho nechá uspet.
TEST(MacroExpansion, RepositionGfiClosesTheGapWhenTeammatesAreFree) {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.position = {10, 7};
    p1.movementRemaining = 3;
    p1.hasMoved = false;
    const Position target{14, 7};  // distance 4: needs exactly 1 GFI square

    const Macro macro{MacroType::REPOSITION, 1, -1, target};
    FixedDiceRoller dice(std::vector<int>(10, 6));
    greedyExpandMacro(state, macro, dice);
    EXPECT_EQ(state.getPlayer(1).position, target)
        << "no teammate left to lose, GFI succeeds -- must reach it";
}

// Same gap, but ten teammates still have to act and the team reroll is
// already spent this turn: P_fail (1/6, no reroll) * 10 > 1, so the arm
// must stay conservative -- price, not a blank check.
TEST(MacroExpansion, RepositionGfiStaysConservativeWhenExpensive) {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.position = {10, 7};
    p1.movementRemaining = 3;
    p1.hasMoved = false;
    const Position target{14, 7};
    const Macro macro{MacroType::REPOSITION, 1, -1, target};

    for (int id = 2; id <= 11; ++id) {
        Player& mate = state.getPlayer(id);
        mate.id = id;
        mate.teamSide = TeamSide::HOME;
        mate.state = PlayerState::STANDING;
        mate.position = {static_cast<int8_t>(1 + id), 1};
        mate.stats = {6, 3, 3, 8};
        mate.movementRemaining = 6;
        mate.hasMoved = false;
        mate.hasActed = false;
    }
    state.homeTeam.rerolls = 1;
    state.homeTeam.rerollUsedThisTurn = true;  // no reroll left this turn

    FixedDiceRoller dice(std::vector<int>(10, 6));  // would succeed if tried
    greedyExpandMacro(state, macro, dice);
    EXPECT_NE(state.getPlayer(1).position, target)
        << "ten teammates still to act, no reroll -- GFI must NOT be offered here";
}

// Rewritten 2026-08-11. A pass used to be offered to anyone with the ball,
// at any agility, toward any team-mate ahead. For a dwarf side that is a
// standing invitation to lose the drive: 21 turnovers on the 08-11 corpus
// came from our own AG2 throws and catches. Two rolls at AG2 complete about
// a quarter of the time. The rule now is the user's: dwarves pass "only in
// an emergency", and emergency is defined, not felt.
TEST(MacroActions, ShortPassBetweenGoodHandsIsOffered) {
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {5, 7};
    state.getPlayer(1).stats = {6, 3, 4, 8};      // AG4 thrower
    state.ball = BallState::carried({5, 7}, 1);
    state.homeTeam.passUsedThisTurn = false;

    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {8, 7};                          // short, no tackle zones
    p2.stats = {6, 3, 4, 8};                       // AG4 catcher
    p2.movementRemaining = 6;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::PASS_ACTION));
}

TEST(MacroActions, LowAgilityPassIsNotOfferedAsARoutineOption) {
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {5, 7};
    state.getPlayer(1).stats = {4, 3, 2, 9};      // AG2 Longbeard
    state.ball = BallState::carried({5, 7}, 1);
    state.homeTeam.passUsedThisTurn = false;
    state.homeTeam.turnNumber = 1;                 // plenty of time left

    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {12, 7};
    p2.stats = {4, 3, 2, 9};                       // AG2 catcher
    p2.movementRemaining = 4;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::PASS_ACTION))
        << "two AG2 rolls complete about a quarter of the time";
}

TEST(MacroActions, TheSameBadPassIsOfferedWhenTheHalfEndsWithoutIt) {
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {14, 7};         // 11 from the endzone, MA4
    state.getPlayer(1).stats = {4, 3, 2, 9};
    state.ball = BallState::carried({14, 7}, 1);
    state.homeTeam.passUsedThisTurn = false;
    state.homeTeam.turnNumber = 8;                 // last turn of the half

    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {18, 7};                         // 7 out, MA6 -> he reaches it
    p2.stats = {6, 3, 2, 9};
    p2.movementRemaining = 6;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::PASS_ACTION))
        << "the carrier cannot reach the endzone and the half ends anyway";
}

TEST(MacroActions, AnAdjacentTeamMateIsOfferedBecauseTheHandOffIsWhatHappens) {
    // Same two agilities the routine-pass test rejects at range, but adjacent.
    // expandPass runs HAND_OFF for a neighbour, and resolveHandOff has no throw
    // roll -- so the offer is worth the catch alone (AG3, +1, in the clear:
    // 3+ = 67%), not catch times a throw that never gets made (33%).
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {5, 7};
    state.getPlayer(1).stats = {4, 3, 2, 9};       // AG2 Longbeard holds it
    state.ball = BallState::carried({5, 7}, 1);
    state.homeTeam.passUsedThisTurn = false;
    state.homeTeam.turnNumber = 1;                 // no emergency to lean on

    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {6, 7};                          // adjacent, one square ahead
    p2.stats = {6, 3, 3, 8};                       // AG3 Blitzer
    p2.movementRemaining = 6;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    bool toTheNeighbour = false;
    for (auto& m : macros) {
        if (m.type == MacroType::PASS_ACTION && m.targetId == 2) toTheNeighbour = true;
    }
    EXPECT_TRUE(toTheNeighbour)
        << "a hand-off to an adjacent AG3 team-mate is a 3+ catch, not a throw";
}

TEST(MacroActions, AGoodCarrierIsNotOfferedAHandOffToWorseHandsAhead) {
    // The regression the swap gate exists for. Pricing hand-offs correctly but
    // leaving the old "is he ahead" gate in place moved the Longbeard share of
    // carrying turns from 1-4% to 6-10% over 3000 games, because a Runner could
    // legally give the ball to any Longbeard standing one square further up.
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {5, 7};
    state.getPlayer(1).stats = {6, 3, 3, 8};      // Runner, AG3
    state.getPlayer(1).skills.add(SkillName::SureHands);
    state.ball = BallState::carried({5, 7}, 1);
    state.homeTeam.passUsedThisTurn = false;
    state.homeTeam.turnNumber = 1;                 // no emergency

    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {6, 7};                          // adjacent AND one ahead
    p2.stats = {4, 3, 2, 9};                       // Longbeard, AG2
    p2.movementRemaining = 4;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    bool offered = false;
    for (auto& m : macros) {
        if (m.type == MacroType::PASS_ACTION && m.targetId == 2) offered = true;
    }
    EXPECT_FALSE(offered)
        << "being one square ahead does not make a Longbeard a better pair of hands";
}

TEST(MacroActions, TheSamePairIsStillRefusedOnceItIsAThrow) {
    // Guards the other half: only the adjacent case was repriced. Step the very
    // same two players apart and it is a real throw again, and a throw off AG2
    // stays the turnover-in-waiting the range check was written to refuse.
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {5, 7};
    state.getPlayer(1).stats = {4, 3, 2, 9};
    state.ball = BallState::carried({5, 7}, 1);
    state.homeTeam.passUsedThisTurn = false;
    state.homeTeam.turnNumber = 1;

    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {12, 7};                         // seven squares out
    p2.stats = {6, 3, 3, 8};
    p2.movementRemaining = 6;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    bool toTheDistantOne = false;
    for (auto& m : macros) {
        if (m.type == MacroType::PASS_ACTION && m.targetId == 2) toTheDistantOne = true;
    }
    EXPECT_FALSE(toTheDistantOne)
        << "out of hand-off range the throw roll is real and AG2 still fails it";
}

TEST(MacroActions, ASlayerIsOfferedTheBlockDauntlessWouldEqualise) {
    // ST3 with Dauntless beside a ST4 Black Orc. Priced raw this is uphill, the
    // dice count comes out negative and the offer never reaches the search --
    // for a block that resolves at equal strength on a 2+, i.e. 83% of the time.
    GameState state = makeMinimalState();
    Player& slayer = state.getPlayer(1);
    slayer.position = {10, 7};
    slayer.stats = {5, 3, 2, 8};                   // Troll Slayer, ST3
    slayer.skills.add(SkillName::Block);
    slayer.skills.add(SkillName::Dauntless);

    Player& orc = state.getPlayer(12);
    orc.position = {11, 7};
    orc.stats = {4, 4, 2, 9};                      // Black Orc, ST4
    orc.state = PlayerState::STANDING;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros, /*dauntlessInOffer=*/true);

    bool offered = false;
    for (auto& m : macros) {
        if (m.type == MacroType::BLOCK && m.playerId == 1 && m.targetId == 12) offered = true;
    }
    EXPECT_TRUE(offered) << "Dauntless equalises ST3 onto ST4 before assists";
}

TEST(MacroActions, WithoutDauntlessTheSameUphillBlockStaysOut) {
    // Guard on the other side: the offer must still refuse a genuinely uphill
    // block. Same two players, minus the skill.
    GameState state = makeMinimalState();
    Player& blocker = state.getPlayer(1);
    blocker.position = {10, 7};
    blocker.stats = {5, 3, 2, 8};
    blocker.skills.add(SkillName::Block);

    Player& orc = state.getPlayer(12);
    orc.position = {11, 7};
    orc.stats = {4, 4, 2, 9};
    orc.state = PlayerState::STANDING;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros, /*dauntlessInOffer=*/true);

    bool offered = false;
    for (auto& m : macros) {
        if (m.type == MacroType::BLOCK && m.playerId == 1 && m.targetId == 12) offered = true;
    }
    EXPECT_FALSE(offered) << "ST3 into ST4 with no way to equalise is the defender's block";
}

TEST(MacroActions, BranchingFactorReasonable) {
    // Full game state should produce ~10-25 macros, not ~200
    GameState state;
    setupHalf(state, getHumanRoster(), getOrcRoster());
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;
    state.ball = BallState::onGround({13, 7});

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // Should be far fewer than ~200 low-level actions
    EXPECT_GT(macros.size(), 1u);
    EXPECT_LT(macros.size(), 50u);

    // Compare against low-level actions
    std::vector<Action> actions;
    getAvailableActions(state, actions);

    // Macros should be significantly fewer
    EXPECT_LT(macros.size(), actions.size());
}

// =============================================================
// Macro Expansion Tests
// =============================================================

TEST(MacroExpansion, EndTurnProducesOneAction) {
    GameState state = makeMinimalState();
    DiceRoller dice(42);

    Macro macro{MacroType::END_TURN, -1, -1, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_EQ(result.actions.size(), 1u);
    EXPECT_EQ(result.actions[0].type, ActionType::END_TURN);
    EXPECT_FALSE(result.turnover);
}

TEST(MacroExpansion, ScoreProducesMoveActions) {
    GameState state = makeScoringState();
    DiceRoller dice(42);

    Macro macro{MacroType::SCORE, 1, -1, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_GE(result.actions.size(), 1u);
    for (auto& a : result.actions) {
        EXPECT_EQ(a.type, ActionType::MOVE);
        EXPECT_EQ(a.playerId, 1);
    }
}

TEST(MacroExpansion, AdvanceProducesMoveActions) {
    GameState state = makeAdvanceState();
    DiceRoller dice(42);

    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_GE(result.actions.size(), 1u);
    for (auto& a : result.actions) {
        EXPECT_EQ(a.type, ActionType::MOVE);
        EXPECT_EQ(a.playerId, 1);
    }
}

// Carrier at x=5 with MA6 on turn 6: 20 squares from the endzone with 3 turns
// left wants 7 steps, but the stall throttle caps it at half the remaining
// movement (3). The throttle keeps movement in reserve so teammates can cage
// the carrier next turn -- which is only worth anything if the carrier is
// still standing there next turn.
GameState makeThrottledCarrierState() {
    GameState state = makeAdvanceState();
    state.homeTeam.turnNumber = 6;
    return state;
}

TEST(MacroExpansion, AdvanceThrottlesCarrierWhenNoBlitzThreat) {
    GameState state = makeThrottledCarrierState();
    DiceRoller dice(42);

    // Nearest opponent is at {20,7}: 15 squares away, far out of blitz range.
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_EQ(result.actions.size(), 3u);
    EXPECT_EQ(state.getPlayer(1).position.x, 8);
    EXPECT_EQ(state.getPlayer(1).movementRemaining, 3);
}

// Blocker on the sideline, blitzer pushing from one square in: every push
// square is off-pitch, so any push/POW result crowd-surfs the blocker and
// leaves its position at the {-1,-1} sentinel. Pins the surf outcome: no
// follow-up MOVE may chase the sentinel (today doubly prevented -- the
// blitzer's hasActed plus the loop's isOnPitch guard; this test can't tell
// the two apart, so it is a tripwire for the pair, not proof of the guard
// alone) and the carrier's Step-2 scoring run must still happen.
TEST(MacroExpansion, BlitzAndScoreStopsFollowUpWhenBlockerSurfedOffPitch) {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(1);
    carrier.id = 1;
    carrier.teamSide = TeamSide::HOME;
    carrier.state = PlayerState::STANDING;
    carrier.position = {21, 7};
    carrier.stats = {6, 3, 3, 8};
    carrier.movementRemaining = 6;

    Player& blitzer = state.getPlayer(2);
    blitzer.id = 2;
    blitzer.teamSide = TeamSide::HOME;
    blitzer.state = PlayerState::STANDING;
    blitzer.position = {20, 1};
    blitzer.stats = {6, 6, 3, 8};
    blitzer.movementRemaining = 6;

    Player& blocker = state.getPlayer(12);
    blocker.id = 12;
    blocker.teamSide = TeamSide::AWAY;
    blocker.state = PlayerState::STANDING;
    blocker.position = {20, 0};
    blocker.stats = {6, 1, 3, 7};
    blocker.movementRemaining = 6;

    state.ball = BallState::carried({21, 7}, 1);

    DiceRoller dice(42);
    Macro macro{MacroType::BLITZ_AND_SCORE, 1, 12, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    // Precondition, not the assertion under test: ST6 vs ST1 is a 3-die
    // attacker-chooses block and all three push squares are off-pitch, so the
    // blocker must end up surfed. If a dice-seed change ever breaks this,
    // re-pick the seed rather than weakening the assertions below.
    ASSERT_FALSE(state.getPlayer(12).isOnPitch());

    // No follow-up MOVE may chase the {-1,-1} sentinel.
    for (auto& a : result.actions) {
        if (a.type == ActionType::MOVE && a.playerId == 2) {
            ADD_FAILURE() << "blitzer chased the off-pitch sentinel to ("
                          << int(a.target.x) << "," << int(a.target.y) << ")";
        }
    }

    // break, not return: the carrier's Step-2 scoring run must still happen.
    int carrierMoves = 0;
    for (auto& a : result.actions) {
        if (a.type == ActionType::MOVE && a.playerId == 1) carrierMoves++;
    }
    EXPECT_GT(carrierMoves, 0);
}

// Item 14: expandBlitz historically picked the blitzer with the most dice
// and shortest raw distance, with zero regard for the mover's agility/Dodge
// or how many enemy tackle zones the approach crosses -- root-caused item
// 10's S2 test state's 82% BLITZ turnover rate (a low-agility, no-Dodge
// player sent through a crowded midfield purely because it had good block
// dice). This fixture reproduces that shape: blitzer 1 has better dice and
// is "closer" by raw distance, but must dodge through 3 tackle zones with
// AG2/no-Dodge to get there; blitzer 2 is already adjacent with worse dice
// but zero approach risk. The old diceCount*10-dist formula picks blitzer 1
// (20-6=14 beats 10-1=9); the fixed fail-probability estimate must pick
// blitzer 2 instead (~96% combined fail vs ~33%).
TEST(MacroExpansion, BlitzPrefersSaferBlitzerOverRiskyApproach) {
    // P219 (agilní blitz jen při šanci srazit × odskočit ≥ 0,5) by tu blitz nenabídl — test hlídá jiné pravidlo
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.weather = Weather::NICE;

    // Risky blitzer: good dice (ST5 + Block vs ST3 -> 2 dice, attacker
    // chooses, ~2.8% block-fail), but AG2/no-Dodge and 6 squares from the
    // target -- straight-line path crosses 3 enemy tackle zones.
    Player& risky = state.getPlayer(1);
    risky.id = 1;
    risky.teamSide = TeamSide::HOME;
    risky.state = PlayerState::STANDING;
    risky.position = {12, 7};
    risky.stats = {6, 5, 2, 8};
    risky.movementRemaining = 6;
    risky.skills.add(SkillName::Block);

    // Safe blitzer: already adjacent to the target (zero approach risk),
    // but even dice (ST3 vs ST3 -> 1 die, attacker chooses, ~33% block-fail)
    // and no Block skill.
    Player& safe = state.getPlayer(2);
    safe.id = 2;
    safe.teamSide = TeamSide::HOME;
    safe.state = PlayerState::STANDING;
    safe.position = {19, 7};
    safe.stats = {6, 3, 3, 8};
    safe.movementRemaining = 6;

    Player& target = state.getPlayer(12);
    target.id = 12;
    target.teamSide = TeamSide::AWAY;
    target.state = PlayerState::STANDING;
    target.position = {18, 7};
    target.stats = {6, 3, 3, 8};
    target.movementRemaining = 6;

    // Tackle-zone wall across the risky blitzer's approach. Since the item7
    // review unified estimateApproachFailChance with the executor's
    // TZ-scored walk (pickApproachStep), a single row of guards no longer
    // makes the approach risky -- the walk (correctly) routes around it.
    // Guards on BOTH flanking rows (y=6 and y=8) leave no dodge-free route,
    // preserving this fixture's original intent: an AG2/no-Dodge blitzer
    // that must dodge repeatedly to arrive. All guards sit >=2 squares from
    // both blitzers and the target so they don't perturb block-dice assists,
    // only the approach.
    int guardIds[] = {13, 14, 15, 16, 17, 18};
    int guardXs[] = {14, 15, 16, 14, 15, 16};
    int guardYs[] = {6, 6, 6, 8, 8, 8};
    for (int i = 0; i < 6; ++i) {
        Player& g = state.getPlayer(guardIds[i]);
        g.id = guardIds[i];
        g.teamSide = TeamSide::AWAY;
        g.state = PlayerState::STANDING;
        g.position = {static_cast<int8_t>(guardXs[i]),
                      static_cast<int8_t>(guardYs[i])};
        g.stats = {6, 3, 3, 8};
        g.movementRemaining = 6;
    }

    state.ball = BallState::onGround({5, 7});

    DiceRoller dice(42);
    Macro macro{MacroType::BLITZ, -1, 12, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    ASSERT_FALSE(result.actions.empty());
    EXPECT_EQ(result.actions[0].type, ActionType::BLITZ);
    EXPECT_EQ(result.actions[0].playerId, 2)
        << "expandBlitz picked the risky no-Dodge blitzer despite a safe "
           "already-adjacent alternative";
}

TEST(MacroExpansion, AdvanceSprintsWhenCarrierIsBlitzable) {
    GameState state = makeThrottledCarrierState();
    DiceRoller dice(42);

    // Standing opponent 5 squares from the carrier, inside its MA6 blitz
    // range, but off the carrier's movement lane (y=7) so it neither blocks
    // the path nor puts the carrier in a tacklezone.
    Player& threat = state.getPlayer(13);
    threat.id = 13;
    threat.teamSide = TeamSide::AWAY;
    threat.state = PlayerState::STANDING;
    threat.position = {6, 12};
    threat.stats = {6, 3, 3, 8};
    threat.movementRemaining = 6;

    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    // Reserving movement buys nothing once the carrier can already be blitzed,
    // so it spends the full budget instead of the throttled 3 steps.
    EXPECT_EQ(result.actions.size(), 6u);
    EXPECT_EQ(state.getPlayer(1).position.x, 11);
    EXPECT_EQ(state.getPlayer(1).movementRemaining, 0);
}

TEST(MacroExpansion, BlockProducesBlockAction) {
    GameState state = makeMinimalState();
    state.getPlayer(1).stats.strength = 4;
    state.getPlayer(1).position = {10, 7};
    state.getPlayer(12).stats.strength = 3;
    state.getPlayer(12).position = {11, 7};

    DiceRoller dice(42);
    Macro macro{MacroType::BLOCK, 1, 12, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_EQ(result.actions.size(), 1u);
    EXPECT_EQ(result.actions[0].type, ActionType::BLOCK);
    EXPECT_EQ(result.actions[0].playerId, 1);
    EXPECT_EQ(result.actions[0].targetId, 12);
}

TEST(MacroExpansion, PickupMoveTowardBall) {
    GameState state = makeMinimalState();
    state.ball = BallState::onGround({12, 7});

    DiceRoller dice(42);
    Macro macro{MacroType::PICKUP, 1, -1, {12, 7}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_GE(result.actions.size(), 1u);
    // All actions should be MOVE for player 1
    for (auto& a : result.actions) {
        EXPECT_EQ(a.type, ActionType::MOVE);
        EXPECT_EQ(a.playerId, 1);
    }
}

// Regression for the REPOSITION step cap (research_fable_20260709 section
// 3b, same bug class as the PICKUP step cap fix 2899cd5): candidate
// generation hands out REPOSITION targets with no reach check, so the
// expansion must walk the player's real movement budget, not a fixed 4.
// NEGATIVE CONTROL: pre-patch expandReposition hard-caps the walk at 4
// steps, so this MA8 player stops at x=14 and the last three EXPECTs
// below fail (actions.size()==4, position=={14,7}).
TEST(MacroExpansion, RepositionWalksFullMovementBudget) {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.position = {10, 7};
    p1.stats = {8, 3, 3, 8};
    p1.movementRemaining = 8;
    // Ball held by the far-away opponent so no PICKUP/loose-ball logic runs.
    state.getPlayer(12).position = {22, 11};
    state.ball = BallState::carried({22, 11}, 12);

    DiceRoller dice(42);
    // Screen spot 7 squares away across an open lane (no TZ, no GFI needed).
    Macro macro{MacroType::REPOSITION, 1, -1, {17, 7}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(result.actions.size(), 7u);
    EXPECT_EQ(state.getPlayer(1).position.x, 17);
    EXPECT_EQ(state.getPlayer(1).position.y, 7);
}

TEST(MacroExpansion, FoulProducesFoulAction) {
    GameState state = makeMinimalState();
    state.getPlayer(12).state = PlayerState::PRONE;
    state.getPlayer(12).position = {11, 7};
    state.homeTeam.foulUsedThisTurn = false;

    DiceRoller dice(42);
    Macro macro{MacroType::FOUL, 1, 12, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    EXPECT_EQ(result.actions.size(), 1u);
    EXPECT_EQ(result.actions[0].type, ActionType::FOUL);
}

// =============================================================
// Macro Feature Extraction Tests
// =============================================================

TEST(MacroFeatures, EndTurnOneHot) {
    GameState state = makeMinimalState();
    float feats[NUM_ACTION_FEATURES];
    Macro macro{MacroType::END_TURN, -1, -1, {-1, -1}};
    extractMacroFeatures(state, macro, feats);

    EXPECT_FLOAT_EQ(feats[9], 1.0f);  // END_TURN = index 9
    EXPECT_FLOAT_EQ(feats[0], 0.0f);  // SCORE = index 0
}

TEST(MacroFeatures, ScoreOneHotAndScoringPotential) {
    GameState state = makeScoringState();
    float feats[NUM_ACTION_FEATURES];
    Macro macro{MacroType::SCORE, 1, -1, {-1, -1}};
    extractMacroFeatures(state, macro, feats);

    EXPECT_FLOAT_EQ(feats[0], 1.0f);   // SCORE = index 0
    EXPECT_FLOAT_EQ(feats[10], 1.0f);  // scoring_potential = 1 for SCORE
    EXPECT_FLOAT_EQ(feats[14], 1.0f);  // positional_gain = 1 for SCORE
}

TEST(MacroFeatures, BlockDiceQuality) {
    GameState state = makeMinimalState();
    state.getPlayer(1).stats.strength = 4;
    state.getPlayer(1).position = {10, 7};
    state.getPlayer(12).stats.strength = 3;
    state.getPlayer(12).position = {11, 7};

    float feats[NUM_ACTION_FEATURES];
    Macro macro{MacroType::BLOCK, 1, 12, {-1, -1}};
    extractMacroFeatures(state, macro, feats);

    EXPECT_FLOAT_EQ(feats[4], 1.0f);  // BLOCK = index 4
    EXPECT_NEAR(feats[11], 2.0f / 3.0f, 0.01f);  // 2 dice / 3
}

TEST(MacroFeatures, RiskLevel) {
    GameState state = makeMinimalState();
    float feats[NUM_ACTION_FEATURES];

    // END_TURN: no risk
    Macro endTurn{MacroType::END_TURN, -1, -1, {-1, -1}};
    extractMacroFeatures(state, endTurn, feats);
    EXPECT_FLOAT_EQ(feats[13], 0.0f);

    // BLOCK: low risk
    Macro block{MacroType::BLOCK, 1, 12, {-1, -1}};
    extractMacroFeatures(state, block, feats);
    EXPECT_GT(feats[13], 0.0f);
    EXPECT_LT(feats[13], 0.3f);
}

TEST(MacroFeatures, PlayerStrength) {
    GameState state = makeMinimalState();
    state.getPlayer(1).stats.strength = 4;

    float feats[NUM_ACTION_FEATURES];
    Macro macro{MacroType::REPOSITION, 1, -1, {15, 7}};
    extractMacroFeatures(state, macro, feats);

    EXPECT_NEAR(feats[12], 4.0f / 7.0f, 0.01f);
}

TEST(MacroFeatures, AllOneHotExclusive) {
    GameState state = makeMinimalState();
    float feats[NUM_ACTION_FEATURES];

    for (int i = 0; i < static_cast<int>(MacroType::MACRO_COUNT); ++i) {
        MacroType type = static_cast<MacroType>(i);
        Macro macro{type, 1, -1, {-1, -1}};
        extractMacroFeatures(state, macro, feats);

        // Exactly one of feats[0..9] should be 1.0
        int oneHotCount = 0;
        for (int j = 0; j < 10; ++j) {
            if (feats[j] > 0.5f) oneHotCount++;
        }
        EXPECT_EQ(oneHotCount, 1) << "MacroType " << i << " has non-exclusive one-hot";
    }
}

TEST(MacroFeatures, FeatureCountMatchesActionFeatures) {
    // Verify macro features output size matches NUM_ACTION_FEATURES.
    // This ensures policy network compatibility. NUM_ACTION_FEATURES was
    // deliberately expanded 15->23 (2026-06-19 Phase 1, see
    // project_neural_policy_rootcause memory) to fix ~50% best-action
    // collisions from the original coarse featurization -- this assertion
    // was stale from before that change.
    GameState state = makeMinimalState();
    float feats[NUM_ACTION_FEATURES];
    Macro macro{MacroType::END_TURN, -1, -1, {-1, -1}};
    extractMacroFeatures(state, macro, feats);

    // If we got here without segfault, the size is correct
    EXPECT_EQ(NUM_ACTION_FEATURES, 23);
}

// =============================================================
// Vrstva 4: Defensive Strategy Tests
// =============================================================

// Helper: create a defensive state (opponent has ball)
GameState makeDefensiveState() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 3;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;

    // Home player 1 (free, fast)
    Player& p1 = state.getPlayer(1);
    p1.id = 1;
    p1.teamSide = TeamSide::HOME;
    p1.state = PlayerState::STANDING;
    p1.position = {5, 7};
    p1.stats = {7, 3, 3, 8};
    p1.movementRemaining = 7;
    p1.hasMoved = false;
    p1.hasActed = false;

    // Home player 2 (free)
    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {6, 4};
    p2.stats = {6, 3, 3, 8};
    p2.movementRemaining = 6;
    p2.hasMoved = false;
    p2.hasActed = false;

    // Home player 3 (free)
    Player& p3 = state.getPlayer(3);
    p3.id = 3;
    p3.teamSide = TeamSide::HOME;
    p3.state = PlayerState::STANDING;
    p3.position = {4, 10};
    p3.stats = {6, 3, 3, 8};
    p3.movementRemaining = 6;
    p3.hasMoved = false;
    p3.hasActed = false;

    // Away player 12 — ball carrier at x=15
    Player& p12 = state.getPlayer(12);
    p12.id = 12;
    p12.teamSide = TeamSide::AWAY;
    p12.state = PlayerState::STANDING;
    p12.position = {15, 7};
    p12.stats = {6, 3, 3, 8};
    p12.movementRemaining = 6;

    // Ball held by away player 12
    state.ball = BallState::carried({15, 7}, 12);

    return state;
}

TEST(MacroActions, BlitzDefensePrioritizesCarrier) {
    GameState state = makeDefensiveState();
    state.homeTeam.blitzUsedThisTurn = false;

    // Add another away player
    Player& p13 = state.getPlayer(13);
    p13.id = 13;
    p13.teamSide = TeamSide::AWAY;
    p13.state = PlayerState::STANDING;
    // P196 (15.10.2026): dřív na cíl nikdo nedosáhl (blitz, který se rozbalí do prázdna) — test
    // prošel na makru, které nejde provést. Geometrie posunuta tak, aby blitz šel.
    p13.position = {9, 10};
    p13.stats = {6, 3, 3, 8};
    state.getPlayer(12).position = {11, 7};
    state.ball = BallState::carried({11, 7}, 12);

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // First BLITZ macro should target the ball carrier (player 12)
    ASSERT_TRUE(hasMacroType(macros, MacroType::BLITZ));
    for (auto& m : macros) {
        if (m.type == MacroType::BLITZ) {
            EXPECT_EQ(m.targetId, 12) << "First BLITZ should target ball carrier";
            break;
        }
    }
}

TEST(MacroActions, BlitzDefenseMultipleTargets) {
    // P245 bod 3 (blitz na nosiče jen se šancí ≥ 1/2) a P249 (B4: k nosiči nikdo nesousedí ⇒ blitz jen na něj) hlídají
    // vlastní testy; tady jde o počet nabízených cílů.
    struct GateOff { GateOff() { setExtraFeaturesOff(kP245CarrierBlitzGate | kP249CarrierBlitzFirst); } ~GateOff() { setExtraFeaturesOff(0); } } gateOff;
    GameState state = makeDefensiveState();
    state.homeTeam.blitzUsedThisTurn = false;

    // Add second away player
    Player& p13 = state.getPlayer(13);
    p13.id = 13;
    p13.teamSide = TeamSide::AWAY;
    p13.state = PlayerState::STANDING;
    p13.stats = {6, 3, 3, 8};
    // P196 (15.10.2026): dřív na cíl nikdo nedosáhl (blitz, který se rozbalí do prázdna) — test
    // prošel na makru, které nejde provést. Geometrie posunuta tak, aby blitz šel.
    p13.position = {10, 4};
    state.getPlayer(12).position = {11, 7};
    state.ball = BallState::carried({11, 7}, 12);

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // On defense with multiple targets, should have 2 BLITZ macros
    int blitzCount = countMacroType(macros, MacroType::BLITZ);
    EXPECT_EQ(blitzCount, 2);
}

TEST(MacroActions, BlitzOffenseSingleTarget) {
    // P219 (agilní blitz jen při šanci srazit × odskočit ≥ 0,5) by tu blitz nenabídl — test hlídá jiné pravidlo
    GameState state = makeMinimalState();
    // Offense: we have the ball
    state.ball = BallState::carried({10, 7}, 1);
    state.homeTeam.blitzUsedThisTurn = false;

    // Add second away player
    Player& p13 = state.getPlayer(13);
    p13.id = 13;
    p13.teamSide = TeamSide::AWAY;
    p13.state = PlayerState::STANDING;
    p13.stats = {6, 3, 3, 8};
    // P196 (15.10.2026): dřív na cíl nikdo nedosáhl (blitz, který se rozbalí do prázdna) — test
    // prošel na makru, které nejde provést. Nosič neblitzuje (P154) ⇒ přidán blitzující hráč 2 a cíle posunuty tak, aby blitz šel.
    p13.position = {15, 5};
    state.getPlayer(12).position = {15, 8};
    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {12, 5};   // ne roh klece (P169: blitz bez jména roh nevezme)
    p2.stats = {6, 3, 3, 8};
    p2.movementRemaining = 6;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // On offense: only 1 BLITZ macro (best target)
    int blitzCount = countMacroType(macros, MacroType::BLITZ);
    EXPECT_EQ(blitzCount, 1);
}

TEST(MacroActions, RepositionDefenseMarksCarrier) {
    GameState state = makeDefensiveState();

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // One REPOSITION macro should target near the carrier position (marker)
    bool hasMarkerRepo = false;
    for (auto& m : macros) {
        if (m.type == MacroType::REPOSITION) {
            if (m.targetPos.distanceTo(state.getPlayer(12).position) <= 1) {
                hasMarkerRepo = true;
            }
        }
    }
    EXPECT_TRUE(hasMarkerRepo) << "Should have a REPOSITION targeting carrier (marker)";
}

TEST(MacroActions, RepositionDefenseSafetyPlayer) {
    GameState state = makeDefensiveState();

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // P242b (uživatel 3.11.2026): pojistka stojí tak hluboko, kam nejdál doběhne soupeř (i s přihrávkou),
    //   ne pevně u zóny (dřív se tu chtělo x ≤ 2 = staré zadání).
    const int depth = safetyDepthX(state, TeamSide::HOME);
    bool hasSafety = false;
    for (auto& m : macros) {
        if (m.type == MacroType::REPOSITION && m.targetPos.x == depth) {
            hasSafety = true;
        }
    }
    EXPECT_TRUE(hasSafety) << "Should have a safety REPOSITION at the opponents' deepest reach x=" << depth;
}

TEST(MacroActions, RepositionDefenseEndzoneGuard) {
    GameState state = makeDefensiveState();

    // Add opponent with scoring threat (near our endzone, fast, uncontested)
    Player& p13 = state.getPlayer(13);
    p13.id = 13;
    p13.teamSide = TeamSide::AWAY;
    p13.state = PlayerState::STANDING;
    p13.position = {4, 3};  // near home endzone (x=0)
    p13.stats = {7, 3, 3, 8};  // MA 7, can score (dist=4, MA+2=9)
    p13.movementRemaining = 7;

    // Add more home players for endzone guard assignment
    Player& p4 = state.getPlayer(4);
    p4.id = 4;
    p4.teamSide = TeamSide::HOME;
    p4.state = PlayerState::STANDING;
    p4.position = {3, 12};
    p4.stats = {6, 3, 3, 8};
    p4.movementRemaining = 6;
    p4.hasMoved = false;
    p4.hasActed = false;

    Player& p5 = state.getPlayer(5);
    p5.id = 5;
    p5.teamSide = TeamSide::HOME;
    p5.state = PlayerState::STANDING;
    p5.position = {2, 2};
    p5.stats = {6, 3, 3, 8};
    p5.movementRemaining = 6;
    p5.hasMoved = false;
    p5.hasActed = false;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // Should have endzone guard REPOSITION(s) targeting x=4 area (4 sq from EZ)
    bool hasGuard = false;
    for (auto& m : macros) {
        if (m.type == MacroType::REPOSITION && m.targetPos.x >= 3 && m.targetPos.x <= 5 &&
            (m.targetPos.y == 5 || m.targetPos.y == 9)) {
            hasGuard = true;
        }
    }
    EXPECT_TRUE(hasGuard) << "Should have endzone guard REPOSITION";
}

TEST(MacroExpansion, BlitzSelectsBestBlitzer) {
    GameState state = makeMinimalState();
    // Two home players that can blitz the target
    state.getPlayer(1).position = {10, 7};
    state.getPlayer(1).stats.strength = 3;
    state.getPlayer(1).movementRemaining = 6;

    Player& p2 = state.getPlayer(2);
    p2.id = 2;
    p2.teamSide = TeamSide::HOME;
    p2.state = PlayerState::STANDING;
    p2.position = {12, 7};  // closer to target
    p2.stats = {6, 4, 3, 8}; // ST4 = better dice
    p2.movementRemaining = 6;
    p2.hasMoved = false;
    p2.hasActed = false;

    state.getPlayer(12).position = {14, 7};
    state.getPlayer(12).stats.strength = 3;
    state.homeTeam.blitzUsedThisTurn = false;
    state.ball = BallState::onGround({20, 7});

    DiceRoller dice(42);
    Macro macro{MacroType::BLITZ, -1, 12, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    ASSERT_GE(result.actions.size(), 1u);
    EXPECT_EQ(result.actions[0].type, ActionType::BLITZ);
    // Should select player 2 (ST4 = 2-dice, closer)
    EXPECT_EQ(result.actions[0].playerId, 2);
}

TEST(MacroActions, DefensiveScreenEvenSpread) {
    GameState state = makeDefensiveState();

    // Add many free home players (no adjacent enemies)
    for (int i = 4; i <= 8; ++i) {
        Player& p = state.getPlayer(i);
        p.id = i;
        p.teamSide = TeamSide::HOME;
        p.state = PlayerState::STANDING;
        p.position = {static_cast<int8_t>(2 + i), static_cast<int8_t>(2)};
        p.stats = {5, 3, 3, 8};  // slow (MA5, won't get safety)
        p.movementRemaining = 5;
        p.hasMoved = false;
        p.hasActed = false;
    }

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // Collect screen REPOSITION Y targets (exclude safety and marker)
    std::set<int> screenYs;
    for (auto& m : macros) {
        if (m.type != MacroType::REPOSITION) continue;
        // Exclude safety (near endzone) and marker (near carrier)
        if (m.targetPos.x <= 2) continue;  // safety
        if (m.targetPos.distanceTo(state.getPlayer(12).position) <= 1) continue;  // marker
        screenYs.insert(m.targetPos.y);
    }

    // Screen should have diverse Y values (not all the same)
    EXPECT_GE(screenYs.size(), 3u) << "Screen should spread across Y values";
}

// =============================================================
// Dodge-around Scoring Tests
// =============================================================

TEST(MacroActions, ScoreAvoidsEnemyTZ) {
    // Carrier at y=7, enemies blocking y=7 path to endzone
    // expandScore should route around (y=5 or y=9)
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.position = {22, 7};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({22, 7}, 1);

    // Enemies blocking direct path at y=7
    Player& e1 = state.getPlayer(12);
    e1.position = {23, 7};
    e1.state = PlayerState::STANDING;

    Player& e2 = state.getPlayer(13);
    e2.id = 13;
    e2.teamSide = TeamSide::AWAY;
    e2.state = PlayerState::STANDING;
    e2.position = {24, 7};
    e2.stats = {6, 3, 3, 8};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    ASSERT_TRUE(hasMacroType(macros, MacroType::SCORE));

    // Expand and verify carrier moves toward endzone (should route around)
    Macro scoreMacro;
    for (auto& m : macros) {
        if (m.type == MacroType::SCORE) { scoreMacro = m; break; }
    }

    FixedDiceRoller dice({6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6});
    GameState sim = state;
    auto result = greedyExpandMacro(sim, scoreMacro, dice);

    // Should have moved (not empty expansion)
    EXPECT_FALSE(result.actions.empty());
}

// ⭐⭐⭐ KLEC/K3 (10.09.2026): PŘI STEJNÉM POSTUPU VYHRÁVÁ POLE S ČISTŠÍMI ROHY.
//   `P9`: pole, ze kterého vyjde plná čistá klec, existuje v 95,6 % kol --
//   plníme 2,7 %. `K2` změřilo, že o cíli rozhoduje PŘÍMKOVÁ větev v 65,7 %
//   volání, takže kritérium muselo přijít tam, ne do 2D zálohy (21,3 %).
// ⛔ ROZSAH: postup se nesmí ani zkrátit, ani PRODLOUŽIT. První verze téhle
//   změny adoptovala sken při `bestProg >= steps` a nosič skončil o TŘI POLE
//   dál (x=15 místo 12 v testu nad tímhle) -- to je jiná změna, vedená jako
//   `K3b`. Tady se mění jen VOLBA mezi stejně daleko vedoucími poli.
// ⭐⭐⭐ KLEC/K4 (10.09.2026): ROH KLECE SE NENABIZI MIMO DOSAH.
//   `standableNextTo` skorovala `-tz * 100 - distanceTo(from)`, tedy tacklezona
//   prevazila vzdalenost STOKRAT ⇒ vybral se roh o osm poli dal, jen aby se
//   usetrila jedna zona. Je to ZRCADLO vady, kterou uz M14b opravovalo
//   v `pickApproachStep` ("vzdalenost prevazi STOKRAT"), jen obracene.
// ⇒ ZMERENO na 4 parech: vetev 6 (rohy nasi klece) vydala **31 000** cilu
//   a **58,1 %** z nich bylo mimo dosah v tomhle kole ⇒ nejvic cilu ze vsech
//   vetvi a pres polovinu nedosazitelnych (taz trida jako `T5.35a`/`B5`).
// ⛔ ROZSAH: filtr dostala JEN tahle vetev. Markovani (50,0 % mimo dosah),
//   safety (69,6 %) a endzone guard (76,9 %) maji tyz problem, ale u nich muze
//   byt vicekolovy pochod zamer -- vedeno jako `K4b`. Roh klece ma smysl jen
//   kdyz stoji NA KONCI TOHOHLE tahu, proto tady je filtr spravne.
// ⭐⭐⭐ KLEC/K4c (10.09.2026): OZNACENY ROH SE NENABIZI VUBEC.
//   Doktrina (`cage_advance.cpp:29-33`, cituje pravidlo "none of the five may
//   end the turn in a tackle zone"): roh v souperove tacklezone klec NEKRYJE,
//   protoze ho souper vyblokuje a klec se otevre.
// ⇒ ZMERENO, proc to bylo potreba: po `K4` (dosah jako filtr) stoupl podil
//   cilu "volne v TZ" u vetve 6 ze 7,4 % na 17,0 % (2 640 z 15 517) -- z mensi,
//   blizke mnoziny kandidatu castěji nezbyde cisty roh. Bez K4c by `K4`
//   vymenilo "nedosazitelne ciste rohy" za "dosazitelne SPINAVE".
// ⚠️ Plati JEN pro roh klece. Znackovac v souperove zone stat MUSI.
TEST(MacroActions, DirtyCageCornerIsNotOfferedAtAll) {
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.position = {10, 7};
    state.ball = BallState::carried({10, 7}, 1);
    Player& escort = state.getPlayer(3);
    escort.id = 3; escort.teamSide = TeamSide::HOME;
    // ⚠️ MUSI byt DAL nez 3 pole od nosice, jinak se chytne vetev 5
    //   ("uz je blizko -- jdi na pole pred nosice") a test by nemeril rohy
    //   vubec. Prvni verze mela {8,7} = vzdalenost 2 a POZITIVNI KONTROLA to
    //   odhalila: test prosel i bez K4c, protoze zadny roh se nenabizel.
    escort.state = PlayerState::STANDING; escort.position = {5, 7};
    escort.stats = {6, 3, 3, 8}; escort.movementRemaining = 6;
    escort.hasMoved = false; escort.hasActed = false;
    // Souper tak, aby VSECHNY ctyri diagonaly nosice lezely v jeho tacklezone,
    // ale sam na nich nestal: dva soupeři nad a pod nosicem ob jedno pole.
    state.getPlayer(12).position = {10, 5};
    Player& e2 = state.getPlayer(13);
    e2.id = 13; e2.teamSide = TeamSide::AWAY; e2.state = PlayerState::STANDING;
    e2.position = {10, 9}; e2.stats = {6, 3, 3, 8};

    // --- POJISTKY NA FIXTURU ---
    ASSERT_GT(escort.position.distanceTo(carrier.position), 3)
        << "doprovod je do 3 poli od nosice => vetev 5, ne rohy klece";
    for (Position d : {Position{9,6}, Position{11,6}, Position{9,8}, Position{11,8}}) {
        ASSERT_EQ(state.getPlayerAtPosition(d), nullptr)
            << "roh " << int(d.x) << "," << int(d.y) << " je obsazeny -- vyradilo by ho neco jineho";
        ASSERT_GT(countTacklezones(state, d, TeamSide::HOME), 0)
            << "roh " << int(d.x) << "," << int(d.y) << " NENI v TZ -- test by nemeril K4c";
        ASSERT_LE(escort.position.distanceTo(d), static_cast<int>(escort.movementRemaining))
            << "roh je mimo dosah -- vyradil by ho uz K4, ne K4c";
    }

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    for (const Macro& m : macros) {
        if (m.type != MacroType::REPOSITION || m.playerId != escort.id) continue;
        const bool isCorner = (m.targetPos.x != carrier.position.x &&
                               m.targetPos.y != carrier.position.y &&
                               m.targetPos.distanceTo(carrier.position) == 1);
        if (!isCorner) continue;
        EXPECT_EQ(countTacklezones(state, m.targetPos, TeamSide::HOME), 0)
            << "nabidnut roh " << int(m.targetPos.x) << "," << int(m.targetPos.y)
            << " v souperove tacklezone -- oznaceny roh klec nekryje";
    }
}

TEST(MacroActions, CageCornerIsNotOfferedBeyondTheMoversReach) {
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.position = {10, 7};
    state.ball = BallState::carried({10, 7}, 1);
    // Doprovod: MA na dva kroky, takze na rohy nosice nedosahne.
    Player& escort = state.getPlayer(3);
    escort.id = 3; escort.teamSide = TeamSide::HOME;
    escort.state = PlayerState::STANDING; escort.position = {4, 7};
    escort.stats = {6, 3, 3, 8}; escort.movementRemaining = 2;
    escort.hasMoved = false; escort.hasActed = false;
    state.getPlayer(12).position = {2, 13};   // souper daleko, nic nespini

    // --- POJISTKY NA FIXTURU ---
    ASSERT_GT(escort.position.distanceTo(Position(9, 6)), escort.movementRemaining)
        << "doprovod na roh DOSAHNE -- test by nemeril filtr";
    ASSERT_EQ(countTacklezones(state, {9, 6}, TeamSide::HOME), 0)
        << "roh je v TZ, takze by ho vyradilo neco jineho nez dosah";

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    for (const Macro& m : macros) {
        if (m.type != MacroType::REPOSITION || m.playerId != escort.id) continue;
        const int d = escort.position.distanceTo(m.targetPos);
        EXPECT_LE(d, static_cast<int>(escort.movementRemaining))
            << "nabidnut cil " << int(m.targetPos.x) << "," << int(m.targetPos.y)
            << " ve vzdalenosti " << d << " pri rozpoctu "
            << int(escort.movementRemaining);
    }
}

TEST(MacroExpansion, EqualProgressPrefersTheSquareWithCleanerCageCorners) {
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.position = {10, 7};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({10, 7}, 1);
    state.homeTeam.turnNumber = 6;   // 3 kola do konce, dist 15 -> chce 5 kroku
    state.getPlayer(12).position = {2, 2};   // souper daleko, nic nespini
    // Naše dvě těla zašpiní DVA rohy cíle na přímce {15,7} (obsazený roh se
    // nepočítá jako čistý), aniž by zavřela samotný cíl nebo cestu.
    auto ours = [&](int id, Position at) {
        Player& p = state.getPlayer(id);
        p.id = id; p.teamSide = TeamSide::HOME; p.state = PlayerState::STANDING;
        p.position = at; p.stats = {6, 3, 3, 8}; p.movementRemaining = 6;
    };
    ours(3, {14, 6});
    ours(4, {14, 8});

    // --- POJISTKY NA FIXTURU: bez nich test neměří, co tvrdí ---
    auto cleanCorners = [&](Position at) {
        int c = 0;
        for (int sx : {-1, 1}) for (int sy : {-1, 1}) {
            Position slot{static_cast<int8_t>(at.x + sx), static_cast<int8_t>(at.y + sy)};
            if (!slot.isOnPitch()) continue;
            if (state.getPlayerAtPosition(slot)) continue;
            if (countTacklezones(state, slot, TeamSide::HOME) > 0) continue;
            ++c;
        }
        return c;
    };
    ASSERT_EQ(cleanCorners({15, 7}), 2) << "cil na primce nema zaspinene dva rohy";
    ASSERT_EQ(cleanCorners({15, 6}), 4) << "bocni pole nema ctyri ciste rohy";
    ASSERT_EQ(countTacklezones(state, {15, 7}, TeamSide::HOME), 0)
        << "cil na primce je v TZ -- primka by se stahla a test meri jinou vetev";

    DiceRoller dice(42);
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, macro, dice);

    const Player& after = state.getPlayer(1);
    EXPECT_EQ(after.position.x, 15)
        << "postup se zmenil -- K3 smi menit jen VOLBU pri stejnem postupu";
    EXPECT_EQ(after.position.y, 6)
        << "nosic zustal na primce, ackoliv stejne daleko vpred bylo pole s cistsimi rohy";
    EXPECT_EQ(countTacklezones(state, after.position, TeamSide::HOME), 0)
        << "P42 ban: nosic nesmi skoncit v souperove tacklezone";
}

TEST(MacroExpansion, AdvanceTargetPulledBackFromEnemyTZ) {
    // Cage technical review 2026-08-06, finding 1: ADVANCE picks its target
    // arithmetically, and since the walk's final square is TZ-exempt
    // (2026-08-04) the carrier walked right up to a defender and ended the
    // turn in his tackle zone -- a free block on the ball next turn. The
    // target must pull back to the nearest unoccupied TZ-free square.
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.position = {10, 7};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({10, 7}, 1);
    state.homeTeam.turnNumber = 6;  // 3 turns left, dist 15 -> wants 5 steps

    // Defender straight ahead: arithmetic target {15,7} is in his TZ,
    // {14,7} is his own square, {13,7} is in TZ again -> stop at {12,7}.
    state.getPlayer(12).position = {14, 7};

    DiceRoller dice(42);
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, macro, dice);

    const Player& after = state.getPlayer(1);
    EXPECT_EQ(after.position.x, 12);
    EXPECT_EQ(after.position.y, 7);
    EXPECT_EQ(countTacklezones(state, after.position, TeamSide::HOME), 0);
}

TEST(MacroExpansion, AdvanceWalksStraightAtEqualChebyshev) {
    // Manhattan tiebreak in scoreMoveAction (2026-08-04): at equal Chebyshev
    // distance the walk must take the straight square, not a diagonal drift
    // that wastes walk budget on exact-reach legs. Open field ahead: every
    // step of the ADVANCE walk stays on the carrier's row.
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.position = {10, 7};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({10, 7}, 1);
    // Default enemy at {20,7} is out of blitz range: throttle caps steps at
    // min(ideal 2, MA/2) = 2 -> target {12,7}.

    DiceRoller dice(42);
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    ASSERT_EQ(result.actions.size(), 2u);
    for (auto& a : result.actions) {
        EXPECT_EQ(a.type, ActionType::MOVE);
        EXPECT_EQ(a.target.y, 7);
    }
    EXPECT_EQ(state.getPlayer(1).position.x, 12);
}

TEST(MacroActions, ScoreEntersDefendedEndzone) {
    // Cage technical review 2026-08-06, finding 3 (positive side effect of
    // the 2026-08-04 final-square TZ exemption, previously unprotected):
    // a carrier must be willing to step INTO a defended endzone and score.
    // Before the exemption the endzone square's TZ penalty made stopping one
    // square short score better forever (walk abort via loop guard).
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(1);
    carrier.position = {23, 7};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({23, 7}, 1);

    // Two defenders whose tackle zones cover every endzone square the SCORE
    // route probe considers (y 5..9).
    state.getPlayer(12).position = {24, 6};
    Player& e2 = state.getPlayer(13);
    e2.id = 13;
    e2.teamSide = TeamSide::AWAY;
    e2.state = PlayerState::STANDING;
    e2.position = {24, 8};
    e2.stats = {6, 3, 3, 8};

    FixedDiceRoller dice({6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6});
    Macro macro{MacroType::SCORE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, macro, dice);

    EXPECT_EQ(state.getPlayer(1).position.x, 25);
}

TEST(MacroActions, ScoreOffPitchCarrierDoesNotHang) {
    // Regression test for a real ~100-200s stall (confirmed via live gdb
    // repro) found in the 2026-07-08 gate run: replayToNode replays a cached
    // SCORE macro open-loop (fresh dice each MCTS iteration), so the player
    // referenced by macro.playerId can have been KO'd/crowd-surfed off pitch
    // by an *earlier* macro in that same replay by the time this SCORE macro
    // is expanded, even though the macro was only ever generated for an
    // on-pitch carrier. expandScore read carrier.position without checking
    // carrier.isOnPitch() first; for an AWAY carrier with the {-1,-1}
    // off-pitch sentinel position, the TZ-probe walk's cx decremented away
    // from targetX=0 and only terminated via signed-integer-overflow
    // wraparound (~4 billion iterations). This test constructs exactly that
    // state -- an AWAY carrier flagged as the ball holder but KO'd and off
    // pitch -- and asserts expansion returns immediately (empty result, no
    // stall) instead of spinning.
    GameState state = makeMinimalState();
    Player& carrier = state.getPlayer(12);  // AWAY player (id 12 from makeMinimalState)
    carrier.teamSide = TeamSide::AWAY;
    carrier.state = PlayerState::KO;
    carrier.position = {-1, -1};
    state.ball = BallState::carried({-1, -1}, 12);
    state.activeTeam = TeamSide::AWAY;

    Macro scoreMacro{MacroType::SCORE, 12, -1, {-1, -1}};
    FixedDiceRoller dice({6, 6, 6, 6, 6, 6, 6, 6, 6, 6});
    auto result = greedyExpandMacro(state, scoreMacro, dice);

    EXPECT_TRUE(result.actions.empty());
}


// Item 11: the loose-ball "surround it" REPOSITION historically targeted the
// ball's EXACT square -- movePlayerToward walked the player onto it and
// move_handler auto-triggered a real pickup roll (failure = turnover),
// silently breaking REPOSITION's dice-free contract and making a genuine
// "deny without grabbing" play impossible. The target must be a square
// ADJACENT to the ball, and a player already adjacent should stay put.
TEST(MacroActions, RepositionLooseBallTargetsAdjacentSquareNotBall) {
    GameState state = makeMinimalState();
    // Ball loose at (13,7); free home player 1 at (10,7); away player far.
    state.getPlayer(12).position = {20, 2};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    bool found = false;
    for (auto& m : macros) {
        if (m.type != MacroType::REPOSITION || m.playerId != 1) continue;
        found = true;
        EXPECT_NE(m.targetPos, state.ball.position)
            << "loose-ball REPOSITION still targets the ball's own square";
        EXPECT_EQ(m.targetPos.distanceTo(state.ball.position), 1);
    }
    EXPECT_TRUE(found) << "no REPOSITION macro generated for the free player";
}

TEST(MacroActions, RepositionLooseBallAlreadyAdjacentStaysPut) {
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {12, 7};  // adjacent to the loose ball
    state.getPlayer(12).position = {20, 2};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    for (auto& m : macros) {
        if (m.type != MacroType::REPOSITION || m.playerId != 1) continue;
        EXPECT_EQ(m.targetPos, (Position{12, 7}))
            << "already-denying player sent on a pointless walk";
    }
    // P196 (15.10.2026): dřív se tu chtěla „aspoň nabídka zůstat“ (P100: ať test netvrdí nic bez
    // nabídky). Zůstat = REPOSITION na vlastní pole = makro bez jediné akce; nabídka ho už nedává.
    // Kontrola, že výše nejde o prázdné tvrzení: o pole dál od míče hráč přesun K MÍČI dostane.
    state.getPlayer(1).position = {11, 7};
    macros.clear();
    getAvailableMacros(state, macros);
    bool towardBall = false;
    for (auto& m : macros)
        if (m.type == MacroType::REPOSITION && m.playerId == 1 && m.targetPos.distanceTo(state.ball.position) == 1)
            towardBall = true;
    EXPECT_TRUE(towardBall) << "pozitivní kontrola: hráč o pole dál má dostat přesun k míči";
}

// Item 11, waypoint variant: retargeting alone is not enough -- when the only
// free square adjacent to the ball lies on the far side, the step-by-step
// walk must not cross the ball's square en route (any step landing there
// triggers the auto-pickup). Corridor fixture: every square adjacent to the
// ball is occupied by friendly statues except (14,7); the mover approaches
// from the right, so the straight-line path runs (16,7)->(15,7)->(14,7)
// straight over the ball. The fixed walk must go around and leave the ball
// untouched on the ground.
TEST(MacroActions, RepositionLooseBallNeverStepsOntoBallSquare) {
    GameState state = makeMinimalState();
    state.ball = BallState::onGround({15, 7});
    state.getPlayer(12).position = {24, 1};  // away player far off

    Player& mover = state.getPlayer(1);
    mover.position = {17, 7};
    mover.stats = {8, 3, 3, 8};
    mover.movementRemaining = 8;

    // Friendly statues sealing off every ball-adjacent square except (14,7).
    int sx[] = {14, 15, 16, 14, 15, 16, 16};
    int sy[] = {6, 6, 6, 8, 8, 8, 7};
    for (int i = 0; i < 7; ++i) {
        Player& s = state.getPlayer(2 + i);
        s.id = 2 + i;
        s.teamSide = TeamSide::HOME;
        s.state = PlayerState::STANDING;
        s.position = {static_cast<int8_t>(sx[i]), static_cast<int8_t>(sy[i])};
        s.stats = {6, 3, 3, 8};
        s.movementRemaining = 6;
        s.hasMoved = true;  // occupancy only, not macro candidates
    }

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    const Macro* repo = nullptr;
    for (auto& m : macros) {
        if (m.type == MacroType::REPOSITION && m.playerId == 1) repo = &m;
    }
    ASSERT_NE(repo, nullptr);
    ASSERT_EQ(repo->targetPos, (Position{14, 7}));

    DiceRoller dice(42);
    Macro macro = *repo;
    greedyExpandMacro(state, macro, dice);

    // The ball must still be loose and untouched -- the old walk stepped on
    // (15,7) and rolled a real pickup (held ball or bounce+turnover).
    EXPECT_FALSE(state.ball.isHeld);
    EXPECT_EQ(state.ball.position, (Position{15, 7}));
    EXPECT_NE(state.getPlayer(1).position, (Position{15, 7}));
}

// --- Picker ranking by computed pickup chance (2026-08-07) ---

TEST(MacroActions, PickupTargetPricedAtBallSquare) {
    // Generation must price the roll where the pickup HAPPENS: tackle zones
    // on the ball's square, not on the picker's current one. The picker here
    // stands in the clear; the ball is marked by two opponents.
    GameState state = makeMinimalState();
    Player& picker = state.getPlayer(1);
    picker.position = {10, 7};
    picker.stats = {6, 3, 3, 8};

    state.getPlayer(12).position = {13, 6};
    Player& e2 = state.getPlayer(13);
    e2.id = 13;
    e2.teamSide = TeamSide::AWAY;
    e2.state = PlayerState::STANDING;
    e2.position = {13, 8};
    e2.stats = {6, 3, 3, 8};

    EXPECT_EQ(calculatePickupTarget(state, picker), 3);           // clear square
    EXPECT_EQ(calculatePickupTargetAt(state, picker, {13, 7}), 5); // +2 TZ
}

TEST(MacroActions, PickerRankedByComputedChanceNotAgilityProxy) {
    // The old proxy (AG*10 - dist*3 + flat skill bonuses) was blind to what
    // actually makes a pickup hard: tackle zones on the ball and weather.
    // Big Hand ignores both -- so under a marked ball in pouring rain the
    // Big Hand carrier is by far the most reliable recoverer even from
    // distance, while the proxy still nominated the nearer, higher-AG body
    // whose real chance had collapsed to 33%.
    GameState state = makeMinimalState();
    state.weather = Weather::POURING_RAIN;

    // p1: AG4, adjacent to the ball, no skills -> 6-4+2 TZ+1 rain = 5+ (33%).
    Player& near = state.getPlayer(1);
    near.position = {12, 7};
    near.stats = {6, 3, 4, 8};
    near.movementRemaining = 6;

    // p2: AG3 with Big Hand, six squares out -> 3+ regardless (67%).
    Player& handler = state.getPlayer(2);
    handler.id = 2;
    handler.teamSide = TeamSide::HOME;
    handler.state = PlayerState::STANDING;
    handler.position = {7, 7};
    handler.stats = {6, 3, 3, 8};
    handler.skills.add(SkillName::BigHand);
    handler.movementRemaining = 6;

    // Two markers on the ball at {13,7}.
    state.getPlayer(12).position = {13, 6};
    Player& e2 = state.getPlayer(13);
    e2.id = 13;
    e2.teamSide = TeamSide::AWAY;
    e2.state = PlayerState::STANDING;
    e2.position = {13, 8};
    e2.stats = {6, 3, 3, 8};

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    // Macros are emitted best-first (prior-floor ordering contract).
    const Macro* firstPickup = nullptr;
    for (const auto& m : macros) {
        if (m.type == MacroType::PICKUP) { firstPickup = &m; break; }
    }
    ASSERT_NE(firstPickup, nullptr);
    EXPECT_EQ(firstPickup->playerId, 2) << "nominated the unreliable nearer body";
}

// 2026-08-17: P13 is production. This pins the default so it cannot revert in
// silence -- the arm passed its A/B (+3.59 pp against the matchups where it
// provably never fired), and a flag that quietly flips back would leave us
// measuring one engine and shipping another. If you are here because this test
// failed, the question is not "fix the test" but "why did production change".
TEST(MacroActions, DauntlessInOfferIsOnInProduction) {
    MCTSConfig cfg;
    EXPECT_TRUE(cfg.dauntlessInOffer)
        << "MCTSConfig::dauntlessInOffer is production since 2026-08-17; "
           "see evidence/weekend_result_20260817.md";
}

// --- P35 (2026-08-19): a BLITZ is priced from the square the blitzer LANDS on
//
// getBlockDiceCount counts the DEFENDER's assists around the attacker. A blitz
// moves first and blocks second (action_resolver.cpp:86-118), so
// block_handler.cpp:491 counts them on arrival -- but the ranking that chooses
// WHICH blitzer to send counted them at home. A blitzer standing in the open
// shows zero and can collect several by stepping next to the target.
//
// ⚠️ The first version of this fixture did NOT reproduce the bug, and the
// reason matters: pickApproachStep is TZ-scored, so when a clean landing square
// exists next to the target the executor already walks to it and no assist ever
// materialises. The defect only bites where EVERY free square beside the target
// is itself covered -- which is exactly what the corpus measurement counted
// (it took the most favourable free landing, i.e. it already assumed a perfect
// route, and still found the dice flipping in 9.7 % of blitzes).
//
// Fixture: target at (18,7), covered from (18,6) and (18,8), so every square a
// blitzer can land on hands the defender at least one assist. The western
// blitzer (ST4) starts clean two squares out and looks like a 2-dice block from
// there; on arrival it is an even 1-dice block. The northern blitzer (ST5) pays
// a GFI on approach but keeps its dice on arrival. Off-arm the west one wins on
// paper; on-arm the north one wins in fact.
namespace {
GameState makeBlitzLandingState() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.weather = Weather::NICE;

    Player& west = state.getPlayer(1);
    west.id = 1;
    west.teamSide = TeamSide::HOME;
    west.state = PlayerState::STANDING;
    west.position = {16, 7};
    west.stats = {6, 4, 3, 8};
    west.movementRemaining = 6;

    Player& north = state.getPlayer(2);
    north.id = 2;
    north.teamSide = TeamSide::HOME;
    north.state = PlayerState::STANDING;
    north.position = {18, 3};
    north.stats = {4, 5, 3, 8};
    north.movementRemaining = 3;

    Player& target = state.getPlayer(12);
    target.id = 12;
    target.teamSide = TeamSide::AWAY;
    target.state = PlayerState::STANDING;
    target.position = {18, 7};
    target.stats = {6, 3, 3, 8};
    target.movementRemaining = 6;

    // Cover the target from both files so that NO free square beside it is
    // assist-free: this is what stops pickApproachStep from routing the problem
    // away, and it is the only shape in which the mispricing can bite.
    int flankIds[] = {13, 14};
    int flankYs[] = {6, 8};
    for (int i = 0; i < 2; ++i) {
        Player& f = state.getPlayer(flankIds[i]);
        f.id = flankIds[i];
        f.teamSide = TeamSide::AWAY;
        f.state = PlayerState::STANDING;
        f.position = {18, static_cast<int8_t>(flankYs[i])};
        f.stats = {6, 3, 3, 8};
        f.movementRemaining = 6;
    }

    state.ball = BallState::onGround({5, 7});
    return state;
}
}  // namespace

// ============================================================================
// P35 NASAZENO 01.09.2026 — rameno odebrano, ocenení z ciloveho pole je
// PRODUKCE. Noc 31.08. (1 680 paru): jednostranne +0,0073 +- 0,0060,
// skoda na urovni prahu -0,015 VYLOUCENA. Duvod odebrani je tyz jako u B2:
// default-OFF rameno, ktere neskodi, je jen dalsi hotova vec, o ktere nikdo
// nevi (T5.14 lezela 11 dni, P31 33 dni).
//
// Ze tri puvodnich testu ramene zbyva TENHLE — ten, ktery hlida SAMO PRAVIDLO.
// Dva zbyle testovaly vypinac (nulovy stav a per-side izolaci), a ty se
// zrusenim vypinace ztratily predmet.
// ============================================================================
TEST(MacroExpansion, BlitzerIsPricedFromTheSquareHeLandsOnNotTheOneHeStandsOn) {
    GameState state = makeBlitzLandingState();

    DiceRoller dice(42);
    Macro macro{MacroType::BLITZ, -1, 12, {-1, -1}};
    auto result = greedyExpandMacro(state, macro, dice);

    ASSERT_FALSE(result.actions.empty());
    EXPECT_EQ(result.actions[0].type, ActionType::BLITZ);
    // Hrac 1 ma z VLASTNIHO pole lepsi kostky, ale doskoci na pole, kde obranci
    // ceka asistence; hrac 2 je odtud, KAM DOJDE, lepsi volba.
    EXPECT_EQ(result.actions[0].playerId, 2)
        << "vyber blitzujiciho se vratil k oceneni z vychoziho pole";
}

// --- P38 (2026-08-19): the carrier's destination is derived from the cage
//
// expandAdvance's target was arithmetic -- x plus the stall-aware step count,
// y nudged one square toward the centre -- and the four squares that will BE
// the cage never entered the choice. Corpus: a reachable square giving a full
// clean cage exists in 95.6 % of turns; we satisfy the rule in 2.7 %.
//
// Fixture: HOME carrier at (10,7) with two stall-aware steps. Straight ahead,
// (12,7) has an opponent sitting ON one of its corners, so off-arm the walk is
// pulled back to (11,7) and the cage is never built. Two rows up, (12,5) gives
// four clean corners with four teammates in reach -- same forward progress, a
// different file. Off-arm must keep (11,7); on-arm must take (12,5).
namespace {
GameState makeCageAwareAdvanceState() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(1);
    carrier.id = 1;
    carrier.teamSide = TeamSide::HOME;
    carrier.state = PlayerState::STANDING;
    carrier.position = {10, 7};
    carrier.stats = {6, 3, 3, 9};
    carrier.movementRemaining = 6;

    // Four bodies that can reach the corners of (12,5): (11,4) (11,6) (13,4) (13,6).
    int ids[] = {2, 3, 4, 5};
    int xs[] = {8, 8, 8, 9};
    int ys[] = {3, 5, 9, 10};
    for (int i = 0; i < 4; ++i) {
        Player& b = state.getPlayer(ids[i]);
        b.id = ids[i];
        b.teamSide = TeamSide::HOME;
        b.state = PlayerState::STANDING;
        b.position = {static_cast<int8_t>(xs[i]), static_cast<int8_t>(ys[i])};
        b.stats = {6, 3, 3, 9};
        b.movementRemaining = 6;
    }

    // The opponent stands ON a corner of the straight-ahead square (12,7).
    Player& opp = state.getPlayer(12);
    opp.id = 12;
    opp.teamSide = TeamSide::AWAY;
    opp.state = PlayerState::STANDING;
    opp.position = {13, 8};
    opp.stats = {6, 3, 3, 8};
    opp.movementRemaining = 6;

    state.ball = BallState::carried({10, 7}, 1);
    return state;
}
}  // namespace

TEST(MacroExpansion, CageAwareAdvanceOffKeepsTheArithmeticSquare) {
    GameState state = makeCageAwareAdvanceState();
    setCageAwareAdvanceArm(TeamSide::HOME, false);
    takeCageAwareAdvancePicksInSearch();

    DiceRoller dice(42);
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, macro, dice);

    EXPECT_EQ(state.getPlayer(1).position.y, 7)
        << "off-arm the carrier must keep walking straight down its own file";
    EXPECT_EQ(takeCageAwareAdvancePicksInSearch(), 0)
        << "a disabled arm must be a true null: no picks, no counter";
}

TEST(MacroExpansion, CageAwareAdvanceTakesTheSquareThatYieldsTheCage) {
    GameState state = makeCageAwareAdvanceState();
    setCageAwareAdvanceArm(TeamSide::HOME, true);
    takeCageAwareAdvancePicksInSearch();

    DiceRoller dice(42);
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, macro, dice);
    Position end = state.getPlayer(1).position;
    setCageAwareAdvanceArm(TeamSide::HOME, false);

    EXPECT_EQ(end.x, 12) << "the arm must not give up forward progress";
    EXPECT_EQ(end.y, 5) << "the arm must take the file whose corners are clean";
    EXPECT_GT(takeCageAwareAdvancePicksInSearch(), 0)
        << "the counter has to record that the arm moved the target";
}

TEST(MacroExpansion, CageAwareAdvanceIsPerSide) {
    setCageAwareAdvanceArm(TeamSide::AWAY, true);
    EXPECT_TRUE(cageAwareAdvanceArm(TeamSide::AWAY));
    EXPECT_FALSE(cageAwareAdvanceArm(TeamSide::HOME));
    setCageAwareAdvanceArm(TeamSide::AWAY, false);
}

// --- P40 placebo arm (2026-08-20) ---------------------------------------
//
// The placebo runs the SAME square search as P38 and differs only by dropping
// the cage criterion. These tests pin the three properties the A/B depends on:
// it is a true null when off, it is per side, and -- the one that matters --
// the two arms cannot both be on, so a run can never measure their sum and
// report it under either name.

TEST(MacroExpansion, PlaceboAdvanceOffKeepsTheArithmeticSquare) {
    GameState state = makeCageAwareAdvanceState();
    setPlaceboAdvanceArm(TeamSide::HOME, false);
    takeCageAwareAdvancePicksInSearch();

    DiceRoller dice(42);
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, macro, dice);

    EXPECT_EQ(state.getPlayer(1).position.y, 7)
        << "off-arm the carrier must keep walking straight down its own file";
    EXPECT_EQ(takeCageAwareAdvancePicksInSearch(), 0)
        << "a disabled placebo must be a true null: no picks, no counter";
}

TEST(MacroExpansion, PlaceboAdvanceStillLeavesTheStraightFile) {
    // The point of the placebo: lateral freedom survives without the cage
    // criterion. It need not land on the SAME square as P38 -- that is the
    // whole question the night answers -- but it must stop being locked to
    // the carrier's own file, or the A/B would compare P38 against the
    // baseline a second time instead of isolating the criterion.
    GameState state = makeCageAwareAdvanceState();
    setPlaceboAdvanceArm(TeamSide::HOME, true);
    takeCageAwareAdvancePicksInSearch();

    DiceRoller dice(42);
    Macro macro{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, macro, dice);
    Position end = state.getPlayer(1).position;
    setPlaceboAdvanceArm(TeamSide::HOME, false);

    EXPECT_EQ(end.x, 12) << "the placebo must not give up forward progress either";
    EXPECT_GT(takeCageAwareAdvancePicksInSearch(), 0)
        << "the counter has to record that the placebo moved the target";
}

TEST(MacroExpansion, PlaceboAdvanceIsPerSide) {
    setPlaceboAdvanceArm(TeamSide::AWAY, true);
    EXPECT_TRUE(placeboAdvanceArm(TeamSide::AWAY));
    EXPECT_FALSE(placeboAdvanceArm(TeamSide::HOME));
    setPlaceboAdvanceArm(TeamSide::AWAY, false);
}

TEST(MacroExpansion, PlaceboAndCageArmsAreMutuallyExclusive) {
    // ⭐ The one that protects the measurement. The two arms differ by a single
    // predicate, so if both were on the run would measure their sum and print
    // it under whichever name the mode claims.
    setCageAwareAdvanceArm(TeamSide::HOME, true);
    setPlaceboAdvanceArm(TeamSide::HOME, true);
    EXPECT_TRUE(placeboAdvanceArm(TeamSide::HOME));
    EXPECT_FALSE(cageAwareAdvanceArm(TeamSide::HOME))
        << "turning the placebo on must clear the cage arm";

    setCageAwareAdvanceArm(TeamSide::HOME, true);
    EXPECT_TRUE(cageAwareAdvanceArm(TeamSide::HOME));
    EXPECT_FALSE(placeboAdvanceArm(TeamSide::HOME))
        << "and the other way round";

    setCageAwareAdvanceArm(TeamSide::HOME, false);
    setPlaceboAdvanceArm(TeamSide::HOME, false);
}

// P45 (2026-08-21) test helper: this file has no generic placePlayer.
static void p45Place(GameState& gs, int id, Position pos, TeamSide side, int ma = 6) {
    Player& p = gs.getPlayer(id);
    p.id = id;
    p.teamSide = side;
    p.state = PlayerState::STANDING;
    p.position = pos;
    p.stats = {static_cast<int8_t>(ma), 3, 3, 8};
    p.movementRemaining = static_cast<int8_t>(ma);
    p.hasMoved = false;
    p.hasActed = false;
}

// P45 (2026-08-21): the macro layer could not stand anybody up -- isFreeToAct()
// requires STANDING, and a REPOSITION onto one's own square was a no-op.
TEST(MacroActions, ProneePlayerIsOfferedStandUp) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    p45Place(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;

    std::vector<Macro> macros;
    getAvailableMacros(gs, macros);
    bool found = false;
    for (const auto& m : macros) {
        if (m.playerId == 1 && m.targetPos == (Position{10, 7})) found = true;
    }
    EXPECT_TRUE(found) << "ležící musí dostat nabídku vstát";
}

// Q3 (uživatel 25.11.2026: „odskočení je pro agilní tým — vstát a zavazet pro silnější“): ležící vedle soupeře
// s Mighty Blow, míč daleko (stání nic nedrží). Agilní (AG4) dostane „vstát a odskočit“ a ztratí „vstát a zůstat“;
// neagilní (AG2) vstává a zavazí jako dřív. Pozitivní kontrola: s vypnutým kQ3AgileEscape i agilní jen „zůstat“.
TEST(MacroActions, Q3AgileProneEscapesStrongStaysAndObstructs) {
    auto board = [](int ag) {
        GameState gs;
        gs.phase = GamePhase::PLAY;
        gs.activeTeam = TeamSide::HOME;
        gs.homeTeam.turnNumber = 3;
        p45Place(gs, 1, {10, 7}, TeamSide::HOME);
        gs.getPlayer(1).state = PlayerState::PRONE;
        gs.getPlayer(1).stats.agility = static_cast<int8_t>(ag);
        p45Place(gs, 12, {11, 7}, TeamSide::AWAY);
        gs.getPlayer(12).skills.add(SkillName::MightyBlow);
        gs.ball = BallState::onGround({24, 13});
        return gs;
    };
    auto offers = [](const GameState& gs, bool& stay, bool& escape) {
        std::vector<Macro> ms;
        getAvailableMacros(gs, ms, true);
        stay = escape = false;
        for (const auto& m : ms) {
            if (m.playerId != 1 || m.type != MacroType::REPOSITION) continue;
            if (m.targetPos == (Position{10, 7})) stay = true; else escape = true;
        }
    };
    bool stay, escape;
    offers(board(4), stay, escape);
    EXPECT_TRUE(escape) << "agilní: vstát a odskočit";
    EXPECT_FALSE(stay) << "agilní: vstát a zůstat vedle Mighty Blow nic nedrží";
    offers(board(2), stay, escape);
    EXPECT_TRUE(stay) << "silnější: vstát a zavazet";
    EXPECT_FALSE(escape);
    setExtraFeaturesOff(kQ3AgileEscape);
    offers(board(4), stay, escape);
    setExtraFeaturesOff(0);
    EXPECT_TRUE(stay);
    EXPECT_FALSE(escape) << "pozitivní kontrola: bez přepínače jako dřív";
}

TEST(MacroActions, StandUpMacroActuallyStandsThePlayerUp) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    p45Place(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;

    Macro m{MacroType::REPOSITION, 1, -1, {10, 7}};
    FixedDiceRoller dice({});
    auto res = greedyExpandMacro(gs, m, dice);
    EXPECT_FALSE(res.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 3);   // 6 - 3
}

TEST(MacroActions, TreemanUnder3MAIsOfferedAndRollsToStand) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    p45Place(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    gs.getPlayer(1).state = PlayerState::PRONE;

    std::vector<Macro> macros;
    getAvailableMacros(gs, macros);
    bool found = false;
    for (const auto& m : macros) {
        if (m.playerId == 1 && m.targetPos == (Position{10, 7})) found = true;
    }
    ASSERT_TRUE(found) << "MA 2 musí dostat nabídku taky -- je to hod 4+";

    Macro m{MacroType::REPOSITION, 1, -1, {10, 7}};
    FixedDiceRoller dice({4});
    greedyExpandMacro(gs, m, dice);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
}

// ---------------------------------------------------------------------------
// LEAP v makrové chůzi (26.08.2026, rameno setLeapWalkArm).
// Wardancer s míčem stojí obklopený, endzone je vpravo. Bez skoku se musí
// prodírat tackle zónami; se skokem má přeskočit ven.
// ---------------------------------------------------------------------------
namespace {
GameState makeLeapWalkState() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.weather = Weather::NICE;

    Player& ward = state.getPlayer(1);
    ward.id = 1;
    ward.teamSide = TeamSide::HOME;
    ward.state = PlayerState::STANDING;
    ward.position = {10, 7};
    ward.stats = {8, 3, 4, 7};          // wardancer: MA8 AG4
    ward.movementRemaining = 8;
    ward.skills.add(SkillName::Leap);

    // Zeď tří obránců těsně vpravo -- chůze musí kolem, skok přes.
    const int ys[3] = {6, 7, 8};
    for (int i = 0; i < 3; ++i) {
        Player& d = state.getPlayer(12 + i);
        d.id = 12 + i;
        d.teamSide = TeamSide::AWAY;
        d.state = PlayerState::STANDING;
        d.position = {11, static_cast<int8_t>(ys[i])};
        d.stats = {6, 3, 3, 8};
        d.movementRemaining = 6;
    }
    state.ball = BallState::carried({10, 7}, 1);
    return state;
}
}  // namespace

TEST(MacroExpansion, LeapWalkArmOffIsATrueNull) {
    GameState state = makeLeapWalkState();
    setLeapWalkArm(TeamSide::HOME, false);
    takeLeapWalkPicksInSearch();  // reset

    DiceRoller dice(42);
    Macro macro{MacroType::SCORE, 1, -1, {-1, -1}};   // playerId=1 (nosič)
    auto result = greedyExpandMacro(state, macro, dice);

    for (const auto& a : result.actions)
        EXPECT_NE(a.type, ActionType::LEAP)
            << "vypnuté rameno nesmí skok ani navrhnout";
    EXPECT_EQ(takeLeapWalkPicksInSearch(), 0)
        << "vypnuté rameno musí být pravá nula -- žádný tik čítače";
}

TEST(MacroExpansion, LeapWalkArmOnJumpsOutOfTheTacklezone) {
    GameState state = makeLeapWalkState();
    setLeapWalkArm(TeamSide::HOME, true);
    takeLeapWalkPicksInSearch();  // reset

    DiceRoller dice(42);
    Macro macro{MacroType::SCORE, 1, -1, {-1, -1}};   // playerId=1 (nosič)
    auto result = greedyExpandMacro(state, macro, dice);
    setLeapWalkArm(TeamSide::HOME, false);

    bool leaped = false;
    for (const auto& a : result.actions)
        if (a.type == ActionType::LEAP) leaped = true;
    EXPECT_TRUE(leaped) << "wardancer sevřený zdí má skok použít";
    EXPECT_GT(takeLeapWalkPicksInSearch(), 0)
        << "čítač musí zaznamenat, že rameno změnilo volbu";
}

TEST(MacroExpansion, LeapWalkArmDoesNotJumpOnAnOpenPitch) {
    // Admisní predikát: bez něj by greedy skóre srovnávalo akci o DVOU polích
    // s akcí o jednom a na volném hřišti by "výhodně" skákalo tam, kam se
    // dojde zadarmo dvěma kroky. Tichá inflace skoků, kterou by A/B naměřilo
    // jako efekt ramene.
    GameState state = makeLeapWalkState();
    for (int i = 0; i < 3; ++i) state.getPlayer(12 + i).position = {2, 2};  // zeď pryč
    setLeapWalkArm(TeamSide::HOME, true);
    takeLeapWalkPicksInSearch();  // reset

    DiceRoller dice(42);
    Macro macro{MacroType::SCORE, 1, -1, {-1, -1}};   // playerId=1 (nosič)
    auto result = greedyExpandMacro(state, macro, dice);
    setLeapWalkArm(TeamSide::HOME, false);

    for (const auto& a : result.actions)
        EXPECT_NE(a.type, ActionType::LEAP)
            << "na volném hřišti nemá skok co nabídnout -- chůze tam dojde zadarmo";
    EXPECT_EQ(takeLeapWalkPicksInSearch(), 0);
}

// ============================================================================
// M4 / N15 (29.08.2026) -- SPRINT SE V NABIDKACH NEPOCITAL.
// Dosah se v `getAvailableMacros` pocital pausalne jako `movementRemaining + 2`
// na ctrnacti mistech, prestoze r. 8487-8490 rikaji: "The player may attempt to
// move up to THREE extra squares rather than the normal two when Going For It."
// Wood-elf Catcher se Sprintem (roster.cpp:102, MA 8) tedy nedostal nabidku
// SCORE, kterou by resolver zvladl -- trida "akce se nenabidne", tataz jako
// F12 Leap a P45 vstavani.
//
// ⭐ A tataz pausalni "+2" ignorovala i ZAKORENENI. r. 8577-8578: zakorenény
// "may not Go For It" -- dostaval tedy nabidky na dve pole, ktera nemel.
// `rules_engine.cpp:36` obe veci resil uz od 24.08., nabidky maker ne.
// ============================================================================

namespace {
// Nosic s danym MA presne `dist` poli od domaci endzony (x = 25).
GameState makeSprintScoringState(int ma, int dist, bool sprint) {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.position = {static_cast<int8_t>(25 - dist), 7};
    p1.stats = {static_cast<int8_t>(ma), 2, 4, 7};
    p1.movementRemaining = static_cast<int8_t>(ma);
    if (sprint) p1.skills.add(SkillName::Sprint);
    state.ball = BallState::carried(p1.position, 1);
    return state;
}
}  // namespace

TEST(MacroActions, M4SprintCarrierIsOfferedScoreAtMaPlusThree) {
    auto state = makeSprintScoringState(/*ma=*/6, /*dist=*/9, /*sprint=*/true);
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::SCORE));
}

// HRANICE 1: bez Sprintu na tutez vzdalenost nabidka byt NESMI.
TEST(MacroActions, M4CarrierWithoutSprintIsNotOfferedScoreAtMaPlusThree) {
    auto state = makeSprintScoringState(/*ma=*/6, /*dist=*/9, /*sprint=*/false);
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::SCORE));
}

// HRANICE 2: ani se Sprintem se nedosahne na MA + 4.
TEST(MacroActions, M4SprintDoesNotReachMaPlusFour) {
    auto state = makeSprintScoringState(/*ma=*/6, /*dist=*/10, /*sprint=*/true);
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::SCORE));
}

// HRANICE 3: bez Sprintu se na MA + 2 dosahnout MA -- oprava nesmi ubrat.
TEST(MacroActions, M4CarrierWithoutSprintStillReachesMaPlusTwo) {
    auto state = makeSprintScoringState(/*ma=*/6, /*dist=*/8, /*sprint=*/false);
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::SCORE));
}

// Zakoreneny nosic nesmi dostat nabidku na pole, na ktera nedojde: MA je 0
// a GFI mu pravidlo zakazuje (r. 8577-8578).
TEST(MacroActions, M4RootedCarrierIsNotOfferedScoreOnGfiHeCannotUse) {
    auto state = makeSprintScoringState(/*ma=*/6, /*dist=*/2, /*sprint=*/false);
    Player& p1 = state.getPlayer(1);
    p1.rooted = true;
    p1.movementRemaining = 0;
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::SCORE));
}

// ============================================================================
// M5 / A7 (29.08.2026) -- STAND-AND-GO STROP.
// P45 (21.08.) udelal vstavani dosazitelnym, ale jen NA MISTE: lezicimu se
// emituje `REPOSITION` na jeho VLASTNI pole a nic vic. r. 668-671 ale rikaji:
// "...may do nothing before standing up AT A COST OF THREE SQUARES of his
// movement when he next takes an Action ... The player may take ANY Action
// other than a Block Action." Zbytek pohybu je tedy jeho.
//
// Dopad zmeren 24.08. (M4): vstavani 24,31 na hru, ale 98,6 % z toho nikam
// nevede; 5,47 na hru melo kam jit a neslo. Nejostrejsi pripad pojmenovala
// fronta: "lezici hrac u volneho mice se k nemu ten tah nikdy nedostane."
//
// ⭐ Executor to UZ UMI: `movePlayerToward` bere "prone a uz na cili" jako
// nedokoncene, postavi ho a jde dal. Chybi POUZE nabidka -- tataz trida jako
// F12 Leap, P45 vstavani a M4 Sprint.
// ============================================================================

namespace {
// Lezici hrac s MA `ma`, volny mic `dist` poli od nej.
GameState makeProneNearBallState(int ma, int dist) {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.position = {10, 7};
    p1.stats = {static_cast<int8_t>(ma), 3, 3, 8};
    p1.movementRemaining = static_cast<int8_t>(ma);
    p1.state = PlayerState::PRONE;
    state.ball = BallState::onGround({static_cast<int8_t>(10 + dist), 7});
    return state;
}
}  // namespace

TEST(MacroActions, M5PronePlayerIsOfferedPickupWithinWhatIsLeftAfterStanding) {
    auto state = makeProneNearBallState(/*ma=*/6, /*dist=*/3);   // 6 - 3 = 3
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::PICKUP));
}

// HRANICE 1: za hranici zbytku + GFI uz ne (6-3=3, +2 GFI = 5 < 6).
TEST(MacroActions, M5PronePlayerIsNotOfferedPickupBeyondThatBudget) {
    auto state = makeProneNearBallState(/*ma=*/6, /*dist=*/6);
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::PICKUP));
}

// HRANICE 2: stojici hrac se nesmi opravou nijak zmenit.
TEST(MacroActions, M5StandingPlayerKeepsHisFullPickupReach) {
    auto state = makeProneNearBallState(/*ma=*/6, /*dist=*/6);
    state.getPlayer(1).state = PlayerState::STANDING;
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::PICKUP));
}

// HRANICE 3: kdo uz jednal, nabidku nedostane ani vlezmo.
TEST(MacroActions, M5ProneButAlreadyActedIsNotOfferedPickup) {
    auto state = makeProneNearBallState(/*ma=*/6, /*dist=*/3);
    state.getPlayer(1).hasActed = true;
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::PICKUP));
}

// HRANICE 4: vstavani stoji tri pole, takze MA 3 nechava NULU -- a na volny
// mic o jedno pole dal uz jen pres GFI, ktere hranice 1 pousti.
TEST(MacroActions, M5ProneWithMaThreeHasNothingLeftButGfi) {
    auto state = makeProneNearBallState(/*ma=*/3, /*dist=*/3);   // 3-3=0, +2 GFI
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::PICKUP));       // 3 > 0 + 2
}

// ============================================================================
// M12 KROK 1 (30.08.2026) — MĚŘIDLO NEŽ ZMĚNA.
// Otázka: kolikrát `ADVANCE` rezignuje (záložní smyčka stáhne `steps` na 0)
// a kolikrát z toho bylo volné pole bez TZ MIMO PŘÍMKU?
//
// ⛔ Tenhle test NEHLÍDÁ chování enginu, hlídá MĚŘIDLO. Kdyby čítač tikal
// jinde, než si myslím, vyjde z něj číslo, které vypadá věrohodně a znamená
// něco jiného -- táž vada jako slepý metr stropu M9 (28.08.) nebo
// `plan.filled_corners`, které hlásilo nulu, protože nikdo nepočítal.
// ============================================================================

namespace {
// Nosič na (10,7), přímka vpřed zavřená vlastními těly, boky volné.
GameState makeCarrierWithBlockedLine() {
    GameState state = makeMinimalState();
    Player& c = state.getPlayer(1);
    c.position = {10, 7};
    c.stats = {6, 3, 3, 8};
    c.movementRemaining = 6;
    state.ball = BallState::carried(c.position, 1);
    state.getPlayer(12).position = {20, 1};   // soupeř daleko, žádné TZ
    // vlastní zeď přímo vpřed: (11..13, 7)
    for (int i = 0; i < 3; ++i) {
        Player& w = state.getPlayer(2 + i);
        w.id = 2 + i; w.teamSide = TeamSide::HOME; w.state = PlayerState::STANDING;
        w.position = {static_cast<int8_t>(11 + i), 7};
        w.stats = {6, 3, 3, 8};
    }
    return state;
}
}  // namespace

// ⚠️ SMYSL TĚCHTO DVOU TESTŮ SE OPRAVOU ZMĚNIL, a to je v pořádku.
// Do opravy měřily VADU: zavřená přímka => rezignace, a volno vedle. Po
// opravě se v té situaci nerezignuje vůbec, takže by v původním znění padaly.
// Přeznačeny na HLÍDKU: zavřená přímka s volným bokem už rezignaci vyvolat
// NESMÍ, a `resignedButSideFree` musí zůstat na nule. Kdyby někdo vrátil
// hledání po přímce, tohle to chytí.
TEST(MacroActions, M12ABlockedLineWithAFreeSideNoLongerCountsAsResignation) {
    auto state = makeCarrierWithBlockedLine();
    takeAdvanceResignedInSearch();
    takeAdvanceResignedButSideFreeInSearch();

    FixedDiceRoller dice(std::vector<int>(60, 4));
    Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, adv, dice);

    EXPECT_EQ(takeAdvanceResignedInSearch(), 0)
        << "po opravě M12 se při zavřené přímce a volném boku nerezignuje";
}

TEST(MacroActions, M12NeedlessResignationsAreGoneFromTheGauge) {
    auto state = makeCarrierWithBlockedLine();
    takeAdvanceResignedInSearch();
    takeAdvanceResignedButSideFreeInSearch();

    FixedDiceRoller dice(std::vector<int>(60, 4));
    Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, adv, dice);

    EXPECT_EQ(takeAdvanceResignedButSideFreeInSearch(), 0)
        << "zbytečná rezignace je přesně to, co M12 odstranila -- kdyby tohle"
           " číslo znovu ožilo, je hledání zase po přímce";
}

TEST(MacroActions, M12GaugeDoesNotClaimSideFreeWhenEverythingIsBlocked) {
    // ⚠️ Zeď se nestaví do celého dosahu -- rozpočet je až 6 polí, tedy pás
    //    13x13, a tolik těl tým nemá (11 + 2 na lavičce). První verze testu to
    //    zkusila, nechala díry a měřidlo je správně našlo; chyba byla v ZADÁNÍ
    //    testu, ne v čítači. Rozpočet se proto zúží na JEDNO pole, kde jsou
    //    kandidáti jen tři -- a ty zazdít lze.
    auto state = makeCarrierWithBlockedLine();
    state.getPlayer(1).movementRemaining = 1;
    Player& a = state.getPlayer(5);
    a.id = 5; a.teamSide = TeamSide::HOME; a.state = PlayerState::STANDING;
    a.position = {11, 6}; a.stats = {6, 3, 3, 8};
    Player& b = state.getPlayer(6);
    b.id = 6; b.teamSide = TeamSide::HOME; b.state = PlayerState::STANDING;
    b.position = {11, 8}; b.stats = {6, 3, 3, 8};

    takeAdvanceResignedInSearch();
    takeAdvanceResignedButSideFreeInSearch();

    FixedDiceRoller dice(std::vector<int>(40, 4));
    Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, adv, dice);

    EXPECT_EQ(takeAdvanceResignedButSideFreeInSearch(), 0)
        << "zavřeno i vedle => rezignace byla nutná, čítač tikat nesmí";
}

// ============================================================================
// M12 KROK 2 (30.08.2026) — CHOVÁNÍ, ne měřidlo.
// Krok 1 změřil, že 90,1 % rezignací `ADVANCE` bylo zbytečných: existovalo
// volné pole bez TZ s postupem vpřed, jen MIMO PŘÍMKU. Záložní smyčka totiž
// mění jen `x` a `y` nechává (macro_actions.cpp), takže zavřená přímka pro ni
// znamená „nikam nelze".
//
// ⛔ Tyhle dva testy jsou PÁR a musí se číst spolu: první říká, co se má
// začít dít, druhý co se dít NESMÍ. Bez druhého by opravu splnilo i „hýbej se
// vždycky", což by nosiče posílalo do tacklezón.
// ============================================================================

TEST(MacroActions, M12CarrierWithABlockedLineButAFreeSideMustAdvance) {
    auto state = makeCarrierWithBlockedLine();
    const Position before = state.getPlayer(1).position;

    FixedDiceRoller dice(std::vector<int>(60, 4));
    Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, adv, dice);

    EXPECT_NE(state.getPlayer(1).position, before)
        << "přímka zavřená, bok volný => vzdát postup není volba, je to vada";
}

// ⛔ HRANICE: když je zavřeno i vedle, nosič zůstat stát MUSÍ. Rozpočet je
// zúžený na jedno pole, takže kandidáti jsou jen tři a dají se zazdít.
TEST(MacroActions, M12CarrierWithEverythingBlockedMustStayPut) {
    auto state = makeCarrierWithBlockedLine();
    state.getPlayer(1).movementRemaining = 1;
    Player& a = state.getPlayer(5);
    a.id = 5; a.teamSide = TeamSide::HOME; a.state = PlayerState::STANDING;
    a.position = {11, 6}; a.stats = {6, 3, 3, 8};
    Player& b = state.getPlayer(6);
    b.id = 6; b.teamSide = TeamSide::HOME; b.state = PlayerState::STANDING;
    b.position = {11, 8}; b.stats = {6, 3, 3, 8};
    const Position before = state.getPlayer(1).position;

    FixedDiceRoller dice(std::vector<int>(60, 4));
    Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, adv, dice);

    EXPECT_EQ(state.getPlayer(1).position, before)
        << "zavřeno i vedle => stát je správně, hýbat se za každou cenu ne";
}

// ⛔ A DRUHÁ HRANICE: pole v soupeřově tacklezóně se brát NESMÍ, i kdyby bylo
// volné. Zaparkovaný nosič v TZ dává soupeři blok na míč zadarmo -- tuhle
// podmínku má dnešní smyčka a oprava ji nesmí ztratit.
TEST(MacroActions, M12CarrierDoesNotStepIntoATacklezoneToAvoidResigning) {
    auto state = makeCarrierWithBlockedLine();
    state.getPlayer(1).movementRemaining = 1;
    // boky obsadíme soupeři tak, aby (11,6) i (11,8) byly v jejich TZ a volné
    Player& e1 = state.getPlayer(12);
    e1.position = {12, 5};  e1.state = PlayerState::STANDING;
    Player& e2 = state.getPlayer(13);
    e2.id = 13; e2.teamSide = TeamSide::AWAY; e2.state = PlayerState::STANDING;
    e2.position = {12, 9}; e2.stats = {6, 3, 3, 8};

    FixedDiceRoller dice(std::vector<int>(60, 4));
    Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
    greedyExpandMacro(state, adv, dice);

    // P100: dřív `if (after != before) EXPECT…` — kdyby nosič zůstal stát, netvrdilo se nic.
    // Teď se kontroluje KONEČNÉ pole vždy (stát na místě je taky přípustný výsledek, ale
    // jen když výchozí pole není v TZ).
    const Position after = state.getPlayer(1).position;
    EXPECT_EQ(countTacklezones(state, after, TeamSide::HOME), 0)
        << "nosič skončil v tacklezóně => oprava ztratila podmínku, kterou"
           " dnešní smyčka má";
}

// ============================================================================
// Q3 KROK 1 (30.08.2026) — MĚŘIDLO KE VSTÁVÁNÍ.
// Q3 je zodpovězená doktrinálně 21.08. (tři větve: zůstat ležet / vstát
// a zůstat / vstát a dodgnout pryč, a rozhoduje cena NA HRÁČI), ale plánovač
// neexistuje: `P45` vstávání nabízí bezpodmínečně.
//
// ⛔ Tyhle testy hlídají MĚŘIDLO, ne engine. Číslo z nespolehlivého čítače je
// horší než žádné -- viz slepý metr stropu M9 (28.08.).
// ============================================================================

namespace {
// Ležící hráč na (10,7); `enemyAdjacent` postaví soupeře na (11,7).
GameState makeProneState(bool enemyAdjacent) {
    GameState state = makeMinimalState();
    Player& p = state.getPlayer(1);
    p.position = {10, 7};
    p.state = PlayerState::PRONE;
    p.movementRemaining = 6;
    p.hasActed = false; p.hasMoved = false;
    state.ball = BallState::onGround({2, 2});   // míč daleko, ať neruší
    Player& e = state.getPlayer(12);
    e.position = enemyAdjacent ? Position{11, 7} : Position{22, 1};
    e.state = PlayerState::STANDING;
    return state;
}
}  // namespace

TEST(MacroActions, Q3GaugeCountsAStandUpOfferForAPronePlayer) {
    auto state = makeProneState(/*enemyAdjacent=*/false);
    takeStandOfferedInSearch();
    takeStandOfferedNextToEnemyInSearch();

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_EQ(takeStandOfferedInSearch(), 1) << "ležícímu se vstání nabízí";
    EXPECT_EQ(takeStandOfferedNextToEnemyInSearch(), 0)
        << "soupeř je daleko => drahá větev to není";
}

TEST(MacroActions, Q3GaugeSeesTheExpensiveCaseNextToAStandingEnemy) {
    auto state = makeProneState(/*enemyAdjacent=*/true);
    takeStandOfferedInSearch();
    takeStandOfferedNextToEnemyInSearch();

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_EQ(takeStandOfferedNextToEnemyInSearch(), 1)
        << "vstát vedle stojícího soupeře = převedu se z 'stojím ho blitz'"
           " na 'dávám mu blok zadarmo' -- to je ta drahá větev";
}

// ⛔ HRANICE: LEŽÍCÍ soused se nepočítá. Ležící soupeř neudeří, takže vstát
// vedle něj drahé NENÍ -- kdyby to čítač počítal, nadhodnotí drahou větev.
TEST(MacroActions, Q3GaugeIgnoresAProneNeighbour) {
    auto state = makeProneState(/*enemyAdjacent=*/true);
    state.getPlayer(12).state = PlayerState::PRONE;
    takeStandOfferedInSearch();
    takeStandOfferedNextToEnemyInSearch();

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    EXPECT_EQ(takeStandOfferedNextToEnemyInSearch(), 0)
        << "ležící soused neudeří => drahá větev to není";
}

TEST(MacroActions, Q3GaugeCountsTheStandUpThatActuallyHappened) {
    auto state = makeProneState(/*enemyAdjacent=*/true);
    takeStoodUpInSearch();
    takeStoodUpNextToEnemyInSearch();

    FixedDiceRoller dice(std::vector<int>(20, 4));
    Action stand{ActionType::MOVE, 1, -1, {10, 7}};   // vstání = MOVE na sebe
    resolveAction(state, stand, dice, nullptr);

    EXPECT_EQ(state.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(takeStoodUpInSearch(), 1) << "provedené vstání se musí započítat";
    EXPECT_EQ(takeStoodUpNextToEnemyInSearch(), 1)
        << "a to v drahé větvi, protože soupeř stojí vedle";
}

// ============================================================================
// EXKLUZIVITA FAULU + ROZLIŠENÍ NEBEZPEČNÉHO SOUSEDA (30.08.2026)
//
// Obojí vzniklo z jedné uživatelovy námitky: týmová sazba se nesmí dosazovat
// jako riziko konkrétního hráče. U faulu proto, že si soupeř VYBÍRÁ cíl podle
// hodnoty; u vstávání proto, že soused s Mighty Blow není totéž co obyčejný.
// ============================================================================

namespace {
// Vlastní pomocník: `placePlayer` z test_big_guy_handler.cpp sem nedosáhne.
void putPlayer(GameState& gs, int id, Position pos, TeamSide side, PlayerState st) {
    Player& p = gs.getPlayer(id);
    p.id = id; p.teamSide = side; p.state = st; p.position = pos;
    p.stats = {6, 3, 3, 8}; p.movementRemaining = 6;
    p.hasActed = false; p.hasMoved = false;
}
}  // namespace

TEST(FoulHandler, ExclusivityGaugeCountsOnlyREACHABLEProneBodies) {
    // ⛔ TOHLE JE TA HRANICE, NA KTERÉ ZTROSKOTAL OFFLINE ROZBOR KORPUSU:
    //    ležící tělo, ke kterému nikdo z nás nedosáhne, NENÍ na výběr.
    //    Bez téhle podmínky by měřidlo míchalo VOLBU s DOSAŽITELNOSTÍ.
    GameState gs;
    gs.phase = GamePhase::PLAY;
    putPlayer(gs, 1, {10, 7}, TeamSide::HOME, PlayerState::STANDING);   // fauler
    putPlayer(gs, 12, {11, 7}, TeamSide::AWAY, PlayerState::PRONE);     // cíl vedle
    putPlayer(gs, 13, {22, 1}, TeamSide::AWAY, PlayerState::PRONE);     // ležící DALEKO

    takeFoulsSeenInSearch(); takeFoulAlternativesInSearch();
    takeFoulsWithChoiceInSearch();

    FixedDiceRoller dice(std::vector<int>(20, 3));
    resolveFoul(gs, 1, 12, dice, nullptr);

    EXPECT_EQ(takeFoulsSeenInSearch(), 1);
    EXPECT_EQ(takeFoulAlternativesInSearch(), 1)
        << "vzdálené ležící tělo na výběr NENÍ -- faulovat lze jen zblízka";
    EXPECT_EQ(takeFoulsWithChoiceInSearch(), 0)
        << "jediná možnost => žádná volba, exkluzivita je 1";
}

TEST(FoulHandler, ExclusivityGaugeSeesARealChoiceBetweenTwoBodies) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    putPlayer(gs, 1, {10, 7}, TeamSide::HOME, PlayerState::STANDING);
    putPlayer(gs, 12, {11, 7}, TeamSide::AWAY, PlayerState::PRONE);
    putPlayer(gs, 13, {11, 6}, TeamSide::AWAY, PlayerState::PRONE);  // druhý, taky vedle

    takeFoulsSeenInSearch(); takeFoulAlternativesInSearch();
    takeFoulsWithChoiceInSearch();

    FixedDiceRoller dice(std::vector<int>(20, 3));
    resolveFoul(gs, 1, 12, dice, nullptr);

    EXPECT_EQ(takeFoulAlternativesInSearch(), 2) << "obě těla byla na výběr";
    EXPECT_EQ(takeFoulsWithChoiceInSearch(), 1)
        << "víc než jedna možnost => soupeř VYBÍRAL, a to je ta exkluzivita";
}

TEST(MacroActions, Q3GaugeSeparatesADangerousNeighbourFromAnOrdinaryOne) {
    auto plain = makeProneState(/*enemyAdjacent=*/true);
    takeStandOfferedNextToEnemyInSearch(); takeStandOfferedNextToHitterInSearch();
    std::vector<Macro> m1; getAvailableMacros(plain, m1);
    EXPECT_EQ(takeStandOfferedNextToEnemyInSearch(), 1);
    EXPECT_EQ(takeStandOfferedNextToHitterInSearch(), 0)
        << "obyčejný soused ještě není drahá rána";

    auto mb = makeProneState(/*enemyAdjacent=*/true);
    mb.getPlayer(12).skills.add(SkillName::MightyBlow);
    takeStandOfferedNextToEnemyInSearch(); takeStandOfferedNextToHitterInSearch();
    std::vector<Macro> m2; getAvailableMacros(mb, m2);
    EXPECT_EQ(takeStandOfferedNextToHitterInSearch(), 1)
        << "soused s Mighty Blow => rána zdarma je navíc DRAHÁ";
}

// ============================================================================
// P37 (31.08.2026): carrierIsBlitzable MUSÍ ZNÁT GOING FOR IT
//
// BB2016 ř. 347-350: blitz = pohyb do MA, blok "costs one square of movement".
// Na cíl ve vzdálenosti d se tedy utratí d-1 na doběh + 1 na blok = d.
// Ř. 8487-8490 přidává 2 pole GFI (3 se Sprintem), ř. 8577-8578 je bere
// zakořeněnému. ⇒ dosah je MA + maxGfiSquares, ne MA.
//
// Test je postavený tak, aby ROZLIŠIL právě ten GFI pruh: soupeř stojí
// ve vzdálenosti, která je nad MA a pod MA+GFI. Kdyby se opravilo cokoli
// jiného (třeba +1 za blok), čísla nesednou.
// ============================================================================
namespace {

// Nosič HOME na {13,7}: MA6, do endzóny (x=25) je 12 polí, kolo 6 => zbývají
// 3 kola => idealSteps = (12+2)/3 = 4, ale maxSafe = MA/2 = 3.
//   soupeř MIMO dosah  -> šetří se pohyb: 3 kroky
//   soupeř V dosahu    -> plný sprint:    4 kroky
// Ta dvojka 3 vs 4 je celý rozdíl, který test čte.
GameState makeP37State(Position oppPos, bool sprint, bool rooted) {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 6;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(1);
    carrier.id = 1;
    carrier.teamSide = TeamSide::HOME;
    carrier.state = PlayerState::STANDING;
    carrier.position = {13, 7};
    carrier.stats = {6, 3, 3, 8};
    carrier.movementRemaining = 6;

    Player& opp = state.getPlayer(12);
    opp.id = 12;
    opp.teamSide = TeamSide::AWAY;
    opp.state = PlayerState::STANDING;
    opp.position = oppPos;
    opp.stats = {6, 3, 3, 8};
    opp.movementRemaining = 6;
    opp.rooted = rooted;
    if (sprint) opp.skills.add(SkillName::Sprint);

    state.ball = BallState::carried({13, 7}, 1);
    return state;
}

constexpr int kReserved = 3;   // šetří pohyb (maxSafe = MA/2)
constexpr int kSprintOut = 4;  // utrácí naplno (idealSteps)

} // namespace

TEST(CarrierStallAware, OpponentBeyondMaPlusGfiStillLetsTheCarrierHoldMovementBack) {
    // vzdálenost 9 > MA6 + GFI2 = 8 -> nedosáhne ani na GFI
    GameState s = makeP37State({22, 7}, /*sprint=*/false, /*rooted=*/false);
    EXPECT_EQ(carrierStallAwareSteps(s, s.getPlayer(1), s.homeTeam), kReserved);
}

TEST(CarrierStallAware, OpponentInsideTheGfiBandCountsAsBlitzable) {
    // ⭐ jádro P37: vzdálenost 7 je NAD MA6 a POD MA6+GFI2=8.
    // Před opravou vyšlo 3 (rezerva), a ta rezerva byla k ničemu -- blitz
    // stejně přišel. Po opravě 4.
    GameState s = makeP37State({20, 7}, /*sprint=*/false, /*rooted=*/false);
    EXPECT_EQ(carrierStallAwareSteps(s, s.getPlayer(1), s.homeTeam), kSprintOut);
}

TEST(CarrierStallAware, SprintExtendsTheBlitzReachByOneMoreSquare) {
    // Sprint dává 3 pole GFI (ř. 8487-8490) -> dosah 9, tedy i na 9 dosáhne.
    GameState s = makeP37State({22, 7}, /*sprint=*/true, /*rooted=*/false);
    EXPECT_EQ(carrierStallAwareSteps(s, s.getPlayer(1), s.homeTeam), kSprintOut);
}

TEST(CarrierStallAware, RootedOpponentGetsNoGfiSoTheGfiBandIsSafeAgain) {
    // Zakořeněný nesmí GFI (ř. 8577-8578) -> dosah zpět na MA6, 7 je mimo.
    // Tenhle test hlídá, že se nepřičetlo GFI paušálně.
    GameState s = makeP37State({20, 7}, /*sprint=*/false, /*rooted=*/true);
    EXPECT_EQ(carrierStallAwareSteps(s, s.getPlayer(1), s.homeTeam), kReserved);
}

// ============================================================================
// Q3 KROK A (31.08.2026): TŘETÍ MOŽNOST VSTÁVÁNÍ MUSÍ EXISTOVAT
//
// Uživatelova doktrína (20.08.): vstát vedle soupeře mění hráče z „stojí je
// BLITZ" na „dává jim BLOK ZDARMA". Někdy je proto pointa vstát a ODSKOČIT.
// Do 31.08. ta možnost v makro vrstvě NEEXISTOVALA — obecná REPOSITION smyčka
// žádá stojícího hráče a žádného souseda, takže ležící u soupeře dostal jedinou
// nabídku: vstát a zůstat. Rozhodovalo se mezi dvěma možnostmi ze tří.
// ============================================================================
namespace {

// Ležící HOME hráč na {10,7} se stojícím soupeřem hned vedle.
GameState makeProneNextToEnemyState(int ma, bool boxedIn) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    s.homeTeam.turnNumber = 3;
    auto mk = [&](int id, TeamSide side, Position pos, PlayerState st, int mv) {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = st; p.position = pos;
        p.stats = {static_cast<int8_t>(mv), 3, 3, 8};
        p.movementRemaining = static_cast<int8_t>(mv);
    };
    mk(1, TeamSide::HOME, {10, 7}, PlayerState::PRONE, ma);
    mk(12, TeamSide::AWAY, {11, 7}, PlayerState::STANDING, 6);
    if (boxedIn) {
        // ⚠️ Obklíčení musí sedět na ROZPOČET, ne na oko. Při MA3 je po vstání
        // 0 pohybu + 2 GFI, tedy dosah 2. Obsadíme všech OSM sousedních polí:
        // tím jsou zabraná a každé pole ve vzdálenosti 2 sousedí aspoň s jedním
        // z nich, takže leží v tacklezóně. Únik pak opravdu neexistuje.
        // (První pokus obsadil jen prstenec ve vzdálenosti 2 a pole za ním
        // zůstala volná -- fixtura tvrdila obklíčení, které tam nebylo.)
        int id = 13;
        for (const Position& q : Position{10, 7}.getAdjacent()) {
            if (!q.isOnPitch() || s.getPlayerAtPosition(q)) continue;
            mk(id++, TeamSide::AWAY, q, PlayerState::STANDING, 6);
        }
    }
    return s;
}

int countRepositionFor(const std::vector<Macro>& ms, int playerId) {
    int c = 0;
    for (auto& m : ms) if (m.type == MacroType::REPOSITION && m.playerId == playerId) ++c;
    return c;
}

} // namespace

TEST(Q3StandUp, ProneNextToEnemyGetsBothStayAndEscape) {
    setStandUpPricingArm(TeamSide::HOME, true);
    struct Off { ~Off(){ setStandUpPricingArm(TeamSide::HOME,false);} } _off;
    GameState s = makeProneNextToEnemyState(/*ma=*/6, /*boxedIn=*/false);
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    // ⭐ Jádro kroku A: útěk MUSÍ být mezi nabídkami. Jestli u něj zůstane
    // i „vstát a zůstat" rozhoduje až ocenění (krok B) — obojí sedí pod týmž
    // vypínačem, takže se to tu netvrdí. Držení pozice u nosiče má vlastní test.
    bool escape = false;
    for (auto& m : ms) {
        if (m.type != MacroType::REPOSITION || m.playerId != 1) continue;
        if (m.targetPos != Position{10, 7}) escape = true;
    }
    EXPECT_TRUE(escape) << "nenabídlo se vstát a odejít";
    EXPECT_GE(countRepositionFor(ms, 1), 1);
}

TEST(Q3StandUp, EscapeSquareIsOutOfEveryEnemyTacklezone) {
    setStandUpPricingArm(TeamSide::HOME, true);
    struct Off { ~Off(){ setStandUpPricingArm(TeamSide::HOME,false);} } _off;
    GameState s = makeProneNextToEnemyState(/*ma=*/6, /*boxedIn=*/false);
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    int checked = 0;   // P100: bez nabídnutého útěku by test neověřil nic
    for (auto& m : ms) {
        if (m.type != MacroType::REPOSITION || m.playerId != 1) continue;
        if (m.targetPos == Position{10, 7}) continue;      // to je „zůstat"
        ++checked;
        EXPECT_EQ(countTacklezones(s, m.targetPos, TeamSide::HOME), 0)
            << "útěkové pole je pořád v soupeřově tacklezóně";
    }
    EXPECT_GT(checked, 0) << "nenabídlo se žádné útěkové pole";
}

TEST(Q3StandUp, ProneWithoutEnemyContactGetsOnlyTheStayOffer) {
    setStandUpPricingArm(TeamSide::HOME, true);
    struct Off { ~Off(){ setStandUpPricingArm(TeamSide::HOME,false);} } _off;
    // Bez kontaktu není před čím utíkat; stojícího si příští kolo převezme
    // obecná REPOSITION smyčka.
    GameState s = makeProneNextToEnemyState(/*ma=*/6, /*boxedIn=*/false);
    s.getPlayer(12).position = {20, 7};   // soupeř daleko
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    EXPECT_EQ(countRepositionFor(ms, 1), 1);
}

TEST(Q3StandUp, BoxedInProneGetsNoEscapeOfferAndThatIsRecorded) {
    setStandUpPricingArm(TeamSide::HOME, true);
    struct Off { ~Off(){ setStandUpPricingArm(TeamSide::HOME,false);} } _off;
    // Když je každé dosažitelné pole pokryté, možnost NEEXISTUJE — a je to
    // jiný nález než „možnost se nevybrala". Proto vlastní čítač.
    takeStandEscapeImpossibleInSearch();          // vynuluj
    GameState s = makeProneNextToEnemyState(/*ma=*/3, /*boxedIn=*/true);
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    EXPECT_EQ(countRepositionFor(ms, 1), 1) << "nabídl se útěk tam, kde není kam";
    EXPECT_GE(takeStandEscapeImpossibleInSearch(), 1);
}

// ============================================================================
// Q3 KROK B (31.08.2026): OCENĚNÍ TŘÍ VĚTVÍ — rameno, default OFF
//
// Cena větve = NEJSILNĚJŠÍ odpověď, kterou soupeř opravdu má, vážená
// vzácností zdroje (blok neomezeně · blitz 1/kolo · faul 1/kolo).
// ⭐ POČÍTANÁ, ne měřená (uživatel 31.08.): měření odpovídá na otázku
// o soupeři, ne o větvi, a náš soupeř je naše vlastní AI.
// ============================================================================

TEST(Q3Pricing, ArmOffRestoresExactlyTheOldSingleOffer) {
    // ⭐ Vypnuté rameno musí vrátit stav před 31.08.: ležící u soupeře dostane
    // JEDINOU nabídku — vstát a zůstat. Ani útěk, ani ocenění.
    GameState s = makeProneNextToEnemyState(/*ma=*/6, /*boxedIn=*/false);
    s.getPlayer(12).skills.add(SkillName::MightyBlow);
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    EXPECT_EQ(countRepositionFor(ms, 1), 1);
    for (auto& m : ms)
        if (m.type == MacroType::REPOSITION && m.playerId == 1) {
            EXPECT_EQ(m.targetPos, (Position{10, 7}));
        }
}

TEST(Q3Pricing, ArmDropsStayNextToAMightyBlowHitterWhenEscapeIsCheaper) {
    GameState s = makeProneNextToEnemyState(/*ma=*/6, /*boxedIn=*/false);
    s.getPlayer(12).skills.add(SkillName::MightyBlow);
    setStandUpPricingArm(TeamSide::HOME, true);
    takeStandUpPricingRepicksInSearch();
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    setStandUpPricingArm(TeamSide::HOME, false);

    // zůstává jen útěk
    EXPECT_EQ(countRepositionFor(ms, 1), 1);
    for (auto& m : ms)
        if (m.type == MacroType::REPOSITION && m.playerId == 1) {
            EXPECT_NE(m.targetPos, (Position{10, 7})) << "zůstala dražší větev";
        }
    EXPECT_GE(takeStandUpPricingRepicksInSearch(), 1) << "čítač netikl";
}

TEST(Q3Pricing, MarkingTheEnemyCarrierKeepsTheStayOfferEvenNextToAHitter) {
    // ⭐ Uživatel 31.08.: „blok zdarma, když zavazím postupu ballcarriera,
    // je relativní cena." Tělo, které značí nosiče, platí za něco.
    GameState s = makeProneNextToEnemyState(/*ma=*/6, /*boxedIn=*/false);
    s.getPlayer(12).skills.add(SkillName::MightyBlow);
    s.ball = BallState::carried({11, 7}, 12);   // soupeřův nosič je ten soused
    setStandUpPricingArm(TeamSide::HOME, true);
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    setStandUpPricingArm(TeamSide::HOME, false);
    EXPECT_EQ(countRepositionFor(ms, 1), 2)
        << "rameno rozpustilo pozici, která značí soupeřova nosiče";
}

TEST(Q3Pricing, ArmNeverDropsStayWhenThereIsNowhereToRun) {
    // Bez náhrady se větev brát nesmí — alternativa je zůstat ležet, a to
    // je absence nabídky, ne jiná nabídka.
    GameState s = makeProneNextToEnemyState(/*ma=*/3, /*boxedIn=*/true);
    for (int id = 12; id <= 20; ++id)
        if (s.getPlayer(id).isOnPitch()) s.getPlayer(id).skills.add(SkillName::MightyBlow);
    setStandUpPricingArm(TeamSide::HOME, true);
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    setStandUpPricingArm(TeamSide::HOME, false);
    EXPECT_EQ(countRepositionFor(ms, 1), 1) << "vzalo se vstávání tam, kde není náhrada";
}

// ============================================================================
// M13b (01.09.2026): RIZIKO DOBĚHU MUSÍ LEŽÍCÍMU ODEČÍST VSTÁNÍ
//
// `estimateApproachFailChance` počítalo rozpočet z `movementRemaining`, takže
// ležící MA6 vypadal, že má po rezervě na blok pět polí — má dvě (ř. 690-695).
// GFI riziko proto začalo přičítat o tři pole později a ležící blitzer se jevil
// bezpečnější, než je. Do 31.08. spící vada (ležící blitzovat nesměl), M13 ji
// probudila — táž třída jako Bone Head házený za každé pole, který probudilo P45.
// ============================================================================
TEST(BlitzApproachRisk, ProneBlitzerIsPricedWithTheStandUpCostSubtracted) {
    // Cíl je 5 polí daleko: stojící MA6 tam dojde bez GFI, ležící MA6 má po
    // vstání 3 pole a musí GFI — a to se v ceně MUSÍ objevit.
    auto build = [](bool prone) {
        GameState s;
        s.phase = GamePhase::PLAY;
        s.activeTeam = TeamSide::HOME;
        Player& p = s.getPlayer(1);
        p.id = 1; p.teamSide = TeamSide::HOME;
        p.state = prone ? PlayerState::PRONE : PlayerState::STANDING;
        p.position = {8, 7}; p.stats = {6, 3, 3, 8}; p.movementRemaining = 6;
        Player& e = s.getPlayer(12);
        e.id = 12; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
        e.position = {13, 7}; e.stats = {6, 3, 3, 8}; e.movementRemaining = 6;
        return s;
    };
    GameState up = build(false), down = build(true);
    std::vector<Macro> mu, md;
    getAvailableMacros(up, mu);
    getAvailableMacros(down, md);

    // ⭐ Jádro: ležící musí být oceněn jako RIZIKOVĚJŠÍ než týž hráč vestoje.
    // Před opravou vyšly obě ceny STEJNĚ, protože vstání se neodečetlo.
    const double riskUp   = blitzApproachRiskForTest(up,   up.getPlayer(1),   up.getPlayer(12));
    const double riskDown = blitzApproachRiskForTest(down, down.getPlayer(1), down.getPlayer(12));
    EXPECT_GT(riskDown, riskUp)
        << "ležící blitzer se ocenil stejně jako stojící => vstání se neodečetlo";
}

// ============================================================================
// M6/B3(a) (09.09.2026): DOVEDNOST DODGE JE REROLL — OCENĚNÍ O NĚM MUSÍ VĚDĚT
//
// r. 8078-8090: hráč s dovedností Dodge "is allowed to re-roll the D6 if he
// fails to dodge out of any of an opposing player's tackle zones. However, the
// player may only re-roll ONE failed Dodge roll per turn." Limit je NA HRÁČE,
// ne na tým. Resolver (`move_handler`) to uměl vždycky; PLÁNOVACÍ vrstva ne —
// oceňovala každý dodge holým `(target-1)/6`, takže skaven/elf s Dodge se
// hlásil přesně tak rizikově jako trpaslík bez ní.
// Tackle u opouštěného pole reroll ruší (r. 8566-8571) — a sleva s ním.
// ============================================================================
namespace {

// HOME hráč na {8,7} běží blitzovat soupeře na {13,7}. Značkující soupeř na
// {7,7} drží tacklezónu nad VÝCHOZÍM polem, takže cesta obsahuje právě JEDEN
// dodge (jeho tacklezóna už na {9,7} nedosáhne) a cena je čitelná bez GFI.
GameState makeDodgeApproachState(bool moverHasDodge, bool markerHasTackle) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    auto mk = [&](int id, TeamSide side, Position pos) -> Player& {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
        p.position = pos; p.stats = {6, 3, 3, 8}; p.movementRemaining = 6;
        return p;
    };
    Player& mover = mk(1, TeamSide::HOME, {8, 7});
    if (moverHasDodge) mover.skills.add(SkillName::Dodge);
    Player& marker = mk(11, TeamSide::AWAY, {7, 7});
    if (markerHasTackle) marker.skills.add(SkillName::Tackle);
    mk(12, TeamSide::AWAY, {13, 7});
    return s;
}

} // namespace

TEST(BlitzApproachRisk, DodgeSkillRerollMakesTheApproachCheaper) {
    GameState plain = makeDodgeApproachState(/*moverHasDodge=*/false, false);
    GameState dodgy = makeDodgeApproachState(/*moverHasDodge=*/true,  false);
    const double rPlain = blitzApproachRiskForTest(plain, plain.getPlayer(1),
                                                   plain.getPlayer(12));
    const double rDodge = blitzApproachRiskForTest(dodgy, dodgy.getPlayer(1),
                                                   dodgy.getPlayer(12));
    // ⭐ POZITIVNÍ KONTROLA FIXTURY: kdyby cesta žádný dodge nechtěla, obě
    //   ceny by byly nula a test by prošel i bez opravy.
    ASSERT_GT(rPlain, 0.0) << "fixtura nevyžaduje dodge -- test neměří nic";
    EXPECT_LT(rDodge, rPlain) << "Dodge se do ceny doběhu nepromítl";
    // Jediný dodge na cestě ⇒ selhat musí přirozený hod I reroll: p*p.
    EXPECT_NEAR(rDodge, rPlain * rPlain, 1e-9);
}

TEST(BlitzApproachRisk, TackleNextToTheMoverNegatesTheDodgeDiscount) {
    GameState plain = makeDodgeApproachState(/*moverHasDodge=*/false, true);
    GameState dodgy = makeDodgeApproachState(/*moverHasDodge=*/true,  true);
    const double rPlain = blitzApproachRiskForTest(plain, plain.getPlayer(1),
                                                   plain.getPlayer(12));
    const double rDodge = blitzApproachRiskForTest(dodgy, dodgy.getPlayer(1),
                                                   dodgy.getPlayer(12));
    ASSERT_GT(rPlain, 0.0) << "fixtura nevyžaduje dodge -- test neměří nic";
    // r. 8566-8571: soupeř s Tackle reroll ruší, takže sleva NESMÍ nastat.
    EXPECT_DOUBLE_EQ(rDodge, rPlain)
        << "Tackle u opouštěného pole slevu za Dodge nezrušil";
}

// ---------------------------------------------------------------------------
// ⛔⛔ KOREKCE (09.09.2026): REROLL SE UTRATÍ AŽ ZA SELHANÝ HOD.
//
// První verze opravy odepsala právo na reroll na PRVNÍM přípustném kroku bez
// ohledu na výsledek. Jenže dodge, který vyjde už přirozeně, dovednost
// NESPOTŘEBUJE — reroll zůstává pro pozdější dodge v téže cestě. Cesta se
// DVĚMA dodgi se tím oceňovala dráž, než je. Tenhle blok tu vadu hlídá; s
// jedním dodgem ji chytit NELZE, tam obě verze dávají totéž.
// ---------------------------------------------------------------------------
namespace {

// Cesta se TŘEMI dodge kroky. HOME AG3 na {8,7} běží na soupeře na {13,7},
// mezi tím koridor značek na {9,6} a {9,8}.
// ⚠️ Cesta NENÍ přímka: `pickApproachStep` penalizuje tacklezóny na cílovém
//    poli, takže sama uhýbá. Skutečný průběh byl ZMĚŘEN, ne odhadnut:
//      {8,7}->{9,7}  cíl 5+  p1 = 4/6 = 2/3
//      {9,7}->{10,6} cíl 4+  p2 = 3/6 = 1/2
//      {10,6}->{11,5} cíl 3+ p3 = 2/6 = 1/3
//      {11,5}->{12,6} volné, konec (MA6 ⇒ žádné GFI)
// Značka {9,8} sousedí s výchozími poli 1. a 2. kroku, ale NE s {10,6}
// ⇒ když dostane Tackle, zruší dovednost jen na PRVNÍCH DVOU krocích.
GameState makeThreeDodgeApproachState(bool moverHasDodge, bool farMarkerHasTackle) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    auto mk = [&](int id, TeamSide side, Position pos) -> Player& {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
        p.position = pos; p.stats = {6, 3, 3, 8}; p.movementRemaining = 6;
        return p;
    };
    Player& mover = mk(1, TeamSide::HOME, {8, 7});
    if (moverHasDodge) mover.skills.add(SkillName::Dodge);
    mk(11, TeamSide::AWAY, {9, 6});
    Player& far = mk(13, TeamSide::AWAY, {9, 8});
    if (farMarkerHasTackle) far.skills.add(SkillName::Tackle);
    mk(12, TeamSide::AWAY, {13, 7});
    return s;
}

} // namespace

TEST(BlitzApproachRisk, DodgeRerollSurvivesADodgeThatSucceedsNaturally) {
    GameState plain = makeThreeDodgeApproachState(/*moverHasDodge=*/false, false);
    GameState dodgy = makeThreeDodgeApproachState(/*moverHasDodge=*/true,  false);
    const double rPlain = blitzApproachRiskForTest(plain, plain.getPlayer(1),
                                                   plain.getPlayer(12));
    const double rDodge = blitzApproachRiskForTest(dodgy, dodgy.getPlayer(1),
                                                   dodgy.getPlayer(12));

    const double p1 = 2.0 / 3.0, p2 = 1.0 / 2.0, p3 = 1.0 / 3.0;
    const double q1 = 1 - p1, q2 = 1 - p2, q3 = 1 - p3;

    // ⭐ POZITIVNÍ KONTROLA FIXTURY: kdyby cesta neměla PRÁVĚ TYHLE tři dodge
    //   kroky, měřil by test něco jiného, než o čem si myslí, že to měří.
    //   Bez dovednosti = 1 - Π(1-p_i) = 1 - 1/9 = 8/9.
    ASSERT_NEAR(rPlain, 1.0 - q1 * q2 * q3, 1e-12)
        << "fixtura nemá tři očekávané dodge kroky -- test neměří, co tvrdí";

    // ⭐ REDUKCE NA UZAVŘENÝ TVAR: když je reroll přípustný na VŠECH krocích,
    //   dvoustavový průchod musí dát přesně Π(1-p_i)·(1+Σp_i) = 5/18.
    //   (Uzavřený tvar z `task_queue.md` M6·B3(a) -- tady ověřený, ne převzatý.)
    const double exactSurvive = q1 * q2 * q3 * (1.0 + p1 + p2 + p3);
    EXPECT_NEAR(rDodge, 1.0 - exactSurvive, 1e-12)
        << "dvoustavový průchod nesedí na uzavřený tvar Π(1-p_i)*(1+Σp_i)";
    EXPECT_NEAR(rDodge, 13.0 / 18.0, 1e-12);

    // ⛔ A TOHLE JE TA VADA, kvůli které blok vznikl: stará verze utratila
    //   reroll hned na PRVNÍM přípustném kroku bez ohledu na výsledek, takže
    //   zbylé dva dodge platily plnou cenu ⇒ (1-p1²)(1-p2)(1-p3) ⇒ 22/27.
    const double oldWrongFail = 1.0 - (1.0 - p1 * p1) * q2 * q3;
    EXPECT_NEAR(oldWrongFail, 22.0 / 27.0, 1e-12);
    EXPECT_GT(std::abs(rDodge - oldWrongFail), 0.05)
        << "cena vyšla jako u staré verze -- reroll se pořád utrácí za "
           "příležitost místo za selhaný hod";
    EXPECT_LT(rDodge, rPlain);
}

TEST(BlitzApproachRisk, TackleNegatesTheRerollPerSquareNotForTheWholePath) {
    // Značka s Tackle drží tacklezónu nad výchozím polem 1. a 2. kroku, ale
    // NE nad {10,6}. Dovednost je tedy zakázaná na prvních dvou krocích a
    // přípustná na třetím ⇒ cena musí ležet MEZI holou cenou a plnou slevou.
    GameState plain = makeThreeDodgeApproachState(/*moverHasDodge=*/false, true);
    GameState dodgy = makeThreeDodgeApproachState(/*moverHasDodge=*/true,  true);
    const double rPlain = blitzApproachRiskForTest(plain, plain.getPlayer(1),
                                                   plain.getPlayer(12));
    const double rDodge = blitzApproachRiskForTest(dodgy, dodgy.getPlayer(1),
                                                   dodgy.getPlayer(12));

    ASSERT_NEAR(rPlain, 8.0 / 9.0, 1e-12)
        << "fixtura nemá tři očekávané dodge kroky -- test neměří, co tvrdí";

    // R,S průchod s e = [ne, ne, ano] ⇒ přežití 4/27 ⇒ riziko 23/27.
    EXPECT_NEAR(rDodge, 23.0 / 27.0, 1e-12)
        << "Tackle se neuplatnil PO POLÍCH -- buď ruší moc, nebo málo";
    // ⭐ Přísně mezi: kdyby se Tackle bral jako vlastnost celé cesty, vyšlo by
    //   buď 8/9 (ruší všude) nebo 13/18 (neruší nikde). Ani jedno.
    EXPECT_LT(rDodge, rPlain) << "třetí krok slevu dostat měl";
    EXPECT_GT(rDodge, 13.0 / 18.0) << "první dva kroky slevu dostat NEMĚLY";
}

namespace {

// Ležící HOME hráč u soupeře + `mates` stojících spoluhráčů, kteří ještě nešli.
// Q3 nabídne útěk jen když P(dodge selže) * mates < 1: AG3 dává 2/6, takže při
// čtyřech spoluhráčích je útěk bez Dodge zamítnutý (1,33) a s Dodge přípustný
// (4/9 = 0,44).
GameState makeQ3EscapeRiskState(bool moverHasDodge, bool enemyHasTackle, int mates) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    s.homeTeam.turnNumber = 3;
    auto mk = [&](int id, TeamSide side, Position pos, PlayerState st) -> Player& {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = st; p.position = pos;
        p.stats = {6, 3, 3, 8}; p.movementRemaining = 6;
        return p;
    };
    Player& p = mk(1, TeamSide::HOME, {10, 7}, PlayerState::PRONE);
    if (moverHasDodge) p.skills.add(SkillName::Dodge);
    Player& e = mk(12, TeamSide::AWAY, {11, 7}, PlayerState::STANDING);
    if (enemyHasTackle) e.skills.add(SkillName::Tackle);
    for (int i = 0; i < mates; ++i) {
        mk(2 + i, TeamSide::HOME,
           {static_cast<int8_t>(3 + i), static_cast<int8_t>(2)},
           PlayerState::STANDING);
    }
    return s;
}

bool hasEscapeOfferFor(const std::vector<Macro>& ms, int playerId, Position home) {
    for (auto& m : ms) {
        if (m.type != MacroType::REPOSITION || m.playerId != playerId) continue;
        if (m.targetPos != home) return true;
    }
    return false;
}

} // namespace

TEST(Q3Pricing, DodgeSkillRerollMakesAnOtherwiseTooRiskyEscapeAffordable) {
    setStandUpPricingArm(TeamSide::HOME, true);
    struct Off { ~Off(){ setStandUpPricingArm(TeamSide::HOME,false);} } _off;
    const Position home{10, 7};

    long c9[9] = {0};
    takeQ3StandUpCost(c9);                       // vynuluj čítače

    GameState plain = makeQ3EscapeRiskState(/*moverHasDodge=*/false, false, 4);
    std::vector<Macro> mp;
    getAvailableMacros(plain, mp);
    // ⭐ REGISTROVANÉ ČTENÍ: zamítnutí pro riziko má vlastní čítač (out[6]).
    takeQ3StandUpCost(c9);
    EXPECT_FALSE(hasEscapeOfferFor(mp, 1, home))
        << "útěk se nabídl i při 2/6 * 4 spoluhráče = 1,33 aktivace";
    EXPECT_GE(c9[6], 1) << "g_q3EscTooRisky (out[6]) neťikl";

    GameState dodgy = makeQ3EscapeRiskState(/*moverHasDodge=*/true, false, 4);
    std::vector<Macro> md;
    getAvailableMacros(dodgy, md);
    takeQ3StandUpCost(c9);
    EXPECT_TRUE(hasEscapeOfferFor(md, 1, home))
        << "Dodge (reroll, r. 8078-8090) se do ceny útěku nepromítl";
    EXPECT_EQ(c9[6], 0) << "útěk s Dodge se pořád zamítá pro riziko";
}

TEST(Q3Pricing, TackleOnTheAdjacentEnemyKeepsTheEscapeTooRiskyDespiteDodge) {
    setStandUpPricingArm(TeamSide::HOME, true);
    struct Off { ~Off(){ setStandUpPricingArm(TeamSide::HOME,false);} } _off;
    const Position home{10, 7};

    long c9[9] = {0};
    takeQ3StandUpCost(c9);

    GameState s = makeQ3EscapeRiskState(/*moverHasDodge=*/true,
                                        /*enemyHasTackle=*/true, 4);
    std::vector<Macro> ms;
    getAvailableMacros(s, ms);
    takeQ3StandUpCost(c9);
    // r. 8566-8571: Tackle ruší reroll ⇒ cena je zpátky na holých 2/6.
    EXPECT_FALSE(hasEscapeOfferFor(ms, 1, home))
        << "Tackle slevu za Dodge nezrušil, útěk se nabídl";
    EXPECT_GE(c9[6], 1) << "g_q3EscTooRisky (out[6]) neťikl";
}

// --- B5 (09.09.2026): HAND_OFF_SCORE se nabízel úžeji, než ho executor umí --
//
// Nabídka měla natvrdo `adjDist <= 2` ("carrier must reach adjacency within 1
// move"), ale `expandHandOffScore` krok 1 posílá nosiče k příjemci přes
// `movePlayerToward(..., carrier.movementRemaining)`. BB2016 ř. 1679-1682:
// "You may move before performing the hand-off, but once you attempt to
// hand-off the ball, you may not move the player performing the Hand-Off
// Action any further." ⇒ nosič smí dojít celým zbytkem pohybu.
// Třída vady "akce se nenabídne, i když ji resolver umí" -- táž jako M4
// Sprint, P45 vstávání a F12 Leap.
//
// ⭐ POZITIVNÍ KONTROLA JE V TÉMŽE TESTU: druhá polovina ověřuje, že mez
//   NEZMIZELA -- příjemce za hranicí `movementRemaining + 1` se pořád
//   nenabízí (jinak by test prošel i při `if (false) return;`).
namespace {
// Nosič je zaseknutý (do endzóny je dál, než dojde), příjemce doskóruje.
// `handDist` = Chebyshev vzdálenost nosič->příjemce.
GameState makeHandOffState(int carrierMove, int handDist) {
    GameState state = makeMinimalState();

    Player& carrier = state.getPlayer(1);
    carrier.position = {17, 7};
    carrier.movementRemaining = static_cast<uint8_t>(carrierMove);
    state.ball = BallState::carried({17, 7}, 1);

    Player& mate = state.getPlayer(2);
    mate.id = 2;
    mate.teamSide = TeamSide::HOME;
    mate.state = PlayerState::STANDING;
    mate.position = {static_cast<int8_t>(17 + handDist), 7};
    mate.stats = {6, 3, 3, 8};
    mate.movementRemaining = 6;
    mate.hasMoved = false;
    mate.hasActed = false;

    // Soupeře pryč z koridoru, ať test měří jen vzdálenost, ne tacklezóny.
    Player& enemy = state.getPlayer(12);
    enemy.position = {4, 2};

    return state;
}
} // anonymous namespace

TEST(MacroActions, HandOffScoreIsOfferedAsFarAsTheExecutorCanWalk) {
    // MA 3 => executor ujde 3 pole, adjacency je vzdálenost 1 => dosah 4.
    // Do 09.09. se při `handDist == 4` nenabídlo NIC (mez byla 2).
    GameState reachable = makeHandOffState(/*carrierMove=*/3, /*handDist=*/4);
    std::vector<Macro> macros;
    getAvailableMacros(reachable, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::HAND_OFF_SCORE))
        << "příjemce ve vzdálenosti 4 je pro MA3 nosiče dosažitelný "
           "(3 kroky + adjacency), nabídka ho přesto zamítla";

    // Pozitivní kontrola meze: o pole dál už executor nedojde, takže se
    // nabízet NESMÍ -- jinak bychom místo opravy jen mez zrušili.
    GameState tooFar = makeHandOffState(/*carrierMove=*/3, /*handDist=*/5);
    std::vector<Macro> macrosFar;
    getAvailableMacros(tooFar, macrosFar);
    EXPECT_FALSE(hasMacroType(macrosFar, MacroType::HAND_OFF_SCORE))
        << "vzdálenost 5 je nad rozpočet MA3 nosiče, nabídka by byla "
           "nedokončitelná (táž vada jako BLITZ_AND_SCORE `maxReach + 3`)";
}

// ============================================================================
// ⭐⭐⭐ KLEC/K5 (10.09.2026): USTUP NOSICE PO VLASTNIM BLITZU JE OCENENY.
//
// Zmereno (`evidence/carrier_marked_end_20260910.md`): na konci naseho kola
// stoji nosic vedle stojiciho soupere v 24,6 % kol, a v 38,6 % z toho se tam
// VBLOKOVAL SAM. Mechanismus ustupu (M1/N10) uz existuje, nosic byl jen
// vynechany -- a odgatovat ho nejde: pro nosice je selhany dodge TURNOVER.
//
// ⛔ Tyhle testy hlidaji, ze CENA JE SKUTECNA, ne dekorace: stejna geometrie
//   se jednou nabidne (levne) a jednou ne (draze). Bez druheho testu by
//   „nabizi se" neodlisilo ocenenou nabidku od odgatovane.
// ============================================================================

namespace {
// Nosic id 1 na (10,7) PO BLITZU, v kontaktu se stojicim souperem na (11,7).
// `mates` = kolik NASICH spoluhracu jeste neslo (jmenovatel Q3 ceny).
// `carrierAg` = obratnost nosice (rizeni ceny dodge).
GameState makeCarrierRetreatState(int mates, int carrierAg) {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 3;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.weather = Weather::NICE;

    Player& c = state.getPlayer(1);
    c.id = 1; c.teamSide = TeamSide::HOME; c.state = PlayerState::STANDING;
    c.position = {10, 7};
    c.stats = {6, 3, static_cast<int8_t>(carrierAg), 8};
    c.movementRemaining = 5;      // uz neco ubehl k blitzu
    c.hasMoved = true;            // blitzoval
    c.usedBlitz = true;           // ⭐ marker M1/N10: aktivace zustala otevrena
    c.hasActed = false;

    Player& e = state.getPlayer(12);
    e.id = 12; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
    e.position = {11, 7};
    e.stats = {6, 3, 3, 8};
    e.movementRemaining = 6;

    // Spoluhraci daleko od nosice, at nerusi geometrii ustupu -- jsou tu jen
    // jako POCET aktivaci, ktere by turnover zabil.
    for (int i = 0; i < mates; ++i) {
        Player& m = state.getPlayer(2 + i);
        m.id = 2 + i; m.teamSide = TeamSide::HOME; m.state = PlayerState::STANDING;
        m.position = {static_cast<int8_t>(2 + i), 1};
        m.stats = {6, 3, 3, 8};
        m.movementRemaining = 6;
        m.hasMoved = false; m.hasActed = false;
    }

    state.ball = BallState::carried({10, 7}, 1);
    return state;
}

// Ustupove pole, ktere M1/N10 smycka vybere: nejblizsi volne pole mimo VSECHNY
// souperovy tacklezony. Fixture si ho MUSI overit sama, ne predpokladat.
Position k5RetreatSquare(const GameState& state, const Player& p) {
    Position best{-1, -1};
    int bestDist = 99;
    const int reach = p.movementRemaining;
    for (int dy = -reach; dy <= reach; ++dy) {
        for (int dx = -reach; dx <= reach; ++dx) {
            if (dx == 0 && dy == 0) continue;
            Position cand{static_cast<int8_t>(p.position.x + dx),
                          static_cast<int8_t>(p.position.y + dy)};
            if (!cand.isOnPitch()) continue;
            if (state.getPlayerAtPosition(cand) != nullptr) continue;
            if (countTacklezones(state, cand, p.teamSide) != 0) continue;
            const int d = p.position.distanceTo(cand);
            if (d < bestDist) { bestDist = d; best = cand; }
        }
    }
    return best;
}
}  // namespace

namespace {
// Kolik NASICH spoluhracu jeste nejde -- tataz definice jako
// `teammatesStillToAct` (macro_actions.cpp, static). Fixture si POCET overuje
// sama, aby „draze" a „levne" nebylo jen prani.
int k5MatesStillToAct(const GameState& state, int excludeId) {
    int n = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& m) {
        if (m.id != excludeId && !m.hasActed && m.canAct()) ++n;
    });
    return n;
}

// Nabidnul se K5 ustup na OCEKAVANE pole?
bool k5RetreatOffered(const std::vector<Macro>& macros, int playerId, Position target) {
    for (const auto& m : macros) {
        if (m.type == MacroType::REPOSITION && m.playerId == playerId &&
            m.targetPos == target) return true;
    }
    return false;
}
}  // namespace

// ⛔⛔⛔ TOHLE JE TA FIXTURE-KONTROLA, BEZ KTERE SE TESTY NIZE NEDAJI CIST:
//   tvrdi, CO fixture skutecne postavila, a hlavne je to REGRESNI ZAMEK na
//   opravu vystupni brany dodge (10.09.2026).
//
// ⭐ HISTORIE TOHOTO TESTU (drzet, jinak se z nej stane bezobsazna kontrola):
//   Do 10.09. dopoledne se jmenoval
//   `K5FixtureBuildsTheGeometryWeThinkAndPathFailProbMissesTheEscapeDodge`
//   a jeho jadrem bylo `EXPECT_DOUBLE_EQ(pPath, 0.0)` -- tedy DOKUMENTACE
//   VADY: `pathFailProb` uctovala dodge pri VSTUPU do tacklezony, takze na
//   ustupu z kontaktu (cilove pole je z definice mimo VSECHNY tacklezony)
//   neuctovala nic. Kvuli tomu mela cena K5 druhy, vlastni clen `pEscape`.
//   Brana je opravena (pathfinder.cpp, oba gaty na OPOUSTENE pole,
//   rules_bb2016.txt r. 480-486), `pEscape` je pryc a test je prepsany do
//   POZITIVNIHO tvrzeni: `pathFailProb` SAMA musi vratit presne to, co
//   implikuje cil resolverova hodu.
// ⛔ NEMAZAT. Az tenhle EXPECT spadne, brana se vratila na vstupni pole
//   a cena K5 je zpatky dekorace (0 * cokoli < 1 plati vzdy).
TEST(MacroActions, K5PathFailProbAlonePricesTheEscapeDodge) {
    // AG -> cil dodge pri VYSTUPU z kontaktu. Cil = 6 - AG + TZ(CILOVE pole)
    // (`calculateDodgeTarget`, r. 503-505), a ustupove pole ma TZ = 0, takze
    // vychazi hole 6 - AG: AG1 -> 5+, AG2 -> 4+, AG3 -> 3+, AG4 -> 2+.
    const std::pair<int,int> agToTarget[] = {{1,5},{2,4},{3,3},{4,2}};
    for (const auto& kv : agToTarget) {
        GameState s = makeCarrierRetreatState(/*mates=*/1, /*carrierAg=*/kv.first);
        const Player& c = s.getPlayer(1);

        // (a) Nosic je NOSIC a je v kontaktu -- bez toho neni co resit.
        ASSERT_TRUE(s.ball.isHeld);
        ASSERT_EQ(s.ball.carrierId, 1);
        ASSERT_TRUE(c.usedBlitz) << "K5 gate je `usedBlitz`, ne hasMoved";
        ASSERT_TRUE(c.canAct());
        ASSERT_GT(c.movementRemaining, 0);
        ASSERT_EQ(countTacklezones(s, c.position, c.teamSide), 1)
            << "nosic MUSI stat v jedne souperove tacklezone, jinak K5 gate "
               "vubec netika";

        // (b) Ustupove pole je na JEDEN krok a je mimo VSECHNY tacklezony.
        const Position r = k5RetreatSquare(s, c);
        ASSERT_EQ(r, Position(9, 6)) << "smycka M1/N10 vybira nejblizsi volne "
                                        "pole mimo tacklezony";
        ASSERT_EQ(c.position.distanceTo(r), 1)
            << "ustup je JEDEN krok -- kdyby byl dva, cena by mela clen navic";
        ASSERT_EQ(countTacklezones(s, r, c.teamSide), 0);

        // (c) Pocet spoluhracu, kteri jeste nesli = jmenovatel Q3 ceny.
        ASSERT_EQ(k5MatesStillToAct(s, 1), 1);

        // (d) Cil hodu, ktery resolver na tomhle ustupu SKUTECNE hodi.
        ASSERT_EQ(calculateDodgeTarget(s, c, r, c.position), kv.second)
            << "AG " << kv.first << ": cil vystupniho dodge";

        // (e) ⭐⭐⭐ JADRO TESTU: `pathFailProb` SAMA uctuje vystupni dodge,
        //   a to PRESNE tou hodnotou, kterou implikuje cil z (d).
        //   Jeden krok, MA5 ⇒ zadne GFI, takze cislo je cista dodge cast:
        //     P_fail = (cil - 1)/6 ⇒ AG1 4/6 · AG2 3/6 · AG3 2/6 · AG4 1/6.
        //   ⛔ Do 10.09. tu bylo 0,0 pro vsechna AG (vstupni brana) -- a to je
        //     hodnota, na kterou se to vratit NESMI: ustupove pole ma podle
        //     (b) TZ = 0, takze KAZDA nenulova cena tady je dukaz, ze brana
        //     stoji na OPOUSTENEM poli, presne jak zada r. 480-486.
        const double pPath = pathFailProb(s, c, r, c.movementRemaining,
                                          Position{-1, -1});
        EXPECT_DOUBLE_EQ(pPath, (kv.second - 1) / 6.0)
            << "AG " << kv.first << ": pathFailProb SAMA neoceni vystup "
               "z kontaktu tak, jak ho hodi resolver (cil " << kv.second
            << "+). Nula tady = brana se vratila na VSTUPNI pole a cena K5 "
               "je zpatky dekorace";
        EXPECT_GT(pPath, 0.0)
            << "AG " << kv.first << ": ustup z tacklezony je zdarma -- to je "
               "presne ta vada, kvuli ktere existoval `pEscape`";

        // (f) A tentyz ustup s dovednosti Dodge (a bez souseda s Tackle):
        //   jediny pripustny dodge ⇒ exaktni dvoustavovy pruchod da preziti
        //   q*(1+p) = 1 - p², tedy P_fail = p². Pro AG2 to je pravé ta dvojice
        //   0,5 -> 0,25; K5 uz to nepocita sama, pocita to `pathFailProb`.
        // ⚠️ TOLERANCE, NE `DOUBLE_EQ`: funkce pocita `1 - (q + p*q)`, coz je
        //   ALGEBRAICKY p², ale v jinem poradi operaci ⇒ u AG4 se to lisi
        //   v poslednich bitech (0,027777777777777679 proti
        //   0,027777777777777776, tedy pres 4 ULP, ktere `DOUBLE_EQ` pusti).
        //   1e-12 je taz tolerance, jakou pouzivaji testy v test_pathfinder.cpp.
        GameState d = makeCarrierRetreatState(/*mates=*/1, /*carrierAg=*/kv.first);
        d.getPlayer(1).skills.add(SkillName::Dodge);
        ASSERT_FALSE(tackleNegatesDodgeReroll(d, d.getPlayer(1),
                                              d.getPlayer(1).position))
            << "soused s Tackle by reroll zrusil -- fixtura by merila neco jineho";
        const double p = (kv.second - 1) / 6.0;
        EXPECT_NEAR(pathFailProb(d, d.getPlayer(1), r,
                                 d.getPlayer(1).movementRemaining,
                                 Position{-1, -1}), p * p, 1e-12)
            << "AG " << kv.first << ": reroll z Dodge se do ceny vystupu "
               "nedostal (ceka se p² = " << (p * p) << ")";
    }
}

// ⭐ TEST 1: LEVNY USTUP => NABIDNE SE. (AG3 => P_fail = 3/6... presneji
//   cil 3+ na D6, tedy P_fail = 2/6 = 0,3333; jeden spoluhrac jeste nesel
//   => 0,3333 * 1 = 0,3333 < 1.)
TEST(MacroActions, K5CheapCarrierRetreatIsOffered) {
    GameState s = makeCarrierRetreatState(/*mates=*/1, /*carrierAg=*/3);
    const Position r = k5RetreatSquare(s, s.getPlayer(1));
    ASSERT_EQ(k5MatesStillToAct(s, 1), 1);       // jmenovatel, overeny

    takeCarrierRetreatEligibleInSearch();
    takeCarrierRetreatOfferedInSearch();
    std::vector<Macro> macros;
    getAvailableMacros(s, macros);

    EXPECT_EQ(takeCarrierRetreatEligibleInSearch(), 1)
        << "nosic po blitzu, v kontaktu, s pohybem = eligible (JMENOVATEL)";
    EXPECT_EQ(takeCarrierRetreatOfferedInSearch(), 1)
        << "0,3333 * 1 < 1 => cena to pousti";
    EXPECT_TRUE(k5RetreatOffered(macros, 1, r))
        << "nosic se ma smet stahnout z kontaktu -- 38,6 % konecnych "
           "porusení si do nej vblokoval sam (evidence/carrier_marked_end_20260910.md)";
}

// ⭐⭐ TEST 2: TATAZ GEOMETRIE, DRAHY USTUP => NENABIDNE SE.
//   ⛔ TOHLE JE TEST, KTERY DOKAZUJE, ZE CENA NENI DEKORACE. Bez nej by
//     „nabizi se" neodlisilo ocenenou nabidku od odgatovane.
TEST(MacroActions, K5ExpensiveCarrierRetreatIsWithheldByThePrice) {
    // (a) DRAHO PRES POCET AKTIVACI: AG3, ale pet spoluhracu jeste nesle
    //     => 0,3333 * 5 = 1,667 >= 1. Turnover by stal vic nez zustat.
    GameState many = makeCarrierRetreatState(/*mates=*/5, /*carrierAg=*/3);
    const Position rMany = k5RetreatSquare(many, many.getPlayer(1));
    ASSERT_EQ(k5MatesStillToAct(many, 1), 5) << "fixture MUSI mit 5 aktivaci";
    ASSERT_EQ(rMany, Position(9, 6)) << "geometrie je TATAZ jako v testu 1";

    takeCarrierRetreatEligibleInSearch();
    takeCarrierRetreatOfferedInSearch();
    std::vector<Macro> macrosMany;
    getAvailableMacros(many, macrosMany);

    EXPECT_EQ(takeCarrierRetreatEligibleInSearch(), 1)
        << "eligible tika i kdyz cena zamitne -- jinak by nula 'offered' "
           "nebyla citelna";
    EXPECT_EQ(takeCarrierRetreatOfferedInSearch(), 0)
        << "0,3333 * 5 >= 1 => cena MUSI zamitnout";
    EXPECT_FALSE(k5RetreatOffered(macrosMany, 1, rMany))
        << "drahy ustup nesmi byt na nabidce: selhany dodge = mic na zemi";

    // (b) DRAHO PRES KOSTKU: AG1 (cil 5+, P_fail 4/6 = 0,6667) a jen DVA
    //     spoluhraci => 1,333 >= 1. Tentyz pocet aktivaci, jina kostka.
    GameState badAg = makeCarrierRetreatState(/*mates=*/2, /*carrierAg=*/1);
    ASSERT_EQ(k5MatesStillToAct(badAg, 1), 2);
    ASSERT_EQ(calculateDodgeTarget(badAg, badAg.getPlayer(1), Position{9, 6},
                                   badAg.getPlayer(1).position), 5)
        << "AG1 dodge z kontaktu na cistou zem je 5+";
    takeCarrierRetreatOfferedInSearch();
    std::vector<Macro> macrosBad;
    getAvailableMacros(badAg, macrosBad);
    EXPECT_EQ(takeCarrierRetreatOfferedInSearch(), 0)
        << "0,6667 * 2 >= 1 => zamitnuto kostkou, ne poctem";

    // (c) ⭐ POZITIVNI KONTROLA TEHOZ POCTU: pri DVOU aktivacich a AG4
    //     (cil 2+, P_fail 1/6) je 0,1667 * 2 = 0,333 < 1 => nabidne se.
    //     Bez teto kontroly by (b) mohlo projit i s rozbitym citacem.
    GameState goodAg = makeCarrierRetreatState(/*mates=*/2, /*carrierAg=*/4);
    ASSERT_EQ(k5MatesStillToAct(goodAg, 1), 2) << "TYZ pocet aktivaci jako v (b)";
    takeCarrierRetreatOfferedInSearch();
    std::vector<Macro> macrosGood;
    getAvailableMacros(goodAg, macrosGood);
    EXPECT_EQ(takeCarrierRetreatOfferedInSearch(), 1)
        << "tyz pocet aktivaci, lepsi kostka => cena to pousti "
           "(dokazuje, ze rozhoduje CENA, ne fixture)";
}

// ⭐ TEST 3: REGRESNI POJISTKA -- NENOSIC se nezmenil ani o nabidku, ani
//   o citac. M1/N10 je nasazena produkce (+0,0177 +- 0,0069) a K5 se ji
//   nesmi dotknout.
TEST(MacroActions, K5LeavesTheNonCarrierBlitzerRetreatUntouched) {
    GameState s = makeCarrierRetreatState(/*mates=*/5, /*carrierAg=*/3);
    // Tentyz hrac, tataz geometrie -- jen mic NEDRZI (lezi daleko).
    s.ball = BallState::onGround({2, 12});
    const Position r = k5RetreatSquare(s, s.getPlayer(1));
    ASSERT_EQ(r, Position(9, 6));
    ASSERT_FALSE(s.ball.isHeld);

    takeCarrierRetreatEligibleInSearch();
    takeCarrierRetreatOfferedInSearch();
    std::vector<Macro> macros;
    getAvailableMacros(s, macros);

    EXPECT_TRUE(k5RetreatOffered(macros, 1, r))
        << "nenosicuv ustup je PRODUKCE od 07.09. a K5 ho nesmi zdrazit -- "
           "PET aktivaci a AG3 by nosice zamitlo, tenhle hrac ale mic nedrzi";
    EXPECT_EQ(takeCarrierRetreatEligibleInSearch(), 0)
        << "K5 citac je JEN o nosici -- kdyby tikal i nenosicum, jmenovatel "
           "by merilo neco jineho, nez rika jeho jmeno";
    EXPECT_EQ(takeCarrierRetreatOfferedInSearch(), 0);
}

// ============================================================================
// ⭐⭐⭐ KLEC/K6 KROK 3 (10.09.2026) — NENABÍZET MAKRO, KTERÉ NIC NEUDĚLÁ.
// Nabídka `ADVANCE` se ptala jen na „nemůže skórovat a má pohyb"; jestli
// `expandAdvance` VŮBEC MÁ KAM ŠLÁPNOUT, nikoho nezajímalo. Když neměl,
// rozbalení vrátilo prázdno a `macro_mcts.cpp` z toho udělal END_TURN, tedy
// propadlé kolo (viz K6 v test_macro_mcts.cpp).
// ⛔ Test je PÁR a musí se číst spolu: první říká, co se nabízet přestalo,
// druhý že se nabídka nezúžila víc, než měla.
// ============================================================================

TEST(MacroActions, K6AdvanceIsNotOfferedWhenTheCarrierCannotStepForward) {
    // Zazděná varianta z M12: rozpočet JEDNO pole a všechna tři pole vpřed
    // obsazená vlastními těly.
    auto state = makeCarrierWithBlockedLine();
    state.getPlayer(1).movementRemaining = 1;
    Player& a = state.getPlayer(5);
    a.id = 5; a.teamSide = TeamSide::HOME; a.state = PlayerState::STANDING;
    a.position = {11, 6}; a.stats = {6, 3, 3, 8};
    Player& b = state.getPlayer(6);
    b.id = 6; b.teamSide = TeamSide::HOME; b.state = PlayerState::STANDING;
    b.position = {11, 8}; b.stats = {6, 3, 3, 8};

    // --- SEBEKONTROLA STAVU (bod 4 zadání) ---
    // (a) nosič vážně nemůže skórovat: 25-10 = 15 > 1 + 2 GFI.
    const Player& c = state.getPlayer(1);
    ASSERT_GT(25 - c.position.x, c.movementRemaining + 2)
        << "fixture je vadný: nosič na koncovou zónu dosáhne, ADVANCE se nenabízí"
           " z jiného důvodu";
    // (b) `expandAdvance` tu SKUTEČNĚ rezignuje -- kdyby ne, test by měřil
    //     nabídku v místě, kde žádná vada není.
    takeAdvanceResignedInSearch();
    {
        GameState clone = state.clone();
        FixedDiceRoller dice(std::vector<int>(40, 4));
        Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
        auto exp = greedyExpandMacro(clone, adv, dice);
        ASSERT_TRUE(exp.actions.empty())
            << "fixture je vadný: ADVANCE se rozbalí do akcí, není co neoffrovat";
        ASSERT_EQ(takeAdvanceResignedInSearch(), 1)
            << "fixture je vadný: rezignace ADVANCE se tu nekoná";
    }

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_FALSE(hasMacroType(macros, MacroType::ADVANCE))
        << "nabídka a rozbalení si odporují: makro, které nic neudělá, se nabízí";
}

TEST(MacroActions, K6AdvanceIsStillOfferedWhenTheCarrierCanStepAside) {
    // Zavřená přímka, ale boky volné: po M12 tu `ADVANCE` postup NAJDE, takže
    // se nabízet MUSÍ. Bez tohohle by krok 3 splnilo i „nenabízej nikdy".
    auto state = makeCarrierWithBlockedLine();

    const Player& c = state.getPlayer(1);
    ASSERT_GT(25 - c.position.x, c.movementRemaining + 2)
        << "fixture je vadný: nosič dosáhne koncové zóny, nabízel by se SCORE";
    takeAdvanceResignedInSearch();
    {
        GameState clone = state.clone();
        FixedDiceRoller dice(std::vector<int>(60, 4));
        Macro adv{MacroType::ADVANCE, 1, -1, {-1, -1}};
        auto exp = greedyExpandMacro(clone, adv, dice);
        ASSERT_FALSE(exp.actions.empty())
            << "fixture je vadný: ani vedle není kam, tohle už je zazděný stav";
        ASSERT_EQ(takeAdvanceResignedInSearch(), 0)
            << "fixture je vadný: ADVANCE tu rezignuje, nabízet se nemá";
    }

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    EXPECT_TRUE(hasMacroType(macros, MacroType::ADVANCE))
        << "krok 3 zúžil nabídku víc, než měl: postup existuje a nenabízí se";
}

// ============================================================================
// P93 (30.09.2026, uzivatel: „ano“). Bone-head / Really Stupid po neuspechu:
// ztracene zony trvaji "until he manages to roll a 2 or better AT THE START OF
// A FUTURE ACTION" (r. 7983-7986, 8402-8405) -- akci tedy ohlasit SMI a hodi
// znovu. Makro vrstva mu dosud nenabidla nic (canAct() chtel zony) a kdyz uz,
// provadeni skoncilo pred prvnim krokem (movePlayerToward kontroluje zony).
// ============================================================================

static GameState stupefiedBoneHeadState() {
    GameState state = makeMinimalState();
    Player& p = state.getPlayer(1);
    p.skills.add(SkillName::BoneHead);
    p.lostTacklezones = true;        // stav po neuspechu v minulem kole
    p.bigGuyStupefied = true;
    state.ball = BallState::carried({20, 7}, 12);
    return state;
}

TEST(MacroActions, P93AStupefiedBoneHeadIsOfferedAMacro) {
    GameState state = stupefiedBoneHeadState();
    // P196 (15.10.2026): v původní pozici dostal hráč jen REPOSITION na vlastní pole — makro bez
    // akce, takže k hodu na Bone-head by se stejně nedostal. Míč na zemi ⇒ má kam jít doopravdy.
    state.ball = BallState::onGround({14, 7});
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    int mine = 0;
    for (const auto& m : macros) if (m.playerId == 1) ++mine;
    EXPECT_GT(mine, 0) << "hrac po neuspesnem Bone-head nedostal zadne makro";
}

TEST(MacroActions, P93AStupefiedBoneHeadRollsAgainAndWalks) {
    GameState state = stupefiedBoneHeadState();
    Macro m;
    m.type = MacroType::REPOSITION;
    m.playerId = 1;
    m.targetPos = {8, 7};
    FixedDiceRoller dice({4, 4, 4, 4, 4, 4, 4, 4});   // Bone-head 4 = prosel
    greedyExpandMacro(state, m, dice);
    EXPECT_FALSE(state.getPlayer(1).lostTacklezones) << "uspesny hod mu zony nevratil";
    EXPECT_EQ(state.getPlayer(1).position, (Position{8, 7})) << "makro skoncilo pred prvnim krokem";
}

// ============================================================================
// Uzivatel 30.09.2026: "wardancer blitzne a neda follow, at nemusi pak davat
// dodge, a vrati se schovat za svoje linemany". Ustup po blitzu se dosud
// nabizel JEN vystavenemu (v tackle zone). Kdo po rane v zone nestoji --
// typicky proto, ze nenasledoval -- nedostal nic, a zustal stat na ocich.
// Ted: pole mimo zony, dosazitelne bez GFI, na ktere dosahne NEJMIN soupera
// (nejhorsi odpoved soupere), pri shode vedle vic vlastnich hracu, pak nejblizsi.
// ============================================================================
TEST(MacroActions, UnexposedBlitzerIsOfferedCoverAwayFromEnemyReach) {
    GameState state = makeMinimalState();
    Player& w = state.getPlayer(1);                 // "wardancer" po blitzu
    w.position = {10, 7};
    w.usedBlitz = true;
    w.hasMoved = true;
    w.movementRemaining = 4;
    Player& d = state.getPlayer(12);                // srazeny obrance -- zadna zona
    d.position = {12, 7};
    d.state = PlayerState::PRONE;
    Player& e = state.getPlayer(13);                // rychly souper v dalce
    e.id = 13; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
    e.position = {16, 7}; e.stats = {6, 3, 3, 8}; e.movementRemaining = 6;
    state.ball = BallState::carried({16, 7}, 13);
    ASSERT_EQ(countTacklezones(state, w.position, TeamSide::HOME), 0) << "fixtura: blitzujici je v zone";

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    const Macro* cover = nullptr;
    for (const auto& m : macros)
        if (m.type == MacroType::REPOSITION && m.playerId == 1) cover = &m;
    ASSERT_NE(cover, nullptr) << "nevystavenemu blitzujicimu se nenabidl ustup do kryti";
    EXPECT_EQ(countTacklezones(state, cover->targetPos, TeamSide::HOME), 0);
    // x = 6: souper z (16,7) na nej s MA 6 + 2 GFI nedosahne; lezici z (12,7)
    // ano (MA 6 - 3 za vstani + 2 = 5). x = 7 uz ohrozuji oba.
    EXPECT_EQ(cover->targetPos.x, 6) << "vybral pole, na ktere dosahne vic soupera";
}

// P71 (30.09.2026), uzivatel: "blood lust -- priorita je dostat se vedle tralla".
TEST(MacroActions, P71AHungryVampireIsOfferedOnlyTheWalkToAThrall) {
    GameState state = makeMinimalState();
    Player& v = state.getPlayer(1);
    v.skills.add(SkillName::Bloodlust);
    v.bloodlustHungry = true;
    v.hasMoved = true;
    v.movementRemaining = 4;
    state.currentActivationId = 1;
    Player& t = state.getPlayer(2);                 // Thrall o 5 poli dal
    t.id = 2; t.teamSide = TeamSide::HOME; t.state = PlayerState::STANDING;
    t.position = {10, 2}; t.stats = {6, 3, 3, 8}; t.movementRemaining = 6;

    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    int others = 0;
    const Macro* walk = nullptr;
    for (const auto& m : macros) {
        if (m.type == MacroType::END_TURN) continue;
        if (m.type == MacroType::REPOSITION && m.playerId == 1) walk = &m; else ++others;
    }
    ASSERT_NE(walk, nullptr) << "hladovy upir nedostal cestu k Thrallovi";
    EXPECT_EQ(others, 0) << "hladovy upir bez Thralla ma mit JEN cestu k nemu";
    EXPECT_EQ(walk->targetPos.distanceTo(t.position), 1);
    EXPECT_EQ(walk->gfiAllowance, 0) << "4 pole na MA 4 nepotrebuji GFI";
}

// Upír, který už jednou šel přes GFI (MA −1), má zbývající dosah jen 1 pole (2 GFI − 1). Pole vedle Thralla
// je o 2 dál ⇒ cesta se nenabídne; dřív se dosah počítal z MA oříznutého na 0 (= 2 pole).
TEST(MacroActions, P71VampirePastGfiDoesNotOverreachToTheThrall) {
    GameState state = makeMinimalState();
    Player& v = state.getPlayer(1);                 // na (10,7)
    v.skills.add(SkillName::Bloodlust);
    v.bloodlustHungry = true;
    v.hasMoved = true;
    state.currentActivationId = 1;
    Player& t = state.getPlayer(2);
    t.id = 2; t.teamSide = TeamSide::HOME; t.state = PlayerState::STANDING;
    t.position = {13, 7}; t.stats = {6, 3, 3, 8}; t.movementRemaining = 6;   // nejbližší pole vedle: (12,x), 2 daleko
    auto walkOffered = [&](int mr) {
        v.movementRemaining = static_cast<int8_t>(mr);
        std::vector<Macro> macros;
        getAvailableMacros(state, macros);
        for (const auto& m : macros)
            if (m.type == MacroType::REPOSITION && m.playerId == 1 && m.targetPos.distanceTo(t.position) == 1) return true;
        return false;
    };
    EXPECT_TRUE(walkOffered(0)) << "pozitivní kontrola: s MA 0 zbývají 2 GFI = 2 pole";
    EXPECT_FALSE(walkOffered(-1)) << "po jedné GFI zbývá 1 pole — na pole vedle Thralla nedosáhne";
}

// Upír se Sprintem a MA 0: pole vedle Thralla o 3 dál je na tři GFI (ř. 8487-8490) ⇒ povolené GFI 3, ne 2.
TEST(MacroActions, P71SprintingVampireGetsThreeGfiToTheThrall) {
    GameState state = makeMinimalState();
    Player& v = state.getPlayer(1);                 // na (10,7)
    v.skills.add(SkillName::Bloodlust);
    v.skills.add(SkillName::Sprint);
    v.bloodlustHungry = true;
    v.hasMoved = true;
    v.movementRemaining = 0;
    state.currentActivationId = 1;
    Player& t = state.getPlayer(2);
    t.id = 2; t.teamSide = TeamSide::HOME; t.state = PlayerState::STANDING;
    t.position = {14, 7}; t.stats = {6, 3, 3, 8}; t.movementRemaining = 6;   // nejbližší pole vedle: (13,x), 3 daleko
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    const Macro* walk = nullptr;
    for (const auto& m : macros)
        if (m.type == MacroType::REPOSITION && m.playerId == 1) walk = &m;
    ASSERT_NE(walk, nullptr) << "pozitivní kontrola: se Sprintem dosáhne";
    EXPECT_EQ(walk->targetPos.distanceTo(v.position), 3);
    EXPECT_EQ(walk->gfiAllowance, 3);
}

// Riziko SCORE ve vstupu sítě (vlastnost 13): po jedné GFI (MA −1) je pole do endzóny o 1 dál právě
// jedna GFI, ne dvě.
TEST(MacroActions, ScoreRiskFeatureCountsGfiFromTheRemainingMove) {
    GameState state = makeMinimalState();          // aktivní HOME, endzóna x = 25
    Player& p = state.getPlayer(1);
    p.position = {24, 7};
    state.ball = BallState::carried(p.position, 1);
    const Macro score{MacroType::SCORE, 1, -1, {-1, -1}};
    float f[NUM_ACTION_FEATURES];
    p.movementRemaining = 0;
    extractMacroFeatures(state, score, f);
    EXPECT_NEAR(f[13], 0.17f, 1e-6) << "pozitivní kontrola: MA 0, jedno pole ⇒ jedna GFI";
    p.movementRemaining = -1;
    extractMacroFeatures(state, score, f);
    EXPECT_NEAR(f[13], 0.17f, 1e-6) << "MA −1 (po jedné GFI), jedno pole ⇒ pořád jedna GFI";
}

// ---------------------------------------------------------------------------
// P149 (06.10.2026): strop na úhyb — makra BLITZ a REPOSITION nevedou přes úhyb
// na 4+ a horší. Výjimky: poslední aktivace tahu; míč v posledním kole poločasu.
// Úhyb: 7 − AG − 1 (+1 za každou zónu na cílovém poli), ř. pravidel o Dodge;
// AG2 do volného pole = 4+, AG3 do volného pole = 3+.
// ---------------------------------------------------------------------------
namespace {

// HOME 1 stojí na (10,7) v zóně AWAY 13 na (11,8); AWAY 12 daleko; HOME 2 ještě nehrál.
GameState makeDodgeCapState(int moverAgility) {
    GameState state = makeMinimalState();
    Player& p1 = state.getPlayer(1);
    p1.stats = {5, 3, static_cast<int8_t>(moverAgility), 9};
    p1.movementRemaining = 5;

    Player& mate = state.getPlayer(2);
    mate.id = 2;
    mate.teamSide = TeamSide::HOME;
    mate.state = PlayerState::STANDING;
    mate.position = {3, 3};
    mate.stats = {4, 3, 2, 9};
    mate.movementRemaining = 4;

    Player& marker = state.getPlayer(13);
    marker.id = 13;
    marker.teamSide = TeamSide::AWAY;
    marker.state = PlayerState::STANDING;
    marker.position = {11, 8};
    marker.stats = {6, 3, 3, 8};
    marker.movementRemaining = 6;

    state.getPlayer(12).position = {22, 11};
    state.ball = BallState::carried({22, 11}, 12);
    return state;
}

struct DodgeCapOff {   // vypne strop jen na dobu testu
    DodgeCapOff() { setDodgeCapEnabled(false); }
    ~DodgeCapOff() { setDodgeCapEnabled(true); }
};

}  // namespace

TEST(DodgeCap, RepositionDoesNotDodgeOnFourPlus) {
    Macro away{MacroType::REPOSITION, 1, -1, {10, 3}};
    {
        GameState state = makeDodgeCapState(2);   // AG2: odchod ze zóny = 4+
        DiceRoller dice(42);
        auto result = greedyExpandMacro(state, away, dice);
        EXPECT_TRUE(result.actions.empty());
        EXPECT_FALSE(result.turnover);
        EXPECT_EQ(state.getPlayer(1).position, (Position{10, 7}));
    }
    {   // pozitivní kontrola: bez stropu táž pozice úhyb hraje
        DodgeCapOff off;
        GameState state = makeDodgeCapState(2);
        DiceRoller dice(42);
        auto result = greedyExpandMacro(state, away, dice);
        EXPECT_FALSE(result.actions.empty());
    }
}

TEST(DodgeCap, RepositionStillDodgesOnThreePlus) {
    GameState state = makeDodgeCapState(3);       // AG3: odchod ze zóny do volného pole = 3+
    DiceRoller dice(42);
    Macro away{MacroType::REPOSITION, 1, -1, {10, 3}};
    auto result = greedyExpandMacro(state, away, dice);
    EXPECT_FALSE(result.actions.empty());
}

TEST(DodgeCap, LastActivationOfTheTurnMayDodge) {
    GameState state = makeDodgeCapState(2);
    state.getPlayer(2).hasActed = true;           // nikdo další už nehraje ⇒ neúspěch nic nestojí
    DiceRoller dice(42);
    Macro away{MacroType::REPOSITION, 1, -1, {10, 3}};
    auto result = greedyExpandMacro(state, away, dice);
    EXPECT_FALSE(result.actions.empty());
}

TEST(DodgeCap, RepositionStopsInTheMiddleOfOneWalk) {
    // Řada soupeřů na x=11 (y = 1, 4, 7, 10, 13) kryje zónami celý pás x = 10..12 přes šířku
    // hřiště — obejít nejde. AG2 jde z (7,6) na (14,6). Dřív do pásu vešel zdarma a strop úhybu ho
    // zastavil na x=10. P211e (15.10.2026, uživatel: „1 i 2 oprav — pro všechny hráče“): přesun do
    // cizí tacklezony cestou nevstoupí vůbec ⇒ skončí před pásem, na x=9, se stropem i bez něj.
    auto position = [] {
        GameState state = makeDodgeCapState(2);
        Player& p1 = state.getPlayer(1);
        p1.position = {7, 6};
        p1.stats.movement = 7;
        p1.movementRemaining = 7;
        const int ys[] = {1, 4, 7, 10, 13};
        for (int i = 0; i < 5; ++i) {
            Player& e = state.getPlayer(13 + i);
            e.id = 13 + i;
            e.teamSide = TeamSide::AWAY;
            e.state = PlayerState::STANDING;
            e.position = {11, static_cast<int8_t>(ys[i])};
            e.stats = {6, 3, 3, 8};
            e.movementRemaining = 6;
        }
        return state;
    };
    const Macro across{MacroType::REPOSITION, 1, -1, {14, 6}};
    {
        GameState state = position();
        DiceRoller dice(42);
        auto result = greedyExpandMacro(state, across, dice);
        EXPECT_FALSE(result.turnover);
        EXPECT_FALSE(result.actions.empty());                    // část cesty ušel
        EXPECT_GT(state.getPlayer(1).position.x, 7);
        EXPECT_EQ(state.getPlayer(1).position.x, 9);             // před pásem zón (P211e)
    }
    {   // bez stropu úhybu totéž — do kontaktu nevede strop, ale P211e
        DodgeCapOff off;
        GameState state = position();
        DiceRoller dice(42);
        auto result = greedyExpandMacro(state, across, dice);
        EXPECT_FALSE(result.turnover);
        EXPECT_EQ(state.getPlayer(1).position.x, 9);
    }
}

TEST(DodgeCap, PickupDoesNotDodgeOnFourPlus) {
    // Uživatel 06.10.: „úhyby při zvedání míče mají mít také strop“. AG2 v zóně, míč tři pole
    // opodál: cesta k němu začíná úhybem na 4+.
    auto position = [](int turn) {
        GameState state = makeDodgeCapState(2);
        state.homeTeam.turnNumber = turn;
        state.ball = BallState::onGround({10, 4});
        return state;
    };
    const Macro pickup{MacroType::PICKUP, 1, -1, {10, 4}};
    {
        GameState state = position(3);
        DiceRoller dice(42);
        auto result = greedyExpandMacro(state, pickup, dice);
        EXPECT_TRUE(result.actions.empty());
        EXPECT_FALSE(result.turnover);
    }
    {   // pozitivní kontrola: bez stropu k míči jde
        DodgeCapOff off;
        GameState state = position(3);
        DiceRoller dice(42);
        EXPECT_FALSE(greedyExpandMacro(state, pickup, dice).actions.empty());
    }
    {   // výjimka: poslední kolo poločasu, jde o míč
        GameState state = position(8);
        DiceRoller dice(42);
        EXPECT_FALSE(greedyExpandMacro(state, pickup, dice).actions.empty());
    }
}

TEST(DodgeCap, LastActivationCountsATeammateWhoJustMoved) {
    // Spoluhráč 2 opravdu odehraje přesun (hasMoved, ale hasActed se mu uzavře až akcí dalšího
    // hráče). Hráč 1 je pak skutečně poslední ⇒ výjimka platí a úhyb na 4+ smí zkusit.
    GameState state = makeDodgeCapState(2);
    DiceRoller dice(42);
    auto mateMove = greedyExpandMacro(state, Macro{MacroType::REPOSITION, 2, -1, {5, 3}}, dice);
    ASSERT_FALSE(mateMove.actions.empty());
    ASSERT_FALSE(state.getPlayer(2).hasActed);                   // předpoklad testu: stav po skutečném přesunu
    auto result = greedyExpandMacro(state, Macro{MacroType::REPOSITION, 1, -1, {10, 3}}, dice);
    EXPECT_FALSE(result.actions.empty());
}

TEST(DodgeCap, BlitzTakesTheNextCandidateWhenTheBestIsCapped) {
    // Hráč 1 (v zóně 13) by na cíl 12 musel přes úhyb; hráč 2 stojí volně o dvě pole od cíle.
    GameState state = makeDodgeCapState(2);
    state.getPlayer(12).position = {12, 5};
    state.ball = BallState::carried({12, 5}, 12);
    state.getPlayer(2).position = {12, 2};
    DiceRoller dice(42);
    auto result = greedyExpandMacro(state, Macro{MacroType::BLITZ, -1, 12, {-1, -1}}, dice);
    ASSERT_FALSE(result.actions.empty());
    EXPECT_EQ(result.actions[0].playerId, 2);
}

TEST(DodgeCap, CarrierMayDodgeInTheLastTurnOfTheHalf) {
    // Výjimka „jde o míč v posledním kole“ platí i pro samotného nosiče (review M1).
    auto position = [](int turn) {
        GameState state = makeDodgeCapState(2);
        state.homeTeam.turnNumber = turn;
        state.ball = BallState::carried({10, 7}, 1);
        return state;
    };
    const Macro away{MacroType::REPOSITION, 1, -1, {10, 3}};
    {
        GameState state = position(8);
        DiceRoller dice(42);
        EXPECT_FALSE(greedyExpandMacro(state, away, dice).actions.empty());
    }
    {   // v jiném kole strop platí i pro nosiče
        GameState state = position(3);
        DiceRoller dice(42);
        EXPECT_TRUE(greedyExpandMacro(state, away, dice).actions.empty());
    }
}

// Náhodná pozice pro doběh blitzu: blitzující 1 (HOME, náhodně Dodge, Break Tackle, ležící),
// cíl 12 (AWAY) aspoň dvě pole daleko, 1–7 soupeřů (někteří s Tackle), 0–4 spoluhráči, míč u
// spoluhráče nebo u cíle (sestavil reviewer 06.10.). Vrací false, když se cíl nepodařilo umístit.
struct SixDice : DiceRollerBase {
    int rollD6() override { return 6; }
    int rollD8() override { return 1; }
};
static bool randomBlitzBoard(std::mt19937& rng, GameState& s, Position& tp) {
    auto R = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };
    s = GameState{};
    s.phase = GamePhase::PLAY; s.activeTeam = TeamSide::HOME; s.half = 1;
    s.homeTeam.turnNumber = 3; s.weather = Weather::NICE;
    Position c{static_cast<int8_t>(R(6, 19)), static_cast<int8_t>(R(4, 10))};
    auto place = [&](int id, TeamSide side, Position pos) -> Player* {
        if (!pos.isOnPitch() || s.getPlayerAtPosition(pos)) return nullptr;
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
        p.position = pos; p.stats = {6, 3, 3, 8}; p.movementRemaining = 6;
        return &p;
    };
    Player* b = place(1, TeamSide::HOME, c);
    b->stats = {static_cast<int8_t>(R(4, 8)), static_cast<int8_t>(R(2, 5)), static_cast<int8_t>(R(2, 4)), 8};
    b->movementRemaining = b->stats.movement;
    if (R(0, 1)) b->skills.add(SkillName::Dodge);
    if (R(0, 1)) b->skills.add(SkillName::BreakTackle);
    if (R(0, 3) == 0) b->state = PlayerState::PRONE;
    tp = {-1, -1};
    Player* t = nullptr;
    for (int k = 0; k < 50 && !t; ++k) {
        tp = {static_cast<int8_t>(c.x + R(-5, 5)), static_cast<int8_t>(c.y + R(-4, 4))};
        if (tp.distanceTo(c) >= 2) t = place(12, TeamSide::AWAY, tp);
    }
    if (!t) return false;
    const int na = R(1, 7);
    for (int i = 0; i < na; ++i) {
        Player* a = place(13 + i, TeamSide::AWAY,
                          {static_cast<int8_t>(c.x + R(-5, 5)), static_cast<int8_t>(c.y + R(-4, 4))});
        if (a && R(0, 5) == 0) a->skills.add(SkillName::Tackle);
    }
    const int nh = R(0, 4);
    for (int i = 0; i < nh; ++i) {
        place(2 + i, TeamSide::HOME,
              {static_cast<int8_t>(c.x + R(-5, 5)), static_cast<int8_t>(c.y + R(-4, 4))});
    }
    if (R(0, 1) && s.getPlayer(2).isOnPitch()) s.ball = BallState::carried(s.getPlayer(2).position, 2);
    else s.ball = BallState::carried(tp, 12);
    return true;
}

// Jeden test na místě, kudy prochází všechno: předpověď stropu proti SKUTEČNÉ chůzi blitzu
// (smyčka hry: nextStepTowardAdjacent + resolveMoveStep, všechny hody 6). Náhodné pozice
// s Dodge, Break Tackle, Tackle, ležícím blitzujícím a vlastním nosičem (sestavil reviewer
// 06.10.; první verze dotazu tu měla 337 úniků z 30 000).
// P157a (25.11.2026): hra jde doběhem se stropem (`setBlitzDodgeCap` → `nextStepTowardAdjacent(…, cap)`), dotaz
// přehrává totéž. Chůze se stropem úhyb 4+ nehodí nikdy; „dojde / nedojde“ se s dotazem shoduje. Pozitivní kontrola:
// doběhy, které by bez stropu hodily úhyb 4+, a se stropem k cíli dojdou obchůzkou (dřív blitzující vypadl).
TEST(DodgeCap, BlitzPredictionMatchesTheRealWalk) {
    std::mt19937 rng(12345);
    int checked = 0, uncappedRisky = 0, detours = 0, leaks = 0, falseBlocks = 0, reachMismatch = 0;
    for (int it = 0; it < 2500; ++it) {
        GameState s;
        Position tp;
        if (!randomBlitzBoard(rng, s, tp)) continue;
        const Player* b = &s.getPlayer(1);

        bool predReaches = true;
        const bool predHit = blitzApproachHitsDodgeCap(s, *b, tp, 4, &predReaches);

        GameState w = s.clone();
        SixDice dice;
        Player& wb = w.getPlayer(1);
        if (wb.state == PlayerState::PRONE) {
            if (!resolveStandUp(w, 1, dice, nullptr).success) continue;
        }
        // Bez stropu: hodila by chůze úhyb 4+? (stará hra)
        bool risky = false;
        {
            GameState u = w.clone();
            Player& ub = u.getPlayer(1);
            for (int g = 0; g < 30 && ub.position.distanceTo(tp) > 1; ++g) {
                Position nx;
                if (!nextStepTowardAdjacent(u, ub, tp, nx)) break;
                if (countTacklezones(u, ub.position, ub.teamSide) > 0 &&
                    calculateDodgeTarget(u, ub, nx, ub.position) >= 4) { risky = true; break; }
                const Position before = ub.position;
                auto r = resolveMoveStep(u, 1, nx, dice, nullptr);
                if (!r.success || ub.position == before || ub.state != PlayerState::STANDING) break;
            }
        }
        int real = 0, guard = 0;
        bool reached = true;
        while (wb.position.distanceTo(tp) > 1) {
            Position nx;
            if (!nextStepTowardAdjacent(w, wb, tp, nx, 4) || ++guard > 30) { reached = false; break; }
            if (countTacklezones(w, wb.position, wb.teamSide) > 0) {
                real = std::max(real, calculateDodgeTarget(w, wb, nx, wb.position));
            }
            if (real >= 4) break;
            const Position before = wb.position;
            auto r = resolveMoveStep(w, 1, nx, dice, nullptr);
            if (!r.success || wb.position == before || wb.state != PlayerState::STANDING) { reached = false; break; }
        }
        ++checked;
        if (risky) { ++uncappedRisky; if (reached) ++detours; }
        if (real >= 4) ++leaks;
        else if (predHit) ++falseBlocks;
        else if (predReaches != reached) ++reachMismatch;
    }
    EXPECT_GT(checked, 1500);
    EXPECT_GT(uncappedRisky, 100);           // pozitivní kontrola: bez stropu vzorek rizikové doběhy obsahuje
    EXPECT_GT(detours, 10);                  // P157a (naměřeno 18): část z nich se stropem dojde obchůzkou
    EXPECT_EQ(leaks, 0);                     // chůze se stropem úhyb 4+ a horší nehodí
    EXPECT_EQ(falseBlocks, 0);               // dotaz nehlásí úhyb, který chůze nehodí
    EXPECT_EQ(reachMismatch, 0);             // „dojde / nedojde“ se shoduje s chůzí
}

// P157a/b (uživatel 25.11.2026: „1 ano, 2 ano“): chůze (`nextStepToward`) se stropem 4 na náhodných pozicích
// úhyb 4+ nehodí nikdy, a když k cíli nedojde, nekončí v zóně soupeře (pokud se vůbec pohnula). Pozitivní
// kontrola: bez stropu tytéž chůze úhyb 4+ hází a v zóně končí.
TEST(DodgeCap, P157WalkNeverDodgesFourPlusAndStopsOutsideZones) {
    std::mt19937 rng(777);
    int walks = 0, risky = 0, leaks = 0, inZoneOld = 0, inZoneNew = 0;
    for (int it = 0; it < 2500; ++it) {
        GameState s;
        Position tp;
        if (!randomBlitzBoard(rng, s, tp)) continue;
        Player& b0 = s.getPlayer(1);
        if (b0.state == PlayerState::PRONE) continue;
        s.getPlayer(12).position = {-1, -1};          // cíl = volné pole (chůze, ne blitz)
        if (s.ball.isHeld && s.ball.carrierId == 12) s.ball = BallState::onGround({0, 0});
        for (int mode : {0, 1, 2}) {   // 0 bez stropu, 1 strop bez (b), 2 strop s (b)
            const int cap = mode == 0 ? 0 : 4;
            GameState w = s.clone();
            Player& wb = w.getPlayer(1);
            const Position start = wb.position;
            SixDice dice;
            bool dodged4 = false;
            for (int g = 0; g < 20 && wb.position != tp; ++g) {
                Position nx;
                const int budget = wb.movementRemaining + 2;
                if (budget <= 0 || !nextStepToward(w, wb, tp, budget, Position{-1, -1}, nx, cap, mode == 2)) break;
                if (countTacklezones(w, wb.position, wb.teamSide) > 0 &&
                    calculateDodgeTarget(w, wb, nx, wb.position) >= 4) dodged4 = true;
                const Position before = wb.position;
                auto r = resolveMoveStep(w, 1, nx, dice, nullptr);
                if (!r.success || wb.position == before || wb.state != PlayerState::STANDING) break;
            }
            const bool endInZone = wb.position != tp && wb.position != start &&
                                   countTacklezones(w, wb.position, wb.teamSide) > 0;
            if (mode == 0) { ++walks; if (dodged4) ++risky; }
            else if (mode == 1) { if (endInZone) ++inZoneOld; }
            else { if (dodged4) ++leaks; if (endInZone) ++inZoneNew; }
        }
    }
    EXPECT_GT(walks, 1500);
    EXPECT_GT(risky, 100);       // pozitivní kontrola
    EXPECT_GT(inZoneOld, 20);    // pozitivní kontrola (b): strop bez (b) v zóně končí
    EXPECT_EQ(leaks, 0);
    EXPECT_EQ(inZoneNew, 0);
}

// P157c (uživatel 25.11.: „3 ano“): tah, ve kterém strop vyřadí všechny cíle blitzu, se započte. Hráč 1 (AG2, v zóně 13)
// by na cíl 12 musel přes úhyb 5+, nikdo jiný nedosáhne. Pozitivní kontrola: blitzující volně ⇒ nabídka je, čítač 0.
TEST(DodgeCap, P157BlitzLostToTheCapIsCounted) {
    auto position = [](bool free) {
        GameState state = makeDodgeCapState(2);
        state.getPlayer(12).position = {12, 5};
        state.ball = BallState::onGround({20, 1});
        state.getPlayer(2).position = {1, 14};        // spoluhráč daleko
        state.getPlayer(13).stats.strength = 7;        // blitz na souseda 13: 3 kostky volí on (P227) ⇒ jen cíl 12
        if (free) state.getPlayer(13).position = {20, 12};
        return state;
    };
    long c[3];
    takeDodgeCapStops(c);
    auto blitzes = [](const std::vector<Macro>& ms) {
        return std::count_if(ms.begin(), ms.end(), [](const Macro& m) { return m.type == MacroType::BLITZ; });
    };
    {
        std::vector<Macro> ms;
        getAvailableMacros(position(false), ms, true);
        takeDodgeCapStops(c);
        EXPECT_EQ(blitzes(ms), 0);
        EXPECT_GE(c[2], 1);
    }
    {
        std::vector<Macro> ms;
        getAvailableMacros(position(true), ms, true);
        takeDodgeCapStops(c);
        EXPECT_GE(blitzes(ms), 1);
        EXPECT_EQ(c[2], 0);
    }
}

// P227 review H1 (23.10.2026): pole dopadu, ze kterého P227 počítá kostky bloku, proti SKUTEČNÉ
// chůzi blitzu (všechny hody 6, takže každý úhyb projde a Break Tackle se spotřebuje jako ve hře).
// 15.12.2026 (Break Tackle se volí až po hodu, jen když obrátí): plánovač dál počítá s Break Tackle utraceným na
// prvním úhybu, kde platí (opatrně: šance toho úhybu přesná, další úhyby bez něj). Skutečná chůze proto na krok
// s takovým úhybem hází přesně cíl se Sílou (projde jen s Break Tackle ⇒ spotřebuje se), jinak 6.
// Dřív `blitzLandingSquare` Break Tackle nespotřebovávala a po prvním úhybu hledala cestu, jako by
// ho měl blitzující pořád — předpověděný dopad se pak lišil od skutečného.
TEST(DodgeCap, BlitzLandingMatchesTheRealWalk) {
    std::mt19937 rng(777);
    int checked = 0, withBreakTackleDodge = 0, mismatches = 0, surfWalks = 0;
    for (int it = 0; it < 4000; ++it) {
        GameState s;
        Position tp;
        if (!randomBlitzBoard(rng, s, tp)) continue;
        Position predicted;
        const bool predReaches = blitzLandingSquare(s, s.getPlayer(1), tp, predicted);

        GameState w = s.clone();
        struct StepDice : DiceRollerBase {
            int val = 6;
            int rollD6() override { return val; }
            int rollD8() override { return 1; }
        } dice;
        Player& wb = w.getPlayer(1);
        if (wb.state == PlayerState::PRONE && !resolveStandUp(w, 1, dice, nullptr).success) continue;
        bool reached = true, btDodge = false;
        // P379: chůze hry (action_resolver.cpp) jde napřed na pole rány do davu, je-li (`surfBlitzSquare`)
        Position surf;
        const bool toSurf = surfBlitzSquare(w, wb, tp, 0, surf);
        if (toSurf) ++surfWalks;
        for (int guard = 0; wb.position.distanceTo(tp) > 1; ++guard) {
            Position nx;
            const bool surfStep = toSurf && wb.position != surf &&
                                  nextStepToward(w, wb, surf, wb.movementRemaining + maxGfiSquares(wb), Position{-1, -1}, nx);
            if (!surfStep && (guard > 30 || !nextStepTowardAdjacent(w, wb, tp, nx))) { reached = false; break; }
            const bool btBefore = wb.breakTackleUsedThisTurn;
            const Position before = wb.position;
            dice.val = countTacklezones(w, wb.position, wb.teamSide) > 0 && breakTackleApplies(wb)
                           ? calculateDodgeTarget(w, wb, nx, wb.position, true, true) : 6;
            auto r = resolveMoveStep(w, 1, nx, dice, nullptr);
            if (!r.success || wb.position == before || wb.state != PlayerState::STANDING) { reached = false; break; }
            if (!btBefore && wb.breakTackleUsedThisTurn) btDodge = true;
        }
        // Kontrola 19.12.2026 (nález 1): „došel“ = hra ještě hodí blok — blok v blitzu stojí pole (ř. 550), bez pohybu i GFI
        //   ho nehodí; přehrání doběhu teď hlásí dosah jen tehdy.
        if (reached && wb.movementRemaining + maxGfiSquares(wb) < 1) reached = false;
        ++checked;
        if (btDodge) ++withBreakTackleDodge;
        if (predReaches != reached || (reached && predicted != wb.position)) ++mismatches;
    }
    EXPECT_GT(checked, 2500);
    EXPECT_GT(withBreakTackleDodge, 100);    // pozitivní kontrola: doběhy, kde se Break Tackle spotřebuje
    EXPECT_GT(surfWalks, 0);                 // P379: doběhy přes pole rány do davu jsou v náhodných pozicích
    EXPECT_EQ(mismatches, 0);                // předpověď dopadu = skutečné pole, odkud hra blokuje
}

// Review P227 26.10.2026: přehrání doběhu neodečítalo krok pod nulu (`if (movementRemaining > 0)`),
// hra ale při GFI jde do záporu (move_handler.cpp) — rozpočet GFI tak v přehrání zůstával celý.
// Stejné pozice jako výš, jen blitzující má Sprint (3 GFI) a na začátku málo pohybu (0–2): se dvěma GFI
// doběh skončí dřív, než pohyb klesne pod nulu, takže se vada ukáže jen se Sprintem.
TEST(DodgeCap, BlitzLandingMatchesTheRealWalkThroughGfi) {
    std::mt19937 rng(4242);
    int checked = 0, withGfi = 0, mismatches = 0;
    for (int it = 0; it < 6000; ++it) {
        GameState s;
        Position tp;
        if (!randomBlitzBoard(rng, s, tp)) continue;
        Player& b = s.getPlayer(1);
        b.state = PlayerState::STANDING;
        b.skills.add(SkillName::Sprint);     // 3 GFI: jen tak může pohyb klesnout pod nulu a doběh ještě pokračovat
        b.movementRemaining = static_cast<int8_t>(std::uniform_int_distribution<int>(0, 2)(rng));
        Position predicted;
        const bool predReaches = blitzLandingSquare(s, b, tp, predicted);

        GameState w = s.clone();
        struct StepDice : DiceRollerBase {   // jako výš: Break Tackle se po hodu spotřebuje tam, kde s ním plánovač počítá
            int val = 6;
            int rollD6() override { return val; }
            int rollD8() override { return 1; }
        } dice;
        Player& wb = w.getPlayer(1);
        bool reached = true;
        Position surf;   // P379: jako výš
        const bool toSurf = surfBlitzSquare(w, wb, tp, 0, surf);
        for (int guard = 0; wb.position.distanceTo(tp) > 1; ++guard) {
            Position nx;
            const bool surfStep = toSurf && wb.position != surf &&
                                  nextStepToward(w, wb, surf, wb.movementRemaining + maxGfiSquares(wb), Position{-1, -1}, nx);
            if (!surfStep && (guard > 30 || !nextStepTowardAdjacent(w, wb, tp, nx))) { reached = false; break; }
            const Position before = wb.position;
            dice.val = countTacklezones(w, wb.position, wb.teamSide) > 0 && breakTackleApplies(wb)
                           ? calculateDodgeTarget(w, wb, nx, wb.position, true, true) : 6;
            auto r = resolveMoveStep(w, 1, nx, dice, nullptr);
            if (!r.success || wb.position == before || wb.state != PlayerState::STANDING) { reached = false; break; }
        }
        // Kontrola 19.12.2026 (nález 1): „došel“ = hra ještě hodí blok — blok v blitzu stojí pole (ř. 550), bez pohybu i GFI
        //   ho nehodí; přehrání doběhu teď hlásí dosah jen tehdy.
        if (reached && wb.movementRemaining + maxGfiSquares(wb) < 1) reached = false;
        ++checked;
        if (reached && wb.movementRemaining < -1) ++withGfi;   // aspoň dvě GFI
        if (predReaches != reached || (reached && predicted != wb.position)) ++mismatches;
    }
    EXPECT_GT(checked, 4000);
    // Pozitivní kontrola míří na kategorii vady: na starém kódu bylo 21 z 25 rozdílů právě v doběhu, který
    // došel přes dvě GFI (pak přehrání s rozpočtem oříznutým na 0 zvolilo jinou cestu a jiné pole dopadu).
    EXPECT_GT(withGfi, 200);
    EXPECT_EQ(mismatches, 0);
}

TEST(DodgeCap, BlitzThroughFourPlusDodgeIsNotPlayed) {
    // Blitzující AG2 stojí v zóně 13; cíl 12 je o dvě pole dál ⇒ doběh začíná úhybem ze zóny
    // na pole vedle cíle (AG2: 5+). Hlídá se VÝBĚR blitzujícího: makro BLITZ na ten cíl se nerozbalí do žádné akce.
    // ⭐ 5.11.2026 P249f (uživatel: „jestliže je riziko přes třetinu, AI šanci zahodí, ale člověk se po ní vrhne — uprav,
    //   ať i AI bere i tyto šance“): na SOUPEŘOVA NOSIČE strop neplatí nikdy (dřív jen v posledním kole). Strop se proto
    //   hlídá na cíli, který míč NEMÁ; výjimka „poslední kolo“ s vypnutým P249f.
    auto position = [](bool carrier) {
        GameState state = makeDodgeCapState(2);
        state.getPlayer(12).position = {12, 5};
        state.ball = carrier ? BallState::carried({12, 5}, 12) : BallState::onGround({20, 1});
        return state;
    };
    const Macro blitzFar{MacroType::BLITZ, -1, 12, {-1, -1}};
    {
        GameState state = position(false);
        DiceRoller dice(42);
        EXPECT_TRUE(greedyExpandMacro(state, blitzFar, dice).actions.empty()) << "cíl bez míče: strop platí";
    }
    {   // soused: žádný doběh, žádný úhyb ⇒ blitz se hraje dál
        GameState state = position(false);
        DiceRoller dice(42);
        EXPECT_FALSE(greedyExpandMacro(state, Macro{MacroType::BLITZ, -1, 13, {-1, -1}}, dice).actions.empty());
    }
    {   // pozitivní kontrola: bez stropu se týž blitz zahraje
        DodgeCapOff off;
        GameState state = position(false);
        DiceRoller dice(42);
        EXPECT_FALSE(greedyExpandMacro(state, blitzFar, dice).actions.empty());
    }
    {   // P249f: na soupeřova nosiče i přes úhyb 5+
        GameState state = position(true);
        DiceRoller dice(42);
        EXPECT_FALSE(greedyExpandMacro(state, blitzFar, dice).actions.empty()) << "P249f: nosiče zkusit i s rizikem nad třetinu";
    }
    {   // bez P249f: na nosiče strop platí (jako do 5.11.) …
        setExtraFeaturesOff(kP249fCarrierNoDodgeCap);
        GameState state = position(true);
        DiceRoller dice(42);
        EXPECT_TRUE(greedyExpandMacro(state, blitzFar, dice).actions.empty());
        // … kromě posledního kola poločasu
        state = position(true);
        state.homeTeam.turnNumber = 8;
        EXPECT_FALSE(greedyExpandMacro(state, blitzFar, dice).actions.empty());
        setExtraFeaturesOff(0);
    }
    {   // poslední kolo, ale cíl míč nemá ⇒ strop platí dál
        GameState state = position(true);
        state.homeTeam.turnNumber = 8;
        state.ball = BallState::carried({11, 8}, 13);
        DiceRoller dice(42);
        EXPECT_TRUE(greedyExpandMacro(state, blitzFar, dice).actions.empty());
    }
}

// P165 / P154 (uživatel 08.10.2026): „nosič nesmí dělat nebezpečné věci — blokovat, faulovat, …“
TEST(MacroActions, BallCarrierIsNeverOfferedABlockOrAFoul) {
    auto offer = [](bool carrierIsPlayerOne) {
        GameState state = makeMinimalState();
        // HOME 1 stojí vedle stojícího soupeře 12 a vedle ležícího soupeře 13; HOME 2 opodál
        state.getPlayer(12).position = {11, 7};
        Player& prone = state.getPlayer(13);
        prone.id = 13; prone.teamSide = TeamSide::AWAY; prone.state = PlayerState::PRONE;
        prone.position = {10, 8}; prone.stats = {6, 3, 3, 8};
        Player& mate = state.getPlayer(2);
        mate.id = 2; mate.teamSide = TeamSide::HOME; mate.state = PlayerState::STANDING;
        mate.position = {3, 3}; mate.stats = {6, 3, 3, 8}; mate.movementRemaining = 6;
        mate.hasMoved = true; mate.hasActed = true;   // P162: faul se nabízí jen poslednímu, kdo hraje
        if (carrierIsPlayerOne) state.ball = BallState::carried({10, 7}, 1);
        else state.ball = BallState::carried({3, 3}, 2);
        std::vector<Macro> macros;
        getAvailableMacros(state, macros);
        int byPlayerOne = 0;
        for (const Macro& m : macros) {
            if ((m.type == MacroType::BLOCK || m.type == MacroType::FOUL) && m.playerId == 1) ++byPlayerOne;
        }
        return byPlayerOne;
    };
    EXPECT_EQ(offer(true), 0) << "nosič neblokuje ani nefauluje";
    EXPECT_GT(offer(false), 0) << "pozitivní kontrola: bez míče má tentýž hráč ránu nebo faul v nabídce";
}

// P162 (uživatel 07.10.2026): „faulovat se smí až na konci tahu — je obecné pravidlo“. Dokud má
// hrát ještě někdo jiný, faul v nabídce není; jakmile je fauler poslední, kdo může hrát, je tam.
TEST(MacroActions, FoulIsOfferedOnlyAsTheLastActivationOfTheTurn) {
    auto fouls = [](bool mateAlreadyPlayed) {
        GameState state = makeMinimalState();
        state.getPlayer(12).position = {20, 2};                  // stojící soupeř daleko
        Player& prone = state.getPlayer(13);
        prone.id = 13; prone.teamSide = TeamSide::AWAY; prone.state = PlayerState::PRONE;
        prone.position = {10, 8}; prone.stats = {6, 3, 3, 8};    // leží vedle HOME 1 na (10,7)
        Player& mate = state.getPlayer(2);
        mate.id = 2; mate.teamSide = TeamSide::HOME; mate.state = PlayerState::STANDING;
        mate.position = {3, 3}; mate.stats = {6, 3, 3, 8}; mate.movementRemaining = 6;
        mate.hasMoved = mateAlreadyPlayed; mate.hasActed = mateAlreadyPlayed;
        std::vector<Macro> macros;
        getAvailableMacros(state, macros);
        int n = 0;
        for (const Macro& m : macros) n += (m.type == MacroType::FOUL);
        return n;
    };
    EXPECT_EQ(fouls(false), 0) << "spoluhráč ještě nehrál ⇒ faul se nenabízí";
    EXPECT_GT(fouls(true), 0) << "fauler je poslední ⇒ faul v nabídce je (pozitivní kontrola)";
}

// ⭐ P196 (15.10.2026): NABÍDKA = JEN PROVEDITELNÉ. Makro, které rozbalení odmítne (prázdný plán),
//   hledání ocení, jako by se stalo, a když na něj padne volba, tah skončí „no_actions“ — změřeno
//   7,6 % tahů (evidence/p196_20261015). Uživatel 15.10.: „jestliže hráč už jednal a nebyl to začátek
//   blitzu — tak mu nemohl být nabídnut ještě block zvlášť“ (pravidla ř. 675). Chokepoint: v pozicích
//   z náhodných her, i UPROSTŘED aktivace (hráč se pohnul a ještě nedohrál), se každé nabízené makro
//   musí dát rozbalit aspoň na jednu akci. Neprázdnost plánu nezávisí na kostkách: akce se do plánu
//   zapíše dřív, než se hodí (executeAndRecord).
// R11 7.12.2026 (ASan stack-buffer-overflow v riskWeightedDijkstra): hledání při `replayToNode` přehrává větev
//   naslepo s novými kostkami — dřívější makro větve může hráče vyřadit ze hřiště (KO, zranění, dav) a jeho
//   pozdější makro se pak rozbalovalo z pole (-1,-1): hledání cesty zapisovalo mimo pole na zásobníku. Hráč
//   mimo hřiště akci nemá — žádné makro (ne jen SCORE, viz KO test výš) ho nesmí rozehrát.
TEST(MacroActions, MacroOfAPlayerOffThePitchDoesNothing) {
    for (MacroType t : {MacroType::REPOSITION, MacroType::ADVANCE, MacroType::BLOCK, MacroType::BLITZ,
                        MacroType::PICKUP, MacroType::FOUL, MacroType::PASS_ACTION}) {
        GameState state = makeMinimalState();
        Player& p = state.getPlayer(1);
        p.state = PlayerState::KO;
        p.position = {-1, -1};
        const Macro m{t, 1, 12, {12, 7}};
        FixedDiceRoller dice(std::vector<int>(40, 6));
        const auto result = greedyExpandMacro(state, m, dice);
        EXPECT_TRUE(result.actions.empty()) << "makro typu " << static_cast<int>(t) << " rozehrálo hráče mimo hřiště";
        EXPECT_EQ(state.getPlayer(1).position, (Position{-1, -1})) << "typ " << static_cast<int>(t);
    }
}

TEST(MacroActions, EveryOfferedMacroExpandsToAnAction) {
    static const char* names[] = {"SCORE", "ADVANCE", "CAGE", "BLITZ", "BLOCK", "PICKUP", "PASS_ACTION",
                                  "FOUL", "REPOSITION", "END_TURN", "BLITZ_AND_SCORE", "HAND_OFF_SCORE",
                                  "PASS_SCORE", "CHAIN_SCORE", "BOMB", "THROW_TEAM_MATE"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(MacroType::MACRO_COUNT), "");
    // P268 (9.11.2026): + goblini TV1500 (P267), ať chokepoint projde i makra bomby a hodu spoluhráčem
    const char* rosters[][2] = {{"human", "orc"}, {"dwarf", "skaven"}, {"wood-elf", "dwarf"},
                                {"orc", "human"}, {"skaven", "wood-elf"}, {"goblin", "orc"}};
    int failed[static_cast<int>(MacroType::MACRO_COUNT)] = {0};
    int offeredType[static_cast<int>(MacroType::MACRO_COUNT)] = {0};
    int offered = 0, midActivation = 0;
    const long p220Before = p220StopsTotal();
    for (int seed = 1; seed <= 12; ++seed) {
        const auto& rs = rosters[seed % 6];
        GameState state;
        DiceRoller dice(static_cast<uint32_t>(seed));
        setupHalf(state, *getDevelopedRoster(rs[0], 1500), *getDevelopedRoster(rs[1], 1500), TeamSide::AWAY, &dice);
        resolveKickoff(state, dice, nullptr);
        std::mt19937 pick(static_cast<uint32_t>(seed));
        for (int step = 0; step < 120 && state.phase == GamePhase::PLAY; ++step) {
            std::vector<Macro> macros;
            getAvailableMacros(state, macros);
            if (state.currentActivationId > 0 && state.getPlayer(state.currentActivationId).hasMoved &&
                !state.getPlayer(state.currentActivationId).hasActed) ++midActivation;
            for (const Macro& m : macros) {
                if (m.type == MacroType::END_TURN) continue;
                ++offered;
                ++offeredType[static_cast<int>(m.type)];
                GameState trial = state.clone();
                DiceRoller trialDice(static_cast<uint32_t>(seed * 1000 + step));
                if (greedyExpandMacro(trial, m, trialDice).actions.empty()) ++failed[static_cast<int>(m.type)];
            }
            std::vector<Action> actions;
            getAvailableActions(state, actions);
            if (actions.empty()) break;
            // END_TURN jen občas, ať se hraje i uprostřed aktivací
            Action a = actions[pick() % actions.size()];
            if (a.type == ActionType::END_TURN && pick() % 4 != 0) a = actions[pick() % actions.size()];
            executeAction(state, a, dice, nullptr);
        }
    }
    ASSERT_GT(offered, 300) << "pozitivní kontrola: test musí projít dost nabídek";
    ASSERT_GT(midActivation, 20) << "pozitivní kontrola: pozice uprostřed aktivace musí nastat";
    ASSERT_GT(offeredType[static_cast<int>(MacroType::BOMB)], 0) << "pozitivní kontrola: goblini nabídli bombu (P268)";
    // Review P220 (26.10.): invariant musí projít i přes zastavení P220 — vzorek ho musí obsahovat.
    ASSERT_GT(p220StopsTotal() - p220Before, 0) << "pozitivní kontrola: P220 v testu aspoň jednou zastavilo";
    std::string report;
    int total = 0;
    for (int t = 0; t < static_cast<int>(MacroType::MACRO_COUNT); ++t) {
        total += failed[t];
        if (failed[t]) report += std::string(names[t]) + "=" + std::to_string(failed[t]) + " ";
    }
    EXPECT_EQ(total, 0) << "nabídnuto, ale rozbalení dalo prázdný plán (z " << offered << "): " << report;
}

// ⭐ P156 (15.10.2026), uživatel 06.10.: „Blitz se nabízí i na cíl, kam nikdo nedosáhne — tohle jsem
//   už několikrát komentoval, že pomůže Rat Ogrovi se pohnout na 2+ za cenu blitzu.“ Wild Animal
//   (ř. 8666-8669): hod hned po OHLÁŠENÍ akce, +2 u Block / Blitz; na 1-3 se nehne. Blitz je pohyb, ve
//   kterém SMÍ padnout jeden blok (ř. 347-350) — ohlásit ho jde i bez cíle. Engine to neuměl: BLITZ
//   byl jen „dojdi k cíli a blokuj“, takže Rat Ogre kvůli pohybu blitzovat nemohl vůbec.
namespace {
GameState wildAnimalState(bool wildAnimal) {
    GameState state = makeMinimalState();
    Player& ogre = state.getPlayer(1);
    ogre.stats = {6, 5, 1, 9};
    if (wildAnimal) ogre.skills.add(SkillName::WildAnimal);
    state.getPlayer(12).position = {22, 2};   // daleko — blitz na něj nedosáhne
    state.ball = BallState::carried({22, 2}, 12);
    return state;
}
bool offersTargetlessBlitz(const GameState& state, int playerId) {
    std::vector<Action> actions;
    getAvailableActions(state, actions);
    for (const Action& a : actions)
        if (a.type == ActionType::BLITZ && a.playerId == playerId && a.targetId < 0) return true;
    return false;
}
}  // namespace

TEST(MacroActions, P156WildAnimalMayDeclareABlitzWithoutATarget) {
    GameState state = wildAnimalState(true);
    EXPECT_TRUE(offersTargetlessBlitz(state, 1)) << "Rat Ogre má smět ohlásit blitz kvůli pohybu";
    EXPECT_FALSE(offersTargetlessBlitz(wildAnimalState(false), 1))
        << "ostatním se nenabízí — blitz bez rány by jim jen spálil týmový blitz";
    state.homeTeam.blitzUsedThisTurn = true;
    EXPECT_FALSE(offersTargetlessBlitz(state, 1)) << "blitz je jeden za tah";
}

TEST(MacroActions, P156TargetlessBlitzRollsWildAnimalAtTwoPlusThenMoves) {
    {   // přirozená 2 projde (+2 ⇒ 4): ohlášeno, pak smí jít
        GameState state = wildAnimalState(true);
        FixedDiceRoller dice({2});
        executeAction(state, Action{ActionType::BLITZ, 1, -1, state.getPlayer(1).position}, dice, nullptr);
        EXPECT_TRUE(state.homeTeam.blitzUsedThisTurn);
        EXPECT_TRUE(state.getPlayer(1).usedBlitz);
        bool move = false;
        std::vector<Action> actions;
        getAvailableActions(state, actions);
        for (const Action& a : actions) if (a.type == ActionType::MOVE && a.playerId == 1) move = true;
        EXPECT_TRUE(move) << "po ohlášeném blitzu se Rat Ogre smí hýbat";
    }
    {   // přirozená 1 neprojde nikdy: akce propadá, nehne se
        GameState state = wildAnimalState(true);
        FixedDiceRoller dice({1});
        executeAction(state, Action{ActionType::BLITZ, 1, -1, state.getPlayer(1).position}, dice, nullptr);
        std::vector<Action> actions;
        getAvailableActions(state, actions);
        for (const Action& a : actions) EXPECT_FALSE(a.type == ActionType::MOVE && a.playerId == 1);
    }
}

TEST(MacroActions, P156WildAnimalRepositionHasABlitzVariant) {
    GameState state = wildAnimalState(true);
    state.getPlayer(1).position = {3, 3};   // ať má obrana kam ho poslat
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    const Macro* plain = nullptr;
    const Macro* viaBlitz = nullptr;
    for (const Macro& m : macros) {
        if (m.type != MacroType::REPOSITION || m.playerId != 1) continue;
        (m.declareBlitz ? viaBlitz : plain) = &m;
    }
    ASSERT_NE(plain, nullptr) << "pozitivní kontrola: obyčejný přesun (4+) zůstává";
    ASSERT_NE(viaBlitz, nullptr) << "přesun s ohlášeným blitzem (2+) má být v nabídce";
    GameState trial = state.clone();
    FixedDiceRoller dice({3, 3, 3, 3, 3, 3, 3, 3});
    const auto exp = greedyExpandMacro(trial, *viaBlitz, dice);
    ASSERT_FALSE(exp.actions.empty());
    EXPECT_EQ(exp.actions[0].type, ActionType::BLITZ) << "rozbalení napřed ohlásí blitz";
    EXPECT_NE(trial.getPlayer(1).position, (Position{3, 3})) << "s trojkou (+2 = 5) se má pohnout";
}

// P211c (uživatel 15.10.2026: „výpočet doběhne × srazí“). Blitzující se dřív vybíral jen podle
// rizika, že sám spadne — tady má menší riziko hráč, který soupeře srazí hůř, a lepší kandidát musí
// napřed uhnout na 3+ (doběhne ve 2/3).
namespace {
Player& p211cPut(GameState& s, int id, TeamSide side, Position pos, PlayerStats st) {
    Player& p = s.getPlayer(id);
    p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
    p.position = pos; p.stats = st; p.movementRemaining = st.movement;
    p.hasMoved = false; p.hasActed = false;
    return p;
}
// Cíl 12 na (15,7). Kandidát 2 (AG 3) stojí vedle soupeře 13 — musí uhnout na 3+; kandidát 3 volně.
GameState p211cBoard(PlayerStats targetStats, PlayerStats twoStats, PlayerStats threeStats) {
    GameState s = makeMinimalState();
    s.getPlayer(1).position = {2, 2};
    p211cPut(s, 12, TeamSide::AWAY, {15, 7}, targetStats);
    p211cPut(s, 13, TeamSide::AWAY, {11, 11}, {6, 3, 3, 8});
    p211cPut(s, 2, TeamSide::HOME, {11, 10}, twoStats);
    p211cPut(s, 3, TeamSide::HOME, {12, 7}, threeStats);
    s.ball = BallState::carried({2, 2}, 1);
    return s;
}
int p211cBlitzer(GameState s) {
    FixedDiceRoller dice(std::vector<int>(60, 6));
    const MacroExpansionResult r = greedyExpandMacro(s, Macro{MacroType::BLITZ, -1, 12, {-1, -1}}, dice);
    for (const Action& a : r.actions) if (a.type == ActionType::BLITZ) return a.playerId;
    return -1;
}
}  // namespace

// Blitzer (síla 3, Block) proti gutter runnerovi (síla 2, Block) na soupeře se silou 3: runner hází
// 2 kostky, které vybírá soupeř — sám spadne zřídka (Block), srazí ve 1/4; blitzer jednu kostku
// a srazí v 1/2, i po úhybu 3+ (× 2/3) víc.
TEST(MacroActions, P211cBlitzerWhoKnocksDownGoesBeforeASaferRunner) {
    // P219 (agilní blitz jen při šanci srazit × odskočit ≥ 0,5) by tu blitz nenabídl — test hlídá jiné pravidlo
    GameState s = p211cBoard({6, 3, 3, 8}, {7, 3, 3, 8}, {9, 2, 4, 7});
    s.getPlayer(2).skills.add(SkillName::Block);
    s.getPlayer(3).skills.add(SkillName::Block);
    EXPECT_EQ(p211cBlitzer(s), 2) << "blitzuje ten, kdo spíš srazí";
}

// Strip Ball na nosiče: odsun taky vyrazí míč (ř. 8517-8521) ⇒ 5 stěn ze 6 místo 3.
TEST(MacroActions, P211cStripBallGoesForTheBallCarrier) {
    GameState s = p211cBoard({6, 3, 3, 8}, {7, 3, 3, 8}, {7, 3, 3, 8});
    s.ball = BallState::carried({15, 7}, 12);
    s.getPlayer(2).skills.add(SkillName::StripBall);
    EXPECT_EQ(p211cBlitzer(s), 2) << "Strip Ball na nosiče";
}

// Bez Strip Ballu a se stejnou šancí srazit rozhoduje dál menší riziko: volný hráč 3.
TEST(MacroActions, P211cEqualKnockdownFallsBackToLowerRisk) {
    // P219 (agilní blitz jen při šanci srazit × odskočit ≥ 0,5) by tu blitz nenabídl — test hlídá jiné pravidlo
    GameState s = p211cBoard({6, 3, 3, 8}, {7, 3, 3, 8}, {7, 3, 3, 8});
    EXPECT_EQ(p211cBlitzer(s), 3) << "kdo nemusí uhýbat";
}

// Sure Hands ruší Strip Ball (ř. 8543-8546) ⇒ výhoda mizí, rozhoduje riziko.
TEST(MacroActions, P211cStripBallDoesNotCountAgainstSureHands) {
    GameState s = p211cBoard({6, 3, 3, 8}, {7, 3, 3, 8}, {7, 3, 3, 8});
    s.ball = BallState::carried({15, 7}, 12);
    s.getPlayer(12).skills.add(SkillName::SureHands);
    s.getPlayer(2).skills.add(SkillName::StripBall);
    EXPECT_EQ(p211cBlitzer(s), 3);
}

// P211e (uživatel 15.10.2026: „1 i 2 oprav — pro všechny hráče“). Dvě pravidla na místě, kudy prochází
// celá nabídka: (1) v obraně (míč má soupeř) žádný nabídnutý přesun nemíří do cizí tacklezony, leda
// k jejich nosiči (značení, roh jeho klece); (2) přesun skončí v cizí tacklezoně jen na svém cíli —
// cestou do kontaktu nevleze.
TEST(MacroActions, P211eRepositionDoesNotWalkIntoContact) {
    const char* rosters[][2] = {{"human", "orc"}, {"dwarf", "skaven"}, {"wood-elf", "dwarf"},
                                {"orc", "human"}, {"skaven", "wood-elf"}, {"wood-elf", "human"}};
    int defenseOffers = 0, intoContactTargets = 0, walks = 0, stuckInContact = 0;
    std::string where;
    for (int seed = 1; seed <= 6; ++seed) {
        const auto& rs = rosters[seed % 6];
        GameState state;
        DiceRoller dice(static_cast<uint32_t>(seed));
        setupHalf(state, *getDevelopedRoster(rs[0], 1500), *getDevelopedRoster(rs[1], 1500), TeamSide::AWAY, &dice);
        resolveKickoff(state, dice, nullptr);
        std::mt19937 pick(static_cast<uint32_t>(seed));
        for (int step = 0; step < 100 && state.phase == GamePhase::PLAY; ++step) {
            std::vector<Macro> macros;
            getAvailableMacros(state, macros);
            const TeamSide me = state.activeTeam;
            const Player* oppCarrier = (state.ball.isHeld && state.ball.carrierId > 0 &&
                                        state.getPlayer(state.ball.carrierId).teamSide != me)
                                           ? &state.getPlayer(state.ball.carrierId) : nullptr;
            for (const Macro& m : macros) {
                if (m.type != MacroType::REPOSITION) continue;
                const Player& p = state.getPlayer(m.playerId);
                if (oppCarrier && m.targetPos != p.position) {
                    ++defenseOffers;
                    if (countTacklezones(state, m.targetPos, me) > 0 && m.targetPos.distanceTo(oppCarrier->position) != 1) {
                        ++intoContactTargets;
                        where += "(" + std::to_string(m.targetPos.x) + "," + std::to_string(m.targetPos.y) + ") ";
                    }
                }
                GameState trial = state.clone();
                DiceRoller trialDice(static_cast<uint32_t>(seed * 1000 + step));
                const MacroExpansionResult r = greedyExpandMacro(trial, m, trialDice);
                if (r.turnover || r.actions.empty()) continue;
                const Player& q = trial.getPlayer(m.playerId);
                if (q.position == p.position || q.state != PlayerState::STANDING) continue;
                ++walks;
                if (q.position != m.targetPos && countTacklezones(trial, q.position, me) > 0) ++stuckInContact;
            }
            std::vector<Action> actions;
            getAvailableActions(state, actions);
            if (actions.empty()) break;
            Action a = actions[pick() % actions.size()];
            if (a.type == ActionType::END_TURN && pick() % 4 != 0) a = actions[pick() % actions.size()];
            executeAction(state, a, dice, nullptr);
        }
    }
    ASSERT_GT(defenseOffers, 50) << "pozitivní kontrola: obranné přesuny musí nastat";
    ASSERT_GT(walks, 100) << "pozitivní kontrola: přesuny se musí odehrát";
    EXPECT_EQ(intoContactTargets, 0) << "obranný cíl v cizí tacklezoně: " << where;
    EXPECT_EQ(stuckInContact, 0) << "přesun uvízl cestou v kontaktu (z " << walks << ")";
}

// P211e (2): zeď soupeřů na x=9 (tacklezony x 8–10, y 3–11), hráč MA6 na (3,7) jde na (12,7) — tento tah
// nedojde a jakákoli cesta vede přes kontakt. Skončí před zdí, ne v ní.
TEST(MacroActions, P211eFarRepositionStopsBeforeContact) {
    GameState s = makeMinimalState();
    s.getPlayer(1).position = {3, 7};
    s.getPlayer(12).position = {9, 7};
    for (int id : {13, 14}) {
        Player& e = s.getPlayer(id);
        e.id = id; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
        e.position = {9, static_cast<int8_t>(id == 13 ? 4 : 10)}; e.stats = {6, 3, 3, 8}; e.movementRemaining = 6;
    }
    s.ball = BallState::carried({9, 7}, 12);
    FixedDiceRoller dice(std::vector<int>(40, 6));
    const MacroExpansionResult r = greedyExpandMacro(s, Macro{MacroType::REPOSITION, 1, -1, {12, 7}}, dice);
    ASSERT_FALSE(r.actions.empty());
    const Player& p = s.getPlayer(1);
    EXPECT_GT(p.position.x, 3) << "šel dopředu";
    EXPECT_EQ(countTacklezones(s, p.position, TeamSide::HOME), 0) << "skončil na posledním volném poli";
}

// P219b (uživatel 19.10.: „AG 3 bez dodge je samo na hraně“, „AG3 bez dodge jo proti MB“, „porovnej rizika“).
// Odskok z kontaktu na konci tahu, když úhyb selže × pád + vyjde × rána na novém poli < rána na místě − 0,15.
// Soupeř se stejnou silou (blok 0,44): AG3 bez Dodge (úhyb selže 1/3) zůstává, AG4 (1/6) odskočí; vedle
// Mighty Blow (0,59) odskočí i AG3. Pozitivní kontrola: bez P219b AG3 bez Dodge neodskakuje nikdy.
TEST(MacroActions, P219bTheEscapeComparesTheDodgeRiskWithTheRiskOfStaying) {
    auto escapes = [](int8_t ag, bool mightyBlow, unsigned off) {
        setExtraFeaturesOff(off);
        GameState state = p211State(false);
        Player& me = state.getPlayer(1);
        me.stats = {9, 3, ag, 7};
        me.skills = {};
        if (mightyBlow) state.getPlayer(12).skills.add(SkillName::MightyBlow);
        Macro esc;
        const bool r = endOfTurnEscape(state, esc);
        setExtraFeaturesOff(0);
        return r;
    };
    EXPECT_FALSE(escapes(3, false, 0)) << "AG3 vedle obyčejného soupeře zůstává";
    EXPECT_TRUE(escapes(3, true, 0)) << "AG3 vedle Mighty Blow odskočí";
    EXPECT_TRUE(escapes(4, false, 0)) << "AG4 odskakuje";
    EXPECT_FALSE(escapes(3, true, kP219bEscapeByRisk)) << "pozitivní kontrola: bez P219b AG3 bez Dodge nikdy";
}

// ⭐ P227 (uživatel 21.10.2026: „Tři proti nedává smysl ani proti nosiči“; ke dvěma proti volba „3b“ =
//   jen na nosiče míče). AI nenabízí ani nevybírá blitz, kde kostky volí obránce ze 3+ kostek (nikdy),
//   ze 2 kostek jen na soupeřova nosiče. Kostky = podepsaný počet z pole, odkud se bude blokovat (P35).
//   Podklad: evidence/prazdne_blitzy_20261021/vysledek.md (22/184 blitzů, turnover 41 %).
namespace {
Player& p227Put(GameState& s, int id, TeamSide side, Position pos, PlayerStats st) {
    Player& p = s.getPlayer(id);
    p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
    p.position = pos; p.stats = st; p.movementRemaining = st.movement;
    p.hasMoved = false; p.hasActed = false;
    return p;
}
bool offersBlitzOn(const GameState& state, int targetId) {
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    for (const Macro& m : macros)
        if (m.type == MacroType::BLITZ && m.targetId == targetId) return true;
    return false;
}
// Obrana: náš jediný hráč 1 (síla 2) na (10,7), soupeřův nosič 12 na (14,7) — dosáhne bez úhybu.
GameState p227CarrierState(int8_t carrierST) {
    GameState s = makeMinimalState();
    p227Put(s, 1, TeamSide::HOME, {10, 7}, {6, 2, 3, 8});
    p227Put(s, 12, TeamSide::AWAY, {14, 7}, {6, carrierST, 3, 8});
    s.ball = BallState::carried({14, 7}, 12);
    return s;
}
// Maska se po testu vrací na hodnotu PŘED testem (review L1), ne natvrdo na 0.
struct P227Off {
    explicit P227Off(uint64_t m) : saved(extraFeaturesOff()) { setExtraFeaturesOff(m); }
    ~P227Off() { setExtraFeaturesOff(saved); }
    uint64_t saved;
};
}  // namespace

TEST(MacroActions, P227NoBlitzIntoThreeDiceAgainstEvenOnTheCarrier) {
    P227Off on(0);
    const GameState s = p227CarrierState(5);   // 2 proti 5 ⇒ obránce volí ze 3
    ASSERT_EQ(blockDiceCount(s, s.getPlayer(1), s.getPlayer(12)), -3) << "fixtura: 3 kostky proti";
    EXPECT_FALSE(offersBlitzOn(s, 12)) << "3 proti se nenabízí ani na nosiče";
}

TEST(MacroActions, P227TwoDiceAgainstStayOfferedOnTheCarrier) {
    P227Off on(kP245CarrierBlitzGate);   // P227 sám 2 proti na nosiče pouští; P245 bod 3 je zvláštní test níž
    const GameState s = p227CarrierState(3);   // 2 proti 3 ⇒ obránce volí ze 2
    ASSERT_EQ(blockDiceCount(s, s.getPlayer(1), s.getPlayer(12)), -2) << "fixtura: 2 kostky proti";
    EXPECT_TRUE(offersBlitzOn(s, 12)) << "2 proti na soupeřova nosiče zůstává";
}

TEST(MacroActions, P227SwitchedOffTheOldOfferReturns) {
    P227Off off(kP227BlitzDice | kP245CarrierBlitzGate);
    const GameState s = p227CarrierState(5);
    EXPECT_TRUE(offersBlitzOn(s, 12)) << "pozitivní kontrola: s vypnutým P227 se 3 proti nabízí jako dřív";
}

// Obrana, nosič 12 daleko (nedosáhne). Soupeř 13 (síla 4) ⇒ 2 proti, není nosič; soupeř 14 (síla 2) ⇒ 1 kostka
// pro nás. Dřív se v obraně nabízely oba (nejvýš 2 cíle); teď jen 14.
TEST(MacroActions, P227TwoDiceAgainstOffTheCarrierAreNotOfferedTheBetterTargetIs) {
    GameState s = makeMinimalState();
    p227Put(s, 1, TeamSide::HOME, {10, 7}, {6, 2, 3, 8});
    p227Put(s, 12, TeamSide::AWAY, {24, 13}, {6, 3, 3, 8});
    p227Put(s, 13, TeamSide::AWAY, {14, 5}, {6, 4, 3, 8});
    p227Put(s, 14, TeamSide::AWAY, {14, 10}, {6, 2, 3, 8});
    s.ball = BallState::carried({24, 13}, 12);
    ASSERT_EQ(blockDiceCount(s, s.getPlayer(1), s.getPlayer(13)), -2);
    ASSERT_EQ(blockDiceCount(s, s.getPlayer(1), s.getPlayer(14)), 1);
    {
        P227Off on(0);
        EXPECT_FALSE(offersBlitzOn(s, 13)) << "2 proti mimo nosiče se nenabízí";
        EXPECT_TRUE(offersBlitzOn(s, 14)) << "1 kostka pro nás beze změny";
    }
    P227Off off(kP227BlitzDice);
    EXPECT_TRUE(offersBlitzOn(s, 13)) << "pozitivní kontrola: dřív se nabízel";
}

// Výběr blitzujícího (pickBlitzer): hráč 1 vedle nosiče 12 má 3 proti, ale se Strip Ball a Wrestle by ho
// podle odhadu „srazí / vyrazí míč“ vybral (0,58 proti 0,31). Hráč 2 (síla 5) doběhne a má 2 pro nás.
TEST(MacroExpansion, P227BlitzerWithThreeDiceAgainstIsNotPicked) {
    auto pick = [](unsigned off) {
        P227Off o(off);
        GameState s = makeMinimalState();
        Player& t = p227Put(s, 12, TeamSide::AWAY, {15, 7}, {6, 5, 3, 8});
        t.skills.add(SkillName::Block);
        t.skills.add(SkillName::Dodge);
        Player& a = p227Put(s, 1, TeamSide::HOME, {14, 7}, {6, 2, 3, 8});
        a.skills.add(SkillName::StripBall);
        a.skills.add(SkillName::Wrestle);
        p227Put(s, 2, TeamSide::HOME, {11, 7}, {6, 5, 3, 8});
        s.ball = BallState::carried({15, 7}, 12);
        EXPECT_EQ(blockDiceCount(s, s.getPlayer(1), s.getPlayer(12)), -3) << "fixtura";
        FixedDiceRoller dice(std::vector<int>(40, 6));
        const auto r = greedyExpandMacro(s, Macro{MacroType::BLITZ, -1, 12, {-1, -1}}, dice);
        return r.actions.empty() || r.actions[0].type != ActionType::BLITZ ? -1 : r.actions[0].playerId;
    };
    EXPECT_EQ(pick(kP227BlitzDice), 1) << "pozitivní kontrola: bez P227 se vybral hráč se 3 proti";
    EXPECT_EQ(pick(0), 2) << "blitzující se 3 proti se nevybere, když jiný na týž cíl smí";
}

// BLITZ_AND_SCORE je taky blitz: nosič 1 (síla 3) by blokujícího 12 (síla 5, není nosič) blitzoval 2 proti.
TEST(MacroActions, P227BlitzAndScoreIsNotOfferedWithTwoDiceAgainst) {
    GameState s = makeMinimalState();
    p227Put(s, 1, TeamSide::HOME, {17, 7}, {6, 3, 3, 8});
    p227Put(s, 12, TeamSide::AWAY, {19, 7}, {6, 5, 3, 8});
    s.ball = BallState::carried({17, 7}, 1);
    auto offered = [&](unsigned off) {
        P227Off o(off);
        std::vector<Macro> macros;
        getAvailableMacros(s, macros);
        return hasMacroType(macros, MacroType::BLITZ_AND_SCORE);
    };
    EXPECT_TRUE(offered(kP227BlitzDice)) << "pozitivní kontrola: dřív se nabízel";
    EXPECT_FALSE(offered(0)) << "BLITZ_AND_SCORE do 2 proti mimo nosiče se nenabízí";
    s.getPlayer(12).stats.strength = 3;
    EXPECT_TRUE(offered(0)) << "1 kostka pro nás beze změny";
}

// Rat Ogre: ohlášení blitzu bez cíle (P156, cíl −1) kvůli hodu Wild Animal na 2+ se P227 netýká — i když
// jediný soupeř v dosahu je 3 proti (blitz na něj se nenabídne).
TEST(MacroActions, P227TargetlessWildAnimalBlitzStaysOffered) {
    P227Off on(0);
    GameState s = wildAnimalState(true);
    Player& ogre = s.getPlayer(1);
    ogre.position = {3, 3};
    ogre.stats.strength = 2;
    p227Put(s, 13, TeamSide::AWAY, {6, 3}, {6, 5, 3, 8});   // nosič 12 zůstává daleko (22,2)
    ASSERT_EQ(blockDiceCount(s, ogre, s.getPlayer(13)), -3);
    EXPECT_FALSE(offersBlitzOn(s, 13));
    EXPECT_TRUE(offersTargetlessBlitz(s, 1)) << "primitivní ohlášení bez cíle zůstává";
    std::vector<Macro> macros;
    getAvailableMacros(s, macros);
    bool viaBlitz = false;
    for (const Macro& m : macros) viaBlitz |= (m.type == MacroType::REPOSITION && m.playerId == 1 && m.declareBlitz);
    EXPECT_TRUE(viaBlitz) << "přesun s ohlášeným blitzem (2+) zůstává v nabídce";
}

// Záchrana makro AI (macro_mcts.cpp, GREEDY_FALLBACK) hraje greedyPolicy — ta brala první blitz bez ohledu na
// kostky. Sonda P227 tudy našla blitz 2 proti mimo nosiče (wood-elf × human, hra 1, útok, tah 6).
TEST(MacroActions, P227GreedyPolicyDoesNotBlitzIntoThreeDiceAgainst) {
    auto picksBlitz = [](unsigned off) {
        P227Off o(off);
        const GameState s = p227CarrierState(5);
        FixedDiceRoller dice(std::vector<int>(10, 1));
        const Action a = greedyPolicy(s, dice);
        return a.type == ActionType::BLITZ && a.targetId == 12;
    };
    EXPECT_TRUE(picksBlitz(kP227BlitzDice)) << "pozitivní kontrola: bez P227 greedy blitzuje 3 proti";
    EXPECT_FALSE(picksBlitz(0)) << "greedy (i jako záchrana makro AI) nevybere blitz 3 proti";
}

// --- P227 doplněno po review 23.10.2026 (M1) a rozhodnutí o Dauntless (uživatel 26.10. „2 ano“) ---
namespace {
// Útok mimo nosiče: náš 1 na (10,7), soupeř 13 (není nosič) na (14,7), soupeřův nosič 12 daleko.
GameState p227OffCarrier(int8_t attST, int8_t defST) {
    GameState s = makeMinimalState();
    p227Put(s, 1, TeamSide::HOME, {10, 7}, {6, attST, 3, 8});
    p227Put(s, 13, TeamSide::AWAY, {14, 7}, {6, defST, 3, 8});
    p227Put(s, 12, TeamSide::AWAY, {24, 13}, {6, 3, 3, 8});
    s.ball = BallState::carried({24, 13}, 12);
    return s;
}
}  // namespace

// Kostky se počítají z pole DOPADU, ne ze startu (P35): soupeř 15 na (13,7) asistuje proti každému poli
// vedle cíle na naší straně, ale ne proti startu. Ze startu 1 kostka pro nás, z dopadu 2 proti.
TEST(MacroActions, P227DiceAreCountedFromTheLandingSquareNotTheStart) {
    P227Off on(0);
    GameState s = p227OffCarrier(3, 3);
    p227Put(s, 15, TeamSide::AWAY, {13, 7}, {6, 3, 3, 8});
    Position landing;
    ASSERT_TRUE(blitzLandingSquare(s, s.getPlayer(1), s.getPlayer(13).position, landing));
    ASSERT_NE(landing, s.getPlayer(1).position);
    ASSERT_EQ(landing.distanceTo(Position{13, 7}), 1) << "fixtura: dopad vedle asistujícího 15";
    ASSERT_EQ(blockDiceCount(s, s.getPlayer(1), s.getPlayer(13)), 1) << "fixtura: ze startu 1 pro nás";
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "z dopadu 3 proti 4 ⇒ 2 proti mimo nosiče";
    s.getPlayer(15).position = {20, 2};
    EXPECT_TRUE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "pozitivní kontrola: bez asistence 1 kostka";
}

// Guard (ř. pravidel Guard): náš 2 asistuje, i když ho markuje soupeř 16 ⇒ 3+1 proti 4 = 1 kostka.
TEST(MacroActions, P227GuardAssistInAnOpponentsZoneCounts) {
    P227Off on(0);
    GameState s = p227OffCarrier(3, 4);
    p227Put(s, 2, TeamSide::HOME, {15, 6}, {6, 3, 3, 8});
    p227Put(s, 16, TeamSide::AWAY, {16, 5}, {6, 3, 3, 8});
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "bez Guard asistence neplatí ⇒ 2 proti";
    s.getPlayer(2).skills.add(SkillName::Guard);
    EXPECT_TRUE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "s Guard 4 proti 4 ⇒ 1 kostka";
}

// Horns (+1 síla při blitzu): 3 proti 4 je 2 proti, s Horns 4 proti 4 = 1 kostka.
TEST(MacroActions, P227HornsTurnTwoAgainstIntoOne) {
    P227Off on(0);
    GameState s = p227OffCarrier(3, 4);
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true));
    s.getPlayer(1).skills.add(SkillName::Horns);
    EXPECT_TRUE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true));
}

// Dauntless (ř. 8023-8033): D6 + síla > síla soupeře ⇒ stejná síla. Uživatel 26.10.: povolit, když se
// povede aspoň ve 2 ze 3 (rozdíl sil ≤ 2) a kostky po úspěchu projdou prahem.
TEST(MacroActions, P227DauntlessAllowsTheBlitzWithinTwoStrength) {
    P227Off on(0);
    GameState s = p227OffCarrier(3, 5);                       // 3 proti 5 ⇒ 2 proti, rozdíl 2 (šance 4/6)
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "pozitivní kontrola: bez Dauntless ne";
    s.getPlayer(1).skills.add(SkillName::Dauntless);
    EXPECT_TRUE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "Dauntless 4/6 ⇒ 5 proti 5";
}

TEST(MacroActions, P227DauntlessBeyondTwoStrengthStaysForbidden) {
    P227Off on(0);
    GameState s = p227OffCarrier(2, 5);                       // rozdíl 3 ⇒ šance 3/6 < 2/3
    s.getPlayer(1).skills.add(SkillName::Dauntless);
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true));
    s.getPlayer(13).stats.strength = 4;                       // rozdíl 2 ⇒ šance 4/6
    EXPECT_TRUE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "pozitivní kontrola hranice";
}

// Horns vstupuje i do rozdílu sil u Dauntless (review 26.10.): 2 + Horns proti 5 = rozdíl 2 ⇒ smí;
// bez Horns rozdíl 3 ⇒ ne.
TEST(MacroActions, P227DauntlessGapCountsHorns) {
    P227Off on(0);
    GameState s = p227OffCarrier(2, 5);
    s.getPlayer(1).skills.add(SkillName::Dauntless);
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "pozitivní kontrola: bez Horns rozdíl 3";
    s.getPlayer(1).skills.add(SkillName::Horns);
    EXPECT_TRUE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true));
}

// Dauntless vyrovná jen sílu, asistence zůstávají: 2 proti 4 + asistence = 2 proti 5 ⇒ 3 proti (víc než
// dvojnásobek); po úspěchu 4 proti 5 ⇒ 2 proti — na nosiče smí, mimo nosiče ne.
TEST(MacroActions, P227DauntlessMustAlsoPassTheThresholdAfterSuccess) {
    P227Off on(0);
    GameState s = p227OffCarrier(2, 4);
    p227Put(s, 15, TeamSide::AWAY, {13, 7}, {6, 3, 3, 8});
    s.ball = BallState::carried({14, 7}, 13);
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "pozitivní kontrola: bez Dauntless 3 proti";
    s.getPlayer(1).skills.add(SkillName::Dauntless);
    EXPECT_TRUE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "na nosiče: po úspěchu 2 proti smí";
    s.ball = BallState::carried({24, 13}, 12);
    EXPECT_FALSE(blitzDiceAllowed(s, s.getPlayer(1), s.getPlayer(13), true)) << "mimo nosiče: po úspěchu 2 proti nesmí";
}

// Záchrana makro AI (greedyPolicy) a 2 proti MIMO nosiče (review M1: dosud jen 3 proti).
TEST(MacroActions, P227GreedyPolicyDoesNotBlitzTwoAgainstOffTheCarrier) {
    auto picksBlitz = [](unsigned off) {
        P227Off o(off);
        const GameState s = p227OffCarrier(2, 3);
        FixedDiceRoller dice(std::vector<int>(10, 1));
        const Action a = greedyPolicy(s, dice);
        return a.type == ActionType::BLITZ && a.targetId == 13;
    };
    EXPECT_TRUE(picksBlitz(kP227BlitzDice)) << "pozitivní kontrola: bez P227 greedy blitzuje 2 proti";
    EXPECT_FALSE(picksBlitz(0));
}

// ⭐ P220 (uživatel 20.10.2026: „bez plánu asistence pro blitz [agilní] nemají [docházet k soupeři a označit ho]
// vůbec“; výjimka: markování nosiče míče v obraně; platí pro VŠECHNY agilní = AG4+ nebo AG3 s Dodge). Agilní hráč
// neskončí přesun v tackle zóně soupeře, leda (a) markuje jejich nosiče, (b) je asistencí bloku/blitzu, který se
// v tomto tahu ještě může hodit (pravidla ř. 1662–1668: asistent stojí u cíle a není v zóně jiného soupeře,
// Guard výjimkou), (c) blokuje/blitzuje sám. Když nemá kam, zůstane na posledním volném poli.
// Deska: náš hráč 1 na (3,7) jde přesunem na (7,7), vedle soupeře 12 na (8,7); míč leží daleko.
namespace {
GameState p220Board(int8_t ag, bool dodge) {
    GameState s = makeMinimalState();
    Player& me = s.getPlayer(1);
    me.position = {3, 7};
    me.stats = {7, 3, ag, 7};
    me.movementRemaining = 7;
    if (dodge) me.skills.add(SkillName::Dodge);
    s.getPlayer(12).position = {8, 7};
    s.ball = BallState::onGround({20, 2});
    return s;
}
void p220Mate(GameState& s, int id, Position pos) {
    Player& m = s.getPlayer(id);
    m.id = id; m.teamSide = TeamSide::HOME; m.state = PlayerState::STANDING;
    m.position = pos; m.stats = {6, 3, 3, 8}; m.movementRemaining = 6;
}
Position p220Walk(GameState s, Position to = {7, 7}, unsigned off = 0) {
    setExtraFeaturesOff(off);
    FixedDiceRoller dice(std::vector<int>(40, 6));
    greedyExpandMacro(s, Macro{MacroType::REPOSITION, 1, -1, to}, dice);
    setExtraFeaturesOff(0);
    return s.getPlayer(1).position;
}
const Position kP220Contact{7, 7};
}  // namespace

TEST(MacroActions, P220AgilePlayerDoesNotEndTheMoveInContact) {
    for (const auto& [ag, dodge] : {std::pair<int8_t, bool>{4, false}, {3, true}, {5, false}}) {
        GameState s = p220Board(ag, dodge);
        const Position end = p220Walk(s);
        EXPECT_NE(end, kP220Contact) << "agilní AG" << int(ag) << (dodge ? "+Dodge" : "") << " nedojde do kontaktu";
        EXPECT_EQ(countTacklezones(s, end, TeamSide::HOME), 0) << "skončí mimo zóny soupeře";
        EXPECT_GT(end.x, 3) << "šel k cíli, jen nedošel do kontaktu";
    }
    EXPECT_EQ(p220Walk(p220Board(4, false), kP220Contact, kP220AgileNoContact), kP220Contact)
        << "pozitivní kontrola: s vypnutým P220 (maska 128) staré chování — dojde do kontaktu";
}

TEST(MacroActions, P220DoesNotTouchANonAgilePlayer) {
    EXPECT_EQ(p220Walk(p220Board(3, false)), kP220Contact) << "AG3 bez Dodge není agilní";
    EXPECT_EQ(p220Walk(p220Board(2, true)), kP220Contact) << "AG2 s Dodge není agilní (definice diagnostiky P220)";
}

TEST(MacroActions, P220ExceptionMarkingTheOpponentBallCarrier) {
    GameState s = p220Board(4, false);
    s.ball = BallState::carried({8, 7}, 12);
    EXPECT_EQ(p220Walk(s), kP220Contact) << "(a) markovat soupeřova nosiče smí";
}

TEST(MacroActions, P220ExceptionAssistForABlockStillToComeThisTurn) {
    {   // spoluhráč stojí u soupeře a ještě nehrál ⇒ blok může přijít ⇒ asistence
        GameState s = p220Board(4, false);
        p220Mate(s, 2, {9, 7});
        EXPECT_EQ(p220Walk(s), kP220Contact) << "(b) asistence pro blok téhož tahu";
        s.getPlayer(2).hasActed = true;
        s.homeTeam.blitzUsedThisTurn = true;
        EXPECT_NE(p220Walk(s), kP220Contact) << "spoluhráč už hrál a blitz je pryč ⇒ žádný blok nepřijde";
    }
    {   // spoluhráč daleko, ale dosáhne blitzem ⇒ asistence; po použitém blitzu ne
        GameState s = p220Board(4, false);
        p220Mate(s, 2, {14, 7});
        EXPECT_EQ(p220Walk(s), kP220Contact) << "(b) asistence pro blitz téhož tahu";
        s.homeTeam.blitzUsedThisTurn = true;
        EXPECT_NE(p220Walk(s), kP220Contact) << "blitz už byl ⇒ asistence k ničemu";
    }
    {   // (7,6) leží v zóně 12 i dalšího soupeře 13 ⇒ asistence neplatí (ř. 1666–1667), s Guard ano
        GameState s = p220Board(4, false);
        p220Mate(s, 2, {9, 7});
        Player& e = s.getPlayer(13);
        e.id = 13; e.teamSide = TeamSide::AWAY; e.state = PlayerState::STANDING;
        e.position = {8, 5}; e.stats = {6, 3, 3, 8}; e.movementRemaining = 6;
        const Position twoZones{7, 6};
        EXPECT_NE(p220Walk(s, twoZones), twoZones) << "v zóně dalšího soupeře asistovat nejde";
        s.getPlayer(1).skills.add(SkillName::Guard);
        EXPECT_EQ(p220Walk(s, twoZones), twoZones) << "s Guard asistuje i v zóně dalšího soupeře";
    }
}

// Review P220 (23.10., MEDIUM): přesun z plánovače klece (`cageManaged`) P220 nezastaví — o rohu rozhoduje
// plánovač. Dřív by chůze roh zastavila, rozbalení vrátilo prázdno a `abandonTurn` zahodil celý plán klece.
TEST(MacroActions, P220LeavesCagePlannedMovesToThePlanner) {
    auto walk = [](bool cage) {
        GameState s = p220Board(4, false);
        FixedDiceRoller dice(std::vector<int>(40, 6));
        Macro m{MacroType::REPOSITION, 1, -1, kP220Contact};
        m.cageManaged = cage;
        greedyExpandMacro(s, m, dice);
        return s.getPlayer(1).position;
    };
    EXPECT_NE(walk(false), kP220Contact) << "pozitivní kontrola: běžný přesun P220 zastaví";
    EXPECT_EQ(walk(true), kP220Contact) << "přesun z plánovače klece dojde";
}

// Čítač zastavení (review L): tiká při zastavení v rozbalení, ne u přesunu, který P220 nesoudí.
// (Dotaz nabídky se testem nedá zachytit: generátor nabídky přesun do kontaktu nevytváří — ověřeno 26.10.)
TEST(MacroActions, P220StopCounterTicksOnlyOnARealStop) {
    long before = p220StopsTotal();
    p220Walk(p220Board(4, false));
    EXPECT_EQ(p220StopsTotal() - before, 1) << "agilní zastaven před kontaktem";
    before = p220StopsTotal();
    p220Walk(p220Board(3, false));
    EXPECT_EQ(p220StopsTotal() - before, 0) << "neagilní dojde, čítač netiká";
}

TEST(MacroActions, P220ExceptionOwnBlitzStillHappens) {
    GameState s = p220Board(4, false);
    s.getPlayer(1).skills.add(SkillName::Block);
    // Pozitivní kontrola (review 23.10.): na TÉŽE desce P220 přesun do kontaktu zastaví -- bez toho by test
    // prošel i bez P220 a nic by nedokazoval. Blitz pak musí do kontaktu dojít, i když je P220 zapnuté.
    ASSERT_NE(p220Walk(s), kP220Contact) << "P220 je na této desce aktivní (přesun do kontaktu zastaví)";
    FixedDiceRoller dice(std::vector<int>(40, 6));
    const MacroExpansionResult r = greedyExpandMacro(s, Macro{MacroType::BLITZ, 1, 12, {8, 7}}, dice);
    const bool blitzed = std::any_of(r.actions.begin(), r.actions.end(), [](const Action& a) {
        return a.playerId == 1 && a.type == ActionType::BLITZ;
    });
    EXPECT_TRUE(blitzed) << "(c) vlastní blitz agilního se hraje dál";
}

// =============================================================
// P242 část 2 (uživatel 3.11.2026): (a) „a ano“ — přesun na pole, kde stojí spoluhráč, se nenabízí;
// (b) „pojistka v obraně má být tak daleko jak doběhne nejvíc dopředu soupeř - ať může reagovat - ne
// zbytečně být vzadu mimo“. Brání HOME, míč drží AWAY; směry a zóna se čtou z enginu, ne natvrdo.
// =============================================================
namespace {
GameState makeP242Defense() {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    s.half = 1;
    s.homeTeam.turnNumber = 3;
    s.weather = Weather::NICE;
    auto put = [&](int id, TeamSide side, Position pos, int8_t ma) -> Player& {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = PlayerState::STANDING; p.position = pos;
        p.stats = {ma, 3, 3, 8}; p.movementRemaining = ma; p.hasMoved = false; p.hasActed = false;
        return p;
    };
    put(12, TeamSide::AWAY, {12, 7}, 5);           // nosič soupeře, pomalý
    s.ball = BallState::carried({12, 7}, 12);
    put(1, TeamSide::HOME, {11, 2}, 6);            // rychlí obránci (MA 6 = kandidáti na pojistku)
    put(2, TeamSide::HOME, {12, 12}, 6);
    return s;
}
}  // namespace

TEST(MacroActions, P242SafetyDepthIsTheOpponentsDeepestReach) {
    GameState s = makeP242Defense();
    const int ez = 0, dir = -1;   // HOME skóruje na x = 25, brání x = 0; AWAY útočí k x = 0
    EXPECT_EQ(safetyDepthX(s, TeamSide::HOME), 12 + dir * 7) << "MA 5 + 2 GFI";
    Player& prone = s.getPlayer(12);
    prone.state = PlayerState::PRONE;
    EXPECT_EQ(safetyDepthX(s, TeamSide::HOME), 12 + dir * 4) << "ležící: MA 5 − 3 na vstání + 2";
    prone.state = PlayerState::STUNNED;
    Player& fast = s.getPlayer(13);   // spoluhráč nosiče: přihrávka / předávka ⇒ míč doběhne s ním
    fast.id = 13;
    fast.teamSide = TeamSide::AWAY; fast.state = PlayerState::STANDING; fast.position = {static_cast<int8_t>(ez - dir * 3), 2};
    fast.stats = {8, 3, 3, 8};
    EXPECT_EQ(safetyDepthX(s, TeamSide::HOME), ez) << "nejhorší odpověď je i přihrávka: kdo bez míče doběhne do zóny, tam ho může i chytit";
}

TEST(MacroActions, P242SafetyStandsAtTheDepthNotInTheEndzone) {
    const GameState s = makeP242Defense();
    const int ez = 0;   // zóna, kterou HOME brání
    const Position depth{static_cast<int8_t>(safetyDepthX(s, TeamSide::HOME)), 7};
    ASSERT_NE(depth.x, ez) << "fixtura: pomalý soupeř do zóny nedoběhne";
    std::vector<Macro> macros;
    getAvailableMacros(s, macros);
    bool atDepth = false, inZone = false;
    for (const auto& m : macros) {
        if (m.type != MacroType::REPOSITION) continue;
        if (m.targetPos == depth) atDepth = true;
        if (m.targetPos == Position{static_cast<int8_t>(ez), 7}) inZone = true;
    }
    EXPECT_TRUE(atDepth) << "pojistka v hloubce dosahu soupeře (" << int(depth.x) << ",7)";
    EXPECT_FALSE(inZone) << "pojistka zbytečně vzadu v zóně";

    setExtraFeaturesOff(kP242SafetyDepth);   // pozitivní kontrola: dřívější pojistka v zóně
    macros.clear();
    getAvailableMacros(s, macros);
    setExtraFeaturesOff(0);
    bool oldZone = false;
    for (const auto& m : macros)
        oldZone |= m.type == MacroType::REPOSITION && m.targetPos == Position{static_cast<int8_t>(ez), 7};
    EXPECT_TRUE(oldZone);
}

TEST(MacroActions, P242NoRepositionOntoATeammate) {
    GameState s = makeP242Defense();
    const Position depth{static_cast<int8_t>(safetyDepthX(s, TeamSide::HOME)), 7};
    Player& mate = s.getPlayer(3);
    mate.id = 3; mate.teamSide = TeamSide::HOME; mate.state = PlayerState::STANDING; mate.position = depth;
    mate.stats = {6, 3, 3, 8}; mate.hasActed = true; mate.hasMoved = true; mate.movementRemaining = 0;
    std::vector<Macro> macros;
    getAvailableMacros(s, macros);
    for (const auto& m : macros)
        EXPECT_FALSE(m.type == MacroType::REPOSITION && m.targetPos == depth && m.playerId != 3)
            << "hráč " << m.playerId << " posílán na pole spoluhráče";
    setExtraFeaturesOff(kP242OwnOccupied);
    macros.clear();
    getAvailableMacros(s, macros);
    setExtraFeaturesOff(0);
    bool old = false;
    for (const auto& m : macros) old |= m.type == MacroType::REPOSITION && m.targetPos == depth && m.playerId != 3;
    EXPECT_TRUE(old) << "pozitivní kontrola: bez P242a se na pole spoluhráče posílá";
}

// =============================================================
// P245 (uživatel 2.11. a 4.11.2026): obrana zavazí nosiči. Výhled nosiče počítá i úhyby („agilní nebo
// zoufalý nosič může udělat dodge“); zástěna volí pole, po kterém má nosič nejmenší šanci a nejkratší doběh.
// Brání HOME (zóna x = 0), míč drží AWAY. Pozice jako v partii 2 (30.–31.10.): nosič u postranní čáry.
// =============================================================
namespace {
GameState makeP245Sideline() {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    s.half = 1;
    s.homeTeam.turnNumber = 3;
    s.awayTeam.turnNumber = 3;
    s.weather = Weather::NICE;
    auto put = [&](int id, TeamSide side, Position pos, int8_t ma, int8_t ag) -> Player& {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = PlayerState::STANDING; p.position = pos;
        p.stats = {ma, 3, ag, 9}; p.movementRemaining = ma; p.hasMoved = false; p.hasActed = false;
        return p;
    };
    put(12, TeamSide::AWAY, {9, 0}, 5, 3);         // nosič u čáry (řada 0), 9 sloupců od zóny
    s.ball = BallState::carried({9, 0}, 12);
    put(1, TeamSide::HOME, {3, 7}, 6, 3);          // pojistka (MA 6)
    put(2, TeamSide::HOME, {12, 9}, 5, 3);         // značkovač
    put(3, TeamSide::HOME, {7, 5}, 5, 3);          // zástěna (pevné řádky 3–11), čáru by stihla zavřít
    put(4, TeamSide::HOME, {6, 10}, 5, 3);
    return s;
}
}  // namespace

TEST(MacroActions, P245OutlookCountsDodgesNotOnlyFreePaths) {
    GameState s = makeP245Sideline();
    Player& c = s.getPlayer(12);
    c.position = {5, 0}; s.ball = BallState::carried({5, 0}, 12);
    EXPECT_NEAR(carrierNextTurnOutlook(s, c, 1.0 / 3.0).tdChance, 1.0, 1e-9) << "volná řada 0: doběhne jistě";
    Player& d = s.getPlayer(1);
    d.position = {4, 1};   // obránce šikmo před ním: první krok je úhyb
    const CarrierOutlook ag3 = carrierNextTurnOutlook(s, c, 1.0 / 3.0);
    EXPECT_GT(ag3.tdChance, 0.1) << "úhyb není zeď — cesta s úhyby zůstává otevřená";
    EXPECT_LT(ag3.tdChance, 0.95);
    c.stats.agility = 4;
    const double ag4 = carrierNextTurnOutlook(s, c, 1.0 / 3.0).tdChance;
    EXPECT_GT(ag4, ag3.tdChance) << "agilní nosič má větší šanci";
    c.skills.add(SkillName::Dodge);
    EXPECT_GT(carrierNextTurnOutlook(s, c, 1.0 / 3.0).tdChance, ag4) << "Dodge = přehoz úhybu";
}

// P304 bod 5 (týž princip jako šance zvednutí): nosič s hodem velkého hráče na začátku akce nevyrazí vždy.
TEST(MacroActions, P304OutlookCountsTheBigGuyRollBeforeTheRun) {
    GameState s = makeP245Sideline();
    Player& c = s.getPlayer(12);
    c.position = {5, 0}; s.ball = BallState::carried({5, 0}, 12);
    const int stay = carrierNextTurnOutlook(s, c, 1.0 / 3.0).bestDistance;
    c.skills.add(SkillName::BoneHead);
    const CarrierOutlook bone = carrierNextTurnOutlook(s, c, 1.0 / 3.0);
    EXPECT_NEAR(bone.tdChance, 5.0 / 6.0, 1e-9) << "volná řada, ale Bone Head na 1 akci ztratí (ř. 7975-7986)";
    EXPECT_EQ(bone.bestDistance, stay) << "1/6 je pod mezí 1/3 ⇒ doběh do zóny dál platí";
    c.skills = SkillSet{};
    c.skills.add(SkillName::ReallyStupid);         // sám ⇒ 4+, polovina > 1/3
    const CarrierOutlook stupid = carrierNextTurnOutlook(s, c, 1.0 / 3.0);
    EXPECT_NEAR(stupid.tdChance, 0.5, 1e-9);
    EXPECT_EQ(stupid.bestDistance, std::abs(5 - (c.teamSide == TeamSide::HOME ? 25 : 0)))
        << "s neúspěchem 1/2 nedojde nikam pod mezí 1/3 ⇒ zůstává jeho dnešní vzdálenost";
}

TEST(MacroActions, P245OutlookSidelineRunWithoutObstruction) {
    // pozitivní kontrola měřidla na pozici z partie 2: řada 0 volná ⇒ dojde do 2 sloupců od zóny bez hodu
    const GameState s = makeP245Sideline();
    const CarrierOutlook o = carrierNextTurnOutlook(s, s.getPlayer(12), 1.0 / 3.0);
    EXPECT_NEAR(o.tdChance, 0.0, 1e-9) << "9 sloupců > MA 5 + 2 GFI";
    EXPECT_EQ(o.bestDistance, 2);
}

TEST(MacroActions, P245ScreenObstructsTheSidelineCarrier) {
    const GameState s = makeP245Sideline();
    const int carrierId = 12;
    // výhled nosiče po přesunu, který nabídka dává hráči `id` (zástěna = hráči 3 a 4)
    auto outlookFor = [&](unsigned off, int id) {
        setExtraFeaturesOff(off);
        std::vector<Macro> macros;
        getAvailableMacros(s, macros);
        setExtraFeaturesOff(0);
        for (const auto& m : macros) {
            if (m.type != MacroType::REPOSITION || m.playerId != id) continue;
            GameState after = s;
            after.getPlayer(id).position = m.targetPos;
            return carrierNextTurnOutlook(after, after.getPlayer(carrierId), 1.0 / 3.0);
        }
        ADD_FAILURE() << "hráč " << id << " nemá přesun";
        return CarrierOutlook{};
    };
    const CarrierOutlook old3 = outlookFor(kP245Obstruct, 3), new3 = outlookFor(0, 3);
    const CarrierOutlook old4 = outlookFor(kP245Obstruct, 4), new4 = outlookFor(0, 4);
    EXPECT_EQ(old3.bestDistance, 2) << "pozitivní kontrola: pevná zástěna nosiče u čáry nezdrží (jako v partii 2)";
    EXPECT_GT(new3.bestDistance, old3.bestDistance) << "s P245 zástěna zavře čáru";
    EXPECT_GE(new4.bestDistance, old4.bestDistance) << "P245 nikdy nezhorší";
}
TEST(MacroActions, P245NoLongShotBlitzOnTheCarrierUnlessHeScoresAnyway) {
    GameState s = makeP245Sideline();
    // P249: tady k nosiči nikdo nesousedí ⇒ platí B4 a brána by se neuplatnila; test hlídá bránu samotnou, P249 vypnuto.
    constexpr unsigned kB4 = kP249CarrierBlitzFirst;
    s.getPlayer(12).stats.strength = 4;          // nosič silnější ⇒ blitz se 2 kostkami proti (srazí ~1/4)
    auto carrierBlitzOffered = [&](unsigned off) {
        setExtraFeaturesOff(off);
        std::vector<Macro> macros;
        getAvailableMacros(s, macros);
        setExtraFeaturesOff(0);
        for (const auto& m : macros) if (m.type == MacroType::BLITZ && m.targetId == 12) return true;
        return false;
    };
    EXPECT_TRUE(carrierBlitzOffered(kP245CarrierBlitzGate | kB4)) << "pozitivní kontrola: bez brány se nabízí";
    EXPECT_FALSE(carrierBlitzOffered(kB4)) << "šance srazit < 1/2 ⇒ zavazet, ne útočit";
    Player& c = s.getPlayer(12);                 // nosič, který jinak skóruje (volná řada 0 do zóny)
    c.position = {6, 0};
    s.ball = BallState::carried({6, 0}, 12);
    ASSERT_GT(carrierNextTurnOutlook(s, c, 1.0 / 3.0).tdChance, 0.5);
    EXPECT_TRUE(carrierBlitzOffered(kB4)) << "výjimka: nosič by jinak skóroval ⇒ i horší pokus";
}

TEST(MacroActions, P245HunterOfAFasterTeamKeepsTheTwoDiceBlitzOnTheCarrier) {
    // uživatel 4.11.: lovec = AG ≥ 4 + Strip Ball + Wrestle („lovec by měl mít obojí“); jeho tým rychlejší
    // nebo agilnější ⇒ 2 proti na nosiče se nabízí (P227 „3b“). Bez lovce konzervativně (jen v nouzi).
    // Pozn.: Strip Ball (Pushed, Stumbles) + Wrestle (Both Down) zvednou i samotný odhad zásahu na ~0,69 u 2 proti.
    GameState s = p227CarrierState(3);           // 2 proti 3 ⇒ obránce volí ze 2
    // P249: k nosiči tu nikdo nesousedí ⇒ B4 by bránu přebilo; test hlídá výjimku brány pro lovce, P249 vypnuto.
    setExtraFeaturesOff(kP249CarrierBlitzFirst);
    struct Restore { ~Restore() { setExtraFeaturesOff(0); } } restore;
    Player& b = s.getPlayer(1);
    ASSERT_EQ(blockDiceCount(s, b, s.getPlayer(12)), -2);
    EXPECT_FALSE(offersBlitzOn(s, 12)) << "AG 3 bez dovedností: konzervativně";
    b.stats.agility = 4;
    b.skills.add(SkillName::Wrestle);
    EXPECT_FALSE(offersBlitzOn(s, 12)) << "jen Wrestle nestačí (srazí ~1/4)";
    b.skills.add(SkillName::StripBall);
    EXPECT_TRUE(offersBlitzOn(s, 12)) << "lovec blitzuje i 2 proti";
}

// =============================================================
// P249 (uživatel 4.11.2026: „B4 musí mít prioritu a brána nesmí jít proti ní“; spec ČÁST 14.2 B4): v obraně, když
// k soupeřovu nosiči nikdo z našich nesousedí (blok zdarma), je blitz jediný nástroj, jak se k němu dostat ⇒ nabízí
// se jen na nosiče a brána P245 ho nezakáže. Ležící soused blokovat smí jen s Jump Up (ř. 8200-8204).
// =============================================================
namespace {
std::vector<int> blitzTargets(const GameState& s, unsigned off) {
    setExtraFeaturesOff(off);
    std::vector<Macro> macros;
    getAvailableMacros(s, macros);
    setExtraFeaturesOff(0);
    std::vector<int> out;
    for (const auto& m : macros) if (m.type == MacroType::BLITZ) out.push_back(m.targetId);
    return out;
}
bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }
GameState makeP249() {
    GameState s = makeP245Sideline();
    s.getPlayer(12).stats.strength = 4;          // nosič silnější ⇒ blitz se 2 kostkami proti (srazí ~1/4, brána by ho zakázala)
    s.getPlayer(12).skills.add(SkillName::Block); // i s asistencí souseda (1 kostka) srazí jen POW a Stumble = 1/3 < 1/2
    Player& o = s.getPlayer(13);                 // jiný soupeř, na kterého blitz dosáhne
    o.id = 13; o.teamSide = TeamSide::AWAY; o.state = PlayerState::STANDING; o.position = {12, 7};
    o.stats = {5, 3, 3, 9}; o.movementRemaining = 5; o.hasMoved = false; o.hasActed = false;
    return s;
}
}  // namespace

TEST(MacroActions, P249NobodyNextToTheCarrierBlitzGoesOnlyOnHimDespiteTheGate) {
    GameState s = makeP249();
    const auto off = blitzTargets(s, kP249CarrierBlitzFirst);
    EXPECT_TRUE(has(off, 13)) << "pozitivní kontrola: bez P249 se nabízí blitz na jiného soupeře";
    EXPECT_FALSE(has(off, 12)) << "pozitivní kontrola: bez P249 brána blitz na nosiče (šance < 1/2) zakáže";
    const auto on = blitzTargets(s, 0);
    EXPECT_TRUE(has(on, 12)) << "B4: brána nesmí jít proti blitzu na nosiče, ke kterému nikdo nesousedí";
    EXPECT_FALSE(has(on, 13)) << "B4: blitz se neutrácí jinde";
}

TEST(MacroActions, P249TeammateWhoCanBlockTheCarrierLeavesTheGateInForce) {
    GameState s = makeP249();
    Player& n = s.getPlayer(4);
    n.position = {10, 1};                        // stojí u nosiče (9,0) ⇒ blok zdarma, B4 neplatí
    auto on = blitzTargets(s, 0);
    EXPECT_FALSE(has(on, 12)) << "u nosiče stojí náš ⇒ brána platí dál";
    n.state = PlayerState::PRONE;                // leží bez Jump Up ⇒ blokovat nesmí (ř. 8200-8204) ⇒ B4 platí
    on = blitzTargets(s, 0);
    EXPECT_TRUE(has(on, 12)) << "ležící bez Jump Up se za souseda nepočítá";
    EXPECT_FALSE(has(on, 13));
    n.skills.add(SkillName::JumpUp);             // s Jump Up smí blokovat z lehu ⇒ B4 neplatí
    on = blitzTargets(s, 0);
    EXPECT_FALSE(has(on, 12)) << "ležící s Jump Up nosiče zablokuje sám ⇒ brána platí";
}

// =============================================================
// P248 (uživatel 4.11.2026): lovec (AG ≥ 4 + Strip Ball + Wrestle) je vzácný — chránit. Blok mimo nosiče jen
// s revanší (nejhorší ranou soupeře na lovce v příštím tahu) ≤ 0,30 (do 5.11. 0,15); v obraně číhá co nejblíž nosiči za hradbou.
// =============================================================
namespace {
Player& p248Put(GameState& s, int id, TeamSide side, Position pos, PlayerStats st) {
    Player& p = s.getPlayer(id);
    p.id = id; p.teamSide = side; p.state = PlayerState::STANDING; p.position = pos;
    p.stats = st; p.movementRemaining = st.movement; p.hasMoved = false; p.hasActed = false;
    return p;
}
void makeHunter(Player& h) {
    h.skills.add(SkillName::Block); h.skills.add(SkillName::Dodge);
    h.skills.add(SkillName::StripBall); h.skills.add(SkillName::Wrestle);
}
bool offersBlock(const GameState& s, int att, int def) {
    std::vector<Macro> m;
    getAvailableMacros(s, m);
    for (const auto& x : m) if (x.type == MacroType::BLOCK && x.playerId == att && x.targetId == def) return true;
    return false;
}
}  // namespace

TEST(MacroActions, P248HunterBlocksOffTheCarrierOnlyWithLowRevenge) {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    Player& h = p248Put(s, 3, TeamSide::HOME, {10, 7}, {8, 3, 4, 7});
    makeHunter(h);
    p248Put(s, 2, TeamSide::HOME, {12, 7}, {6, 3, 3, 8});      // asistuje lovci i při revanši (stojí u soupeře 13)
    p248Put(s, 13, TeamSide::AWAY, {11, 7}, {6, 3, 3, 8});     // cíl bloku, není nosič
    p248Put(s, 12, TeamSide::AWAY, {22, 12}, {6, 3, 3, 8});    // soupeřův nosič daleko
    s.ball = BallState::carried({22, 12}, 12);
    ASSERT_EQ(blockDiceCount(s, s.getPlayer(13), h), -2) << "fixtura: revanš cíle jen 2 kostky proti němu";
    EXPECT_TRUE(offersBlock(s, 3, 13)) << "revanš ≤ 0,30 ⇒ lovec smí blokovat (využít aktivaci)";
    p248Put(s, 14, TeamSide::AWAY, {15, 4}, {7, 3, 3, 8});     // volný soupeř, který lovce v příštím tahu blitzne na 1 kostku
    EXPECT_FALSE(offersBlock(s, 3, 13)) << "revanš nad mezí ⇒ lovec se nebije";
    setExtraFeaturesOff(kP248HunterGuard);
    EXPECT_TRUE(offersBlock(s, 3, 13)) << "pozitivní kontrola: bez P248 se blok nabízí";
    setExtraFeaturesOff(0);
    h.skills = SkillSet{};
    h.skills.add(SkillName::Block);
    EXPECT_TRUE(offersBlock(s, 3, 13)) << "obyčejný hráč (ne lovec) blokuje jako dřív";
}

TEST(MacroActions, P248HunterLurksBehindTheWallNotNextToTheCarrier) {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    p248Put(s, 1, TeamSide::HOME, {4, 7}, {6, 3, 3, 8});       // pojistka (první volný s MA 6)
    Player& h = p248Put(s, 2, TeamSide::HOME, {6, 9}, {8, 3, 4, 7});   // lovec = druhý volný ⇒ dnes značkovač u nosiče
    makeHunter(h);
    p248Put(s, 12, TeamSide::AWAY, {13, 7}, {6, 4, 3, 8});     // soupeřův nosič; 5.11. (mez 0,30): ST 4, ať je u něj opravdu rána (2 kostky)
    s.ball = BallState::carried({13, 7}, 12);
    auto hunterTarget = [&](unsigned off) {
        setExtraFeaturesOff(off);
        std::vector<Macro> m;
        getAvailableMacros(s, m);
        setExtraFeaturesOff(0);
        for (const auto& x : m) if (x.type == MacroType::REPOSITION && x.playerId == 2) return x.targetPos;
        return Position{-1, -1};
    };
    auto threatAt = [&](Position at) {
        GameState sim = s;
        sim.getPlayer(2).position = at;
        return blitzThreat(sim, sim.getPlayer(2));
    };
    const Position oldT = hunterTarget(kP248HunterGuard), newT = hunterTarget(0);
    ASSERT_TRUE(oldT.isOnPitch() && newT.isOnPitch());
    EXPECT_GT(threatAt(oldT), 0.30) << "pozitivní kontrola: bez P248 jde lovec k nosiči pod ránu";
    EXPECT_LE(threatAt(newT), 0.30) << "s P248 stojí, kde ho soupeř dobře nedosáhne";
    EXPECT_GT(newT.distanceTo(s.getPlayer(12).position), 1) << "ne v kontaktu s nosičem";
}

TEST(MacroActions, P248HunterDoesNotBlitzOffTheCarrierIntoRevenge) {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    Player& h = p248Put(s, 3, TeamSide::HOME, {6, 7}, {8, 3, 4, 7});   // jediný, kdo blitz může
    makeHunter(h);
    s.getPlayer(1).hasActed = true;                            // hráč 1 výchozího stavu už hrál (jinak blitzne místo lovce)
    p248Put(s, 13, TeamSide::AWAY, {10, 7}, {6, 2, 3, 8});     // slabý cíl, není nosič (1 kostka pro nás)
    p248Put(s, 14, TeamSide::AWAY, {13, 4}, {7, 3, 3, 8});     // volný soupeř — revanš na lovce po blitzu
    p248Put(s, 12, TeamSide::AWAY, {22, 12}, {6, 3, 3, 8});
    s.ball = BallState::carried({22, 12}, 12);
    auto blitzOn13 = [&](unsigned off) {
        setExtraFeaturesOff(off);
        std::vector<Macro> m;
        getAvailableMacros(s, m);
        setExtraFeaturesOff(0);
        for (const auto& x : m) if (x.type == MacroType::BLITZ && x.targetId == 13) return true;
        return false;
    };
    EXPECT_TRUE(blitzOn13(kP248HunterGuard)) << "pozitivní kontrola: bez P248 lovec blitzuje";
    EXPECT_FALSE(blitzOn13(0)) << "revanš na lovce po blitzu nad mezí ⇒ lovec neblitzuje mimo nosiče";
}

// =============================================================
// P249b (uživatel 4.11.2026: „i když je šance pod polovinu jen málo — stále preferuji zkusit jej srazit“; „Grunner
// na nosiče … jde vždy na 2 proti — vyhýbá se 3 proti“): blok na soupeřova nosiče i na 1 kostku bez Block a na 2 proti.
// =============================================================
TEST(MacroActions, P249bBlockOnTheCarrierWithAnyChanceButNeverThreeAgainst) {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    p248Put(s, 1, TeamSide::HOME, {2, 2}, {6, 3, 3, 8});
    Player& a = p248Put(s, 2, TeamSide::HOME, {10, 7}, {6, 3, 3, 8});    // bez Block
    Player& c = p248Put(s, 12, TeamSide::AWAY, {11, 7}, {6, 3, 3, 8});
    p248Put(s, 13, TeamSide::AWAY, {20, 3}, {6, 3, 3, 8});
    s.ball = BallState::carried({11, 7}, 12);
    ASSERT_EQ(blockDiceCount(s, a, c), 1);
    setExtraFeaturesOff(kP249bCarrierBlock);
    EXPECT_FALSE(offersBlock(s, 2, 12)) << "pozitivní kontrola: bez P249b 1 kostka bez Block neprojde";
    setExtraFeaturesOff(0);
    EXPECT_TRUE(offersBlock(s, 2, 12)) << "1 kostka na nosiče: zkusit";
    s.ball = BallState::carried({20, 3}, 13);
    EXPECT_FALSE(offersBlock(s, 2, 12)) << "mimo nosiče platí dál: 1 kostka bez Block ne";
    s.ball = BallState::carried({11, 7}, 12);
    c.stats.strength = 4;
    ASSERT_EQ(blockDiceCount(s, a, c), -2);
    EXPECT_TRUE(offersBlock(s, 2, 12)) << "2 proti na nosiče: zkusit";
    c.stats.strength = 7;
    ASSERT_EQ(blockDiceCount(s, a, c), -3);
    EXPECT_FALSE(offersBlock(s, 2, 12)) << "3 proti nikdy";
}

// =============================================================
// SSOT 5.11.2026 (revize P249): odhad šance blitzu a rizika bloku četl o Wrestle obránce pravidlo z doby PŘED
// rozhodnutím uživatele 16.10.2026 („pokud má obránce wrestle a útočník block — tak obránce použije“), resolver už
// podle nového. Ř. 8670-8676: Wrestle při Both Down položí oba „even if one or both have the Block skill“.
// Útočník s Block, obránce s Block + Wrestle, 1 kostka: Both Down = oba na zemi (obránce Wrestle použije).
// =============================================================
TEST(MacroActions, OddsReadTheSameWrestleChoiceAsTheResolver) {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    p248Put(s, 1, TeamSide::HOME, {2, 2}, {6, 3, 3, 8});
    Player& a = p248Put(s, 2, TeamSide::HOME, {10, 7}, {6, 3, 3, 8});
    a.skills.add(SkillName::Block);
    Player& d = p248Put(s, 12, TeamSide::AWAY, {11, 7}, {6, 3, 3, 8});
    d.skills.add(SkillName::Block); d.skills.add(SkillName::Wrestle);
    p248Put(s, 13, TeamSide::AWAY, {20, 3}, {6, 3, 3, 8});
    s.ball = BallState::carried({20, 3}, 13);
    ASSERT_TRUE(defenderWouldWrestle(a, d, false)) << "resolver: obránce s Wrestle proti útočníkovi s Block použije";
    const Macro blk{MacroType::BLOCK, 2, 12, {-1, -1}};
    EXPECT_NEAR(macroDirectRisk(s, blk), 2.0 / 6.0, 1e-9) << "Attacker Down + Both Down (Wrestle položí i útočníka)";
    s.ball = BallState::carried({11, 7}, 12);        // obránce nosič: Both Down ⇒ oba na zemi ⇒ míč pryč
    EXPECT_NEAR(blitzKnockOddsForTest(s, a, d), 3.0 / 6.0, 1e-9) << "Defender Down + Stumbles + Both Down (Wrestle)";
}

// =============================================================
// P249e/f (uživatel 5.11.2026): „blitz jako poslední akce — po blitzu na nosiče musí zůstat jeden, co zvedne míč,
// a další, co mu udělají zeď nebo klec“ (e); „jestliže je riziko přes třetinu, AI šanci zahodí, ale člověk se po ní
// vrhne — uprav, ať i AI bere i tyto šance“ (f).
// =============================================================
TEST(MacroActions, P249fCarrierBlitzIgnoresTheDodgeCap) {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    s.homeTeam.turnNumber = 3; s.awayTeam.turnNumber = 3;
    p248Put(s, 1, TeamSide::HOME, {2, 2}, {6, 3, 3, 8});             // další nehraný ⇒ není poslední aktivace
    p248Put(s, 2, TeamSide::HOME, {10, 7}, {6, 3, 2, 8});            // blitzující AG 2 v zóně soupeře 13 ⇒ úhyb k nosiči 5+ a horší
    p248Put(s, 13, TeamSide::AWAY, {10, 8}, {6, 3, 3, 8});
    p248Put(s, 12, TeamSide::AWAY, {12, 7}, {6, 3, 3, 8});           // nosič
    s.ball = BallState::carried({12, 7}, 12);
    setExtraFeaturesOff(kP249fCarrierNoDodgeCap);
    EXPECT_FALSE(offersBlitzOn(s, 12)) << "pozitivní kontrola: strop úhybu (5+ a horší) blitz na nosiče dřív zakázal";
    setExtraFeaturesOff(0);
    EXPECT_TRUE(offersBlitzOn(s, 12)) << "P249f: na nosiče i s rizikem nad třetinu";
}

TEST(MacroActions, P249eReserveIsThePickerAndTwoForTheWall) {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    p248Put(s, 1, TeamSide::HOME, {2, 2}, {6, 3, 3, 8});              // daleko
    p248Put(s, 2, TeamSide::HOME, {10, 7}, {6, 3, 3, 8});             // blitzující (nejblíž, volný)
    p248Put(s, 3, TeamSide::HOME, {9, 9}, {6, 3, 3, 8});
    p248Put(s, 4, TeamSide::HOME, {8, 5}, {6, 3, 3, 8});
    p248Put(s, 5, TeamSide::HOME, {7, 7}, {6, 3, 3, 8});
    p248Put(s, 6, TeamSide::HOME, {4, 12}, {6, 3, 3, 8});
    Player& acted = p248Put(s, 7, TeamSide::HOME, {11, 9}, {6, 3, 3, 8});
    acted.hasActed = true;                                            // už hrál ⇒ do zálohy ne
    p248Put(s, 12, TeamSide::AWAY, {12, 7}, {6, 3, 3, 8});
    s.ball = BallState::carried({12, 7}, 12);
    std::vector<int> r;
    carrierBlitzReserve(s, r);
    ASSERT_EQ(r.size(), 3u) << "zvedač + 2 na zeď (A18)";
    std::sort(r.begin(), r.end());
    EXPECT_EQ(r, (std::vector<int>{3, 4, 5})) << "tři nehraní nejblíž nosiči, bez blitzujícího a bez toho, kdo hrál";
}

TEST(MacroActions, P249NeighbourWhoseBlockIsNotOfferedDoesNotStopTheBlitz) {
    // 5.11.2026: soused, kterému se blok na nosiče nenabídne (3 proti, P227/P249b), se za „blokuje zdarma“ nepočítá ⇒ B4.
    GameState s = makeP249();
    Player& n = s.getPlayer(4);
    n.position = {10, 1};                        // stojí u nosiče (9,0), nosič ST 4
    n.stats.strength = 1;                        // 4 > 2 × 1 ⇒ 3 proti
    ASSERT_EQ(blockDiceCount(s, n, s.getPlayer(12)), -3);
    const auto on = blitzTargets(s, 0);
    EXPECT_TRUE(has(on, 12)) << "nikdo ho reálně nezablokuje ⇒ B4: blitz na nosiče, brána proti němu nejde";
    EXPECT_FALSE(has(on, 13));
}

// =============================================================
// P250 (uživatel 5.11.2026; rozbor A18: vyražený míč zvedneme jen v ~40 %, turnover 15× na úhybu cestou, 6× na
// zvednutí): zvedač podle šance celé akce; „pokud by se mělo zvedat s vysokým rizikem, je lepší míč obestoupit“.
// =============================================================
namespace {
GameState makeP250() {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    p248Put(s, 1, TeamSide::HOME, {2, 2}, {6, 3, 3, 8});
    p248Put(s, 2, TeamSide::HOME, {11, 8}, {6, 3, 3, 8});     // vedle míče, ale v zóně soupeře 13 ⇒ úhyb (3+)
    p248Put(s, 3, TeamSide::HOME, {14, 8}, {6, 3, 3, 8});     // dvě pole od míče, cesta bez hodu
    p248Put(s, 13, TeamSide::AWAY, {10, 9}, {6, 3, 3, 8});
    s.ball = BallState::onGround({12, 7});
    return s;
}
int firstPicker(const GameState& s, uint64_t off) {
    setExtraFeaturesOff(off);
    std::vector<Macro> m;
    getAvailableMacros(s, m);
    setExtraFeaturesOff(0);
    for (const auto& x : m) if (x.type == MacroType::PICKUP) return x.playerId;
    return -1;
}
}  // namespace

TEST(MacroActions, P250PickerIsTheCheapestWholeActionNotTheNearest) {
    GameState s = makeP250();
    EXPECT_EQ(firstPicker(s, kP250PickerPathRisk), 2) << "pozitivní kontrola: dřív nejbližší (úhyb cestou se nepočítal)";
    EXPECT_EQ(firstPicker(s, 0), 3) << "P250: zvedá ten, kdo dojde bez hodu (2/3 × zvednutí < zvednutí − 1 pole)";
}

TEST(MacroActions, P250SurroundTheLooseBallIsOffered) {
    GameState s = makeP250();
    p248Put(s, 4, TeamSide::HOME, {16, 4}, {6, 3, 3, 8});
    auto surround = [&](uint64_t off) {
        setExtraFeaturesOff(off);
        std::vector<Macro> m;
        getAvailableMacros(s, m);
        setExtraFeaturesOff(0);
        int n = 0;
        for (const auto& x : m)
            if (x.type == MacroType::REPOSITION && x.targetPos.distanceTo(s.ball.position) == 1 && x.playerId == 4) ++n;
        return n;
    };
    const int before = surround(kP250Surround);
    EXPECT_EQ(surround(0), before + 1) << "P250: navíc přesun bez hodu na pole vedle volného míče (dřív " << before << ")";
}

// ===== P302 (uživatel 11.11.2026): „postupné změny a každou změřit — … můžeš následně spočítat zvednutí míče soupeřem“ =====
// Měřidlo A18: nejlepší šance soupeře zvednout volný míč v jeho PŘÍŠTÍM tahu = doběh bez pádu (plný pohyb + GFI,
// úhyby) × zvednutí (6 − AG + zóny na míči, Sure Hands = osobní přehoz). Týmový přehoz se nepočítá (jako P250a).
namespace {
GameState makeP302() {
    GameState s = makeMinimalState();
    s.activeTeam = TeamSide::HOME;
    s.getPlayer(1).position = {2, 2};                         // makeMinimalState ho staví na (10,7) — na míč
    p248Put(s, 13, TeamSide::AWAY, {12, 7}, {6, 3, 3, 8});   // dvě pole od míče, cesta bez hodu
    s.ball = BallState::onGround({10, 7});
    return s;
}
}  // namespace

TEST(OpponentPickupChance, P302FreeBallWithoutZonesIsTheBarePickupRoll) {
    GameState s = makeP302();
    EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), 4.0 / 6.0, 1e-9) << "AG3 zvedá na 3+";
}

TEST(OpponentPickupChance, P302OurZoneOnTheBallMakesThePickupHarder) {
    GameState s = makeP302();
    p248Put(s, 1, TeamSide::HOME, {9, 7}, {6, 3, 3, 8});      // zóna na míči, ne na cestě soupeře
    EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), 3.0 / 6.0, 1e-9) << "jedna zóna ⇒ 4+";
    s.getPlayer(13).skills.add(SkillName::SureHands);
    EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), 0.5 + 0.5 * 0.5, 1e-9) << "Sure Hands = osobní přehoz";
}

TEST(OpponentPickupChance, P302ADodgeOnTheWayLowersTheChance) {
    GameState s = makeP302();
    const double free = opponentPickupChance(s, TeamSide::AWAY);
    p248Put(s, 1, TeamSide::HOME, {12, 8}, {6, 3, 3, 8});     // soupeř musí z naší zóny uhnout
    const double marked = opponentPickupChance(s, TeamSide::AWAY);
    EXPECT_LT(marked, free) << "úhyb cestou se počítá (zvednutí samo zůstává 3+)";
    EXPECT_GT(marked, 0.0);
}

TEST(OpponentPickupChance, P302OutOfReachOrHeldBall) {
    GameState s = makeP302();
    s.getPlayer(13).position = {25, 7};                        // 15 polí > 6 + 2 GFI
    EXPECT_EQ(opponentPickupChance(s, TeamSide::AWAY), 0.0);
    s.ball = BallState::carried({25, 7}, 13);
    EXPECT_LT(opponentPickupChance(s, TeamSide::AWAY), 0.0) << "míč není volný ⇒ −1 (neplatí)";
}

// P304 bod 5 (uživatel 17.11.2026 „ano“): soupeř v příštím tahu nevstává ani nevyráží zdarma — vstávání pod MA 3 na 4+
// (ř. 690-695), Bone Head 2+ (ř. 7975-7986), Really Stupid 4+ / 2+ se spoluhráčem (ř. 8388-8396), Wild Animal 4+ na
// pohyb (ř. 8662-8669), Take Root 2+ a zakořeněný stojí (ř. 8572-8584). Dřív měřidlo počítalo každého, jako by šel.
TEST(OpponentPickupChance, P304BigGuyChecksScaleTheChance) {
    const double bare = 4.0 / 6.0;
    struct Case { SkillName skill; double pass; const char* what; };
    for (const Case c : {Case{SkillName::BoneHead, 5.0 / 6.0, "Bone Head 2+"},
                         Case{SkillName::ReallyStupid, 3.0 / 6.0, "Really Stupid sám 4+"},
                         Case{SkillName::WildAnimal, 3.0 / 6.0, "Wild Animal na pohyb 4+"},
                         Case{SkillName::TakeRoot, 5.0 / 6.0, "Take Root 2+"}}) {
        GameState s = makeP302();
        s.getPlayer(13).skills.add(c.skill);
        EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), c.pass * bare, 1e-9) << c.what;
        setExtraFeaturesOff(kP304bActivation);   // rameno měření: vypnuto = jako dřív
        EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), bare, 1e-9) << c.what << " (rameno vypnuto)";
        setExtraFeaturesOff(0);
    }
    GameState s = makeP302();
    s.getPlayer(13).skills.add(SkillName::ReallyStupid);
    p248Put(s, 14, TeamSide::AWAY, {12, 6}, {6, 3, 3, 8}).skills.add(SkillName::NoHands);   // stojí vedle, sám nezvedne
    EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), 5.0 / 6.0 * bare, 1e-9) << "spoluhráč vedle ⇒ 2+";
    s.getPlayer(14).skills.add(SkillName::ReallyStupid);
    EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), 3.0 / 6.0 * bare, 1e-9) << "Really Stupid spoluhráč nepomáhá";
}

TEST(OpponentPickupChance, P304RootedPlayerDoesNotWalk) {
    GameState s = makeP302();
    s.getPlayer(13).skills.add(SkillName::TakeRoot);
    s.getPlayer(13).rooted = true;
    s.getPlayer(13).movementRemaining = 0;
    EXPECT_EQ(opponentPickupChance(s, TeamSide::AWAY), 0.0) << "zakořeněný má MA 0 až do konce drivu";
}

TEST(OpponentPickupChance, P304ProneUnderThreeMovementRollsToStand) {
    GameState s = makeP302();
    p248Put(s, 13, TeamSide::AWAY, {11, 7}, {0, 3, 3, 8});     // stojí, MA 0 ⇒ k míči jen 1 GFI
    const double gfiOnly = opponentPickupChance(s, TeamSide::AWAY);
    ASSERT_GT(gfiOnly, 0.0);
    p248Put(s, 13, TeamSide::AWAY, {11, 7}, {2, 3, 3, 8}).state = PlayerState::PRONE;   // vstane na 4+, pak 1 GFI
    EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), 0.5 * gfiOnly, 1e-9) << "MA pod 3 vstává na 4+";
    s.getPlayer(13).skills.add(SkillName::JumpUp);
    EXPECT_NEAR(opponentPickupChance(s, TeamSide::AWAY), 4.0 / 6.0, 1e-9) << "Jump Up vstane zdarma, MA 2 stačí";
    GameState t = makeP302();
    t.getPlayer(13).state = PlayerState::PRONE;                 // MA 6: vstání za 3 pole bez hodu
    EXPECT_NEAR(opponentPickupChance(t, TeamSide::AWAY), 4.0 / 6.0, 1e-9) << "od MA 3 se na vstání nehází";
}

// P302 krok 2 (12.11.2026): obestoupit volný míč na pole, které soupeři zvednutí NEJVÍC ztíží (krok 1 změřil, že
// obestoupení na nejbližší pole škodí: +0,022 šance soupeře, +2σ). A nabídnout ho jen, když šanci soupeře sníží.
namespace {
// Přesuny hráče `playerId` na pole vedle míče s vypnutými rysy `off` (P305: jeden pomocník pro oba testy).
std::vector<Position> surroundMovesOf(const GameState& s, int playerId, uint64_t off) {
    setExtraFeaturesOff(off);
    std::vector<Macro> m;
    getAvailableMacros(s, m);
    setExtraFeaturesOff(0);
    std::vector<Position> out;
    for (const auto& x : m)
        if (x.type == MacroType::REPOSITION && x.playerId == playerId && x.targetPos.distanceTo(s.ball.position) == 1)
            out.push_back(x.targetPos);
    return out;
}
Position surroundTargetOf(const GameState& s, int playerId, uint64_t off) {
    const auto v = surroundMovesOf(s, playerId, off);
    return v.empty() ? Position{-1, -1} : v.front();
}
}  // namespace

TEST(MacroActions, P302SurroundTakesTheSquareThatHurtsTheOpponentsPickupMost) {
    GameState s = makeP302();                                   // míč (10,7), soupeřův zvedač 13 na (12,7)
    p248Put(s, 4, TeamSide::HOME, {7, 7}, {6, 3, 3, 8});       // náš hráč tři pole západně od míče
    const Position oldT = surroundTargetOf(s, 4, kP302SurroundWorst);
    ASSERT_GE(oldT.x, 0) << "fixtura: obestoupení se nabízí";
    EXPECT_EQ(oldT.distanceTo(Position{7, 7}), 2) << "pozitivní kontrola: dřív nejbližší pole u míče";
    const Position newT = surroundTargetOf(s, 4, 0);
    ASSERT_GE(newT.x, 0);
    EXPECT_EQ(newT.distanceTo(Position{12, 7}), 1) << "P302: pole u míče i u soupeřova zvedače — zóna na míči a úhyb";
    GameState t = s;
    t.getPlayer(4).position = newT;
    GameState u = s;
    u.getPlayer(4).position = oldT;
    EXPECT_LT(opponentPickupChance(t, TeamSide::AWAY), opponentPickupChance(u, TeamSide::AWAY));
}

TEST(MacroActions, P302NoSurroundWhenItDoesNotLowerTheOpponentsChance) {
    GameState s = makeP302();
    s.getPlayer(13).position = {25, 14};                        // soupeř na míč nedosáhne ⇒ šance 0, nic se nesníží
    p248Put(s, 4, TeamSide::HOME, {7, 7}, {6, 3, 3, 8});
    // přesuny hráče 4 na pole u míče (nabízí je i jiný generátor, proto počty)
    auto count = [&](uint64_t off) { return static_cast<int>(surroundMovesOf(s, 4, off).size()); };
    const int noSurround = count(kP250Surround);
    EXPECT_EQ(count(kP302SurroundWorst), noSurround + 1) << "pozitivní kontrola: dřív se obestoupení nabízelo vždy";
    EXPECT_EQ(count(0), noSurround) << "P302: přesun, který soupeři nic neztíží, se nenabízí";
}

// ===== P253 (uživatel 6.11.2026): přihrávka se cení s přehozy, přednost mají Pass a Catch =====
// „při klasické přihrávce ano — ať se zvýší pravděpodobnost úspěchu — ale preferovat má skill pass a catch, co mají
// reroll bez týmového“. Dřív brána cenila hod × chycení BEZ přehozů, ačkoli engine (P247) přehazuje.

TEST(PassCompletionChance, P253TeamRerollIsSharedBetweenTheThrowAndTheCatch) {
    // p = 1/2, q = 2/3, bez skillů, týmový přehoz: přesná napoprvé ⇒ přehoz na chycení; jinak padne na hod
    const PassChance c = passCompletionChance(0.5, 2.0 / 3.0, false, false, true, false, false);
    const double q2 = 2.0 / 3.0 + (1.0 / 3.0) * (2.0 / 3.0);
    EXPECT_NEAR(c.withTeam, 0.5 * q2 + 0.5 * 0.5 * (2.0 / 3.0), 1e-9);
    EXPECT_NEAR(c.skillOnly, 0.5 * (2.0 / 3.0), 1e-9);
}

TEST(PassCompletionChance, P253PassAndCatchRerollWithoutTheTeamReroll) {
    const PassChance c = passCompletionChance(0.5, 0.5, true, true, false, false, false);
    EXPECT_NEAR(c.skillOnly, 0.75 * 0.75, 1e-9);
    EXPECT_NEAR(c.withTeam, c.skillOnly, 1e-9);   // bez týmového přehozu stejné
}

TEST(PassCompletionChance, P253LonerHalvesOnlyTheTeamReroll) {
    const PassChance c = passCompletionChance(0.5, 1.0, false, false, true, true, false);
    EXPECT_NEAR(c.withTeam, 0.5 + 0.5 * 0.5 * 0.5, 1e-9);   // ř. 8287-8290: Loner 4+
    const PassChance hand = passCompletionChance(-1.0, 0.5, false, false, true, false, true);
    EXPECT_NEAR(hand.withTeam, 0.5 + 0.5 * 0.5 * 0.5, 1e-9);   // předání: jen chycení, Loner chytače
}

namespace {
GameState p253PassState() {
    GameState state = makeMinimalState();
    state.getPlayer(1).position = {5, 7};
    state.getPlayer(1).stats = {6, 3, 3, 8};      // AG3
    state.ball = BallState::carried({5, 7}, 1);
    state.homeTeam.passUsedThisTurn = false;
    state.homeTeam.turnNumber = 1;                 // žádná nouze
    return state;
}
void p253Receiver(GameState& state, int id, Position at) {
    Player& p = state.getPlayer(id);
    p.id = id;
    p.teamSide = TeamSide::HOME;
    p.state = PlayerState::STANDING;
    p.position = at;
    p.stats = {6, 3, 3, 8};                        // AG3
    p.movementRemaining = 6;
}
bool p253Offered(const GameState& state, int targetId) {
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    for (auto& m : macros)
        if (m.type == MacroType::PASS_ACTION && m.targetId == targetId) return true;
    return false;
}
}  // namespace

TEST(MacroActions, P253ShortPassIsOfferedWhenTheTeamRerollMakesItLikely) {
    // AG3 → AG3, 5 polí (krátká, 4+), volno: bez přehozů 1/2 × 2/3 = 0,33 (dřív odmítnuto);
    // s týmovým přehozem 0,61 ⇒ nabídnout.
    GameState state = p253PassState();
    p253Receiver(state, 2, {10, 7});
    EXPECT_TRUE(p253Offered(state, 2));
}

TEST(MacroActions, P253WithoutRerollsTheSamePassIsStillRefused) {
    GameState state = p253PassState();
    state.homeTeam.rerolls = 0;
    p253Receiver(state, 2, {10, 7});
    EXPECT_FALSE(p253Offered(state, 2)) << "bez přehozů 0,33 < 0,5";
}

TEST(MacroActions, P253ACatchReceiverIsPreferredOverOneNeedingTheTeamReroll) {
    // rychlá přihrávka (3 pole, 3+): hráč 2 s Catch 2/3 × 8/9 = 0,59 jen se skillem; hráč 3 bez Catch 0,44
    // jen se skillem, s týmovým přehozem 0,74. Uživatel: přednost má ten, kdo týmový přehoz nespotřebuje.
    GameState state = p253PassState();
    p253Receiver(state, 2, {8, 7});
    state.getPlayer(2).skills.add(SkillName::Catch);
    p253Receiver(state, 3, {8, 9});
    EXPECT_TRUE(p253Offered(state, 2));
    EXPECT_FALSE(p253Offered(state, 3));
}

TEST(MacroActions, P253WithoutACatchReceiverTheTeamRerollPassIsOffered) {
    // pozitivní kontrola k testu výš: bez hráče s Catch se nabídne i přihrávka stojící na týmovém přehozu
    GameState state = p253PassState();
    p253Receiver(state, 3, {8, 9});
    EXPECT_TRUE(p253Offered(state, 3));
}

TEST(MacroActions, P253ATeamRerollReceiverCloserToTheEndzoneIsStillOffered) {
    // review P253: přednost skillů jen tam, kde skill-nabídka vede aspoň stejně blízko k endzóně. Hráč 2 s Catch
    // (8,7) jde jen se skillem; hráč 3 bez Catch (9,9) je dál vpřed a jde jen s týmovým přehozem (krátká 4+:
    // 1/2 × 8/9 + 1/2 × 1/2 × 2/3 = 0,61) — nesmí ho schovat horší plán.
    GameState state = p253PassState();
    p253Receiver(state, 2, {8, 7});
    state.getPlayer(2).skills.add(SkillName::Catch);
    p253Receiver(state, 3, {9, 9});
    EXPECT_TRUE(p253Offered(state, 2));
    EXPECT_TRUE(p253Offered(state, 3));
}

// ⭐ N23 (uživatel 1.12.2026: „1 ano“ k „hledání nesmí vést nosiče přes 2 a víc úhybů, dokud jde rána na toho, kdo ho
//   drží v zóně“; „napřed dořešit potíže a pak posunout nosiče“). ab14 g0009 p2 k6: nosič ve třech zónách šel ADVANCE
//   přes dva úhyby (druhý padl, míč ztracen), i když spoluhráč stál vedle markujícího. Požadavek: dokud je rána na
//   soupeře vedle nosiče v nabídce, ADVANCE s 2+ úhyby v nabídce není; po ráně (hráč odehrál) se vrátí. Bez rány na
//   markujícího (jen na jiného soupeře), s jedním úhybem, s ranou, kterou řadič zakazuje, a s vypnutým N23 zůstává.
namespace {
enum class N23Hitter { None, OnMarker, ElsewhereOnly, Blitzer };
struct N23Board {
    GameState s;
    explicit N23Board(N23Hitter hitter, bool oneMarker = false) {
        s = makeMinimalState();
        s.homeTeam.blitzUsedThisTurn = hitter != N23Hitter::Blitzer;
        s.homeTeam.turnNumber = 6;             // nosič musí spěchat (v 1. kole by ADVANCE stál na místě)
        Player& car = s.getPlayer(1);
        car.position = {10, 7}; car.stats = {5, 3, 2, 8}; car.movementRemaining = 5;
        s.ball = BallState::carried({10, 7}, 1);
        s.getPlayer(12).position = {11, 7};
        if (!oneMarker) {
            // tři v zónách vepředu + čtyři za nosičem: každé první pole je zase v zóně ⇒ objížďka s jedním úhybem není
            for (auto [id, x, y] : {std::tuple{13, 11, 6}, std::tuple{14, 11, 8}, std::tuple{15, 10, 5},
                                    std::tuple{16, 10, 9}, std::tuple{17, 8, 6}, std::tuple{18, 8, 8}})
                putPlayer(s, id, {static_cast<int8_t>(x), static_cast<int8_t>(y)}, TeamSide::AWAY, PlayerState::STANDING);
        }
        auto mine = [&](int x, int y, int ma) {
            putPlayer(s, 2, {static_cast<int8_t>(x), static_cast<int8_t>(y)}, TeamSide::HOME, PlayerState::STANDING);
            s.getPlayer(2).stats = {static_cast<int8_t>(ma), 5, 2, 9};   // ST5: 2 kostky i s asistencí soupeře
            s.getPlayer(2).movementRemaining = static_cast<int8_t>(ma);
        };
        if (hitter == N23Hitter::OnMarker) mine(10, 6, 4);
        if (hitter == N23Hitter::ElsewhereOnly) mine(7, 5, 4);     // vedle jen #17 na (8,6) — 2 pole od nosiče
        if (hitter == N23Hitter::Blitzer) mine(14, 2, 6);          // jen blitz, nikdo vedle soupeře
    }
    std::vector<Macro> offer() const { std::vector<Macro> m; getAvailableMacros(s, m); return m; }
    bool hitOffered(const std::vector<Macro>& m, MacroType t, bool onMarker) const {
        return std::any_of(m.begin(), m.end(), [&](const Macro& x) {
            return x.type == t && x.targetId > 0 &&
                   (s.getPlayer(x.targetId).position.distanceTo(s.getPlayer(1).position) == 1) == onMarker;
        });
    }
    // Kořen hledání vyřadí ADVANCE nosiče (n23DropsCarrierAdvance nad tím, co kořen smí hrát)?
    bool drops() const {
        const auto m = offer();
        EXPECT_TRUE(hasMacroType(m, MacroType::ADVANCE)) << "fixtura: ADVANCE musí být v nabídce";
        return n23DropsCarrierAdvance(s, m);
    }
};
}  // namespace

TEST(MacroActions, N23NoTwoDodgeAdvanceWhileAHitOnTheMarkerIsOffered) {
    N23Board b(N23Hitter::OnMarker);
    ASSERT_TRUE(b.hitOffered(b.offer(), MacroType::BLOCK, /*onMarker=*/true)) << "fixtura: rána na markujícího v nabídce";
    {
        P227Off off(kN23HitBeforeDodges);
        EXPECT_FALSE(b.drops()) << "pozitivní kontrola: bez N23 ADVANCE zůstává";
    }
    EXPECT_TRUE(b.drops()) << "N23: ADVANCE přes 2+ úhyby, dokud jde rána na markujícího";
    b.s.getPlayer(2).hasActed = true;   // rána proběhla (hráč odehrál) — markující dál stojí
    EXPECT_FALSE(b.drops()) << "po ráně se nosič smí pohnout („napřed dořešit potíže, pak posunout nosiče“)";
    N23Board last(N23Hitter::OnMarker);
    last.s.homeTeam.turnNumber = 8;
    EXPECT_TRUE(last.drops()) << "i v posledním tahu: ADVANCE do zóny nedojde, dva úhyby nic nekoupí";
}

TEST(MacroActions, N23CountsABlitzOnTheMarkerToo) {
    N23Board b(N23Hitter::Blitzer);
    const auto m = b.offer();
    ASSERT_TRUE(b.hitOffered(m, MacroType::BLITZ, /*onMarker=*/true)) << "fixtura: blitz na markujícího v nabídce";
    ASSERT_FALSE(b.hitOffered(m, MacroType::BLOCK, true)) << "fixtura: bez BLOCK, ať rozhoduje blitz";
    EXPECT_TRUE(b.drops());
}

TEST(MacroActions, N23KeepsTheAdvanceWithoutAHitOnTheMarkerWithOneDodgeOrWhenTheHitIsVetoed) {
    EXPECT_FALSE(N23Board(N23Hitter::None).drops()) << "bez rány ADVANCE zůstává";
    N23Board elsewhere(N23Hitter::ElsewhereOnly);
    const auto m = elsewhere.offer();
    ASSERT_TRUE(elsewhere.hitOffered(m, MacroType::BLOCK, /*onMarker=*/false)) << "fixtura: rána jen na jiného soupeře";
    ASSERT_FALSE(elsewhere.hitOffered(m, MacroType::BLOCK, /*onMarker=*/true));
    EXPECT_FALSE(elsewhere.drops()) << "rána na soupeře, který nosiče nedrží, N23 nespouští";
    N23Board one(N23Hitter::OnMarker, /*oneMarker=*/true);
    ASSERT_TRUE(one.hitOffered(one.offer(), MacroType::BLOCK, true));
    EXPECT_FALSE(one.drops()) << "jeden úhyb ⇒ N23 neplatí";
    // Rána, kterou kořen nesmí hrát (veto řadiče klece ji z `playable` vyřadilo), se nepočítá.
    N23Board vetoed(N23Hitter::OnMarker);
    auto playable = vetoed.offer();
    playable.erase(std::remove_if(playable.begin(), playable.end(),
                                  [](const Macro& x) { return x.type == MacroType::BLOCK; }), playable.end());
    EXPECT_FALSE(n23DropsCarrierAdvance(vetoed.s, playable)) << "zakázanou ránu N23 nepočítá (jinak nosič nesmí nic)";
}

// N23 se uplatní tam, kde se volí: na kořeni hledání (MacroMCTSSearch::search) mezi dětmi kořene ADVANCE nosiče není.
TEST(MacroActions, N23SearchRootDoesNotHoldTheCarrierAdvance) {
    N23Board b(N23Hitter::OnMarker);
    auto rootHasAdvance = [&]() {
        MCTSConfig cfg;
        cfg.maxIterations = 30;
        cfg.timeBudgetMs = 5000;
        MacroMCTSSearch search(nullptr, cfg, 42);
        search.search(b.s);
        const auto& ch = search.lastChildVisits();
        return std::any_of(ch.begin(), ch.end(), [](const MacroChildVisitInfo& c) {
            return c.macro.type == MacroType::ADVANCE && c.macro.playerId == 1;
        });
    };
    {
        P227Off off(kN23HitBeforeDodges);
        ASSERT_TRUE(rootHasAdvance()) << "pozitivní kontrola: bez N23 je ADVANCE dítětem kořene";
    }
    EXPECT_FALSE(rootHasAdvance()) << "N23: kořen ADVANCE přes 2+ úhyby nedrží, dokud jde rána na markujícího";
}

// P389 (uživatel 19.12.2026: „toto sjednoť na počítání podle kostek z místa kam dojde v plánu i exekuci“): nabídka cíle
//   blitzu počítá kostky z pole dopadu. Blitzující 1 (ST 4) na (8,7); host 15 (ST 5) vedle startu dává obránci asistenci
//   na startu všem cílům stejně. X (12,9): z pole dopadu 2 kostky. Y (12,3, u kraje +1): u jeho pole dopadu stojí
//   host 14 (ST 5) ⇒ asistence ⇒ 1 kostka. Ze startu oba 1 kostka a vyhrál by Y (kraj); z pole dopadu X.
TEST(MacroActions, BlitzOfferRanksTargetsByDiceFromTheLandingSquare) {
    GameState state = makeMinimalState();
    state.homeTeam.blitzUsedThisTurn = false;
    state.ball = BallState::onGround({1, 1});
    Player& b = state.getPlayer(1);
    b.position = {8, 7};
    b.stats = {6, 4, 3, 8};
    auto away = [&](int id, Position p, int st) {
        Player& q = state.getPlayer(id);
        q.id = id; q.teamSide = TeamSide::AWAY; q.state = PlayerState::STANDING;
        q.position = p; q.stats = {6, static_cast<int8_t>(st), 3, 8}; q.movementRemaining = 6;
    };
    away(12, {12, 9}, 3);   // X
    away(13, {12, 3}, 3);   // Y
    away(14, {12, 5}, 5);   // asistent u pole dopadu na Y
    away(15, {8, 8}, 5);    // asistent u startu
    ASSERT_EQ(blockDiceCount(state, b, state.getPlayer(12)), 1) << "ze startu X 1 kostka";
    ASSERT_EQ(blockDiceCount(state, b, state.getPlayer(13)), 1) << "ze startu Y 1 kostka";
    ASSERT_EQ(blitzDiceFromLanding(state, b, state.getPlayer(12)), 2) << "z pole dopadu X 2 kostky";
    ASSERT_EQ(blitzDiceFromLanding(state, b, state.getPlayer(13)), 1) << "z pole dopadu Y 1 kostka";
    EXPECT_EQ(offeredBlitzTarget(state), 12) << "nabídka podle kostek z pole dopadu";
}

// P389 kontrola H2 (19.12.2026): pomocník „bez hodu“ nesmí házet ani na aktivaci (Bone-head, Really Stupid, Wild Animal,
//   Take Root, Bloodlust — hody na začátku akce, action_resolver.cpp). Se samými jedničkami nedošel a blitz šel na 1 kostku.
TEST(MacroActions, N2LaneHelperNeverRollsForItsActivation) {
    // pomocník = kdo se hnul před blitzem (rozbalení makra na cíl v pruhu); blitzovat smí kdokoli (hod velkého hráče
    //   u blitzujícího pravidla dovolují), pomocníkem velký hráč nikdy
    auto helperOf = [](GameState s) {
        struct Sixes : DiceRollerBase {
            int rollD6() override { return 6; }
            int rollD8() override { return 1; }
        } dice;
        const MacroExpansionResult r = greedyExpandMacro(s, Macro{MacroType::BLITZ, -1, 12, {-1, -1}}, dice);
        for (const Action& a : r.actions) {
            if (a.type == ActionType::BLITZ) return -1;
            if (a.playerId > 0) return a.playerId;
        }
        return -1;
    };
    EXPECT_EQ(helperOf(n2State(3, true)), 3) << "pozitivní kontrola: bez dovednosti pomocníkem hráč 3";
    for (SkillName sk : {SkillName::BoneHead, SkillName::ReallyStupid, SkillName::WildAnimal, SkillName::TakeRoot,
                         SkillName::Bloodlust}) {
        GameState s = n2State(3, true);
        s.getPlayer(3).skills.add(sk);
        EXPECT_NE(helperOf(s), 3) << "pomocník s hodem na aktivaci (" << static_cast<int>(sk) << ")";
    }
}

// P389 kontrola M3 (19.12.2026; uživatel: „vždy musí počítat z místa sousedícího s cílem blocku při blitzu“): nejhorší
//   odpověď soupeře čte jeho BLITZ z pole vedle nás, ne z pole, kde soupeř stojí. Náš hráč 1 na (10,7), soupeř 12 (ST 3)
//   na (14,7) dosáhne blitzem. Náš 2 na (15,7) sousedí se startem soupeře (ze startu by nám dal asistenci ⇒ soupeř −2),
//   u pole vedle nás ne ⇒ cena stejná jako bez hráče 2.
TEST(MacroActions, WorstReplyReadsTheOpponentBlitzFromNextToUs) {
    auto make = [](bool mateAtStart) {
        GameState s = makeMinimalState();
        s.getPlayer(12).position = {14, 7};
        s.ball = BallState::onGround({1, 1});
        if (mateAtStart) {
            Player& m = s.getPlayer(2);
            m.id = 2; m.teamSide = TeamSide::HOME; m.state = PlayerState::STANDING;
            m.position = {15, 7}; m.stats = {6, 3, 3, 8};
        }
        return s;
    };
    const GameState clean = make(false), withMate = make(true);
    ASSERT_EQ(blockDiceCount(withMate, withMate.getPlayer(12), withMate.getPlayer(1)), -2) << "ze startu asistence nám";
    const double ref = worstReplyCostForTest(clean, clean.getPlayer(1), {10, 7});
    ASSERT_GT(ref, 0.0) << "pozitivní kontrola: soupeř dosáhne";
    EXPECT_DOUBLE_EQ(worstReplyCostForTest(withMate, withMate.getPlayer(1), {10, 7}), ref)
        << "blitz soupeře z pole vedle nás — hráč 2 u jeho startu nic nemění";
}

// P389 (19.12.2026, starší vada nalezená při M3): `worstReplyCost(p, q)` hodnotí pole `q`, ale kostky počítal s `p` na jeho
//   současném poli. Soupeř 13 na (9,3) sousedí s `q` = (10,3), ne s (10,7), kde náš 1 stojí ⇒ blok soupeře 12 z (11,3)
//   na `q` má jeho asistenci (2 kostky), cena vyšší než bez hráče 13.
TEST(MacroActions, WorstReplyPricesTheSquareBeingJudged) {
    auto make = [](bool helper) {
        GameState s = makeMinimalState();
        s.getPlayer(12).position = {11, 3};
        s.ball = BallState::onGround({1, 14});
        if (helper) {
            Player& h = s.getPlayer(13);
            h.id = 13; h.teamSide = TeamSide::AWAY; h.state = PlayerState::STANDING;
            h.position = {9, 3}; h.stats = {6, 3, 3, 8};
        }
        return s;
    };
    const GameState a = make(false), b = make(true);
    EXPECT_GT(worstReplyCostForTest(b, b.getPlayer(1), {10, 3}), worstReplyCostForTest(a, a.getPlayer(1), {10, 3}))
        << "asistence kolem hodnoceného pole se čte";
}

// P389 kontrola H1 + M1 (19.12.2026) — vlastnost na náhodných pozicích (generátor nezávislé kontroly):
//   (1) přednost pruhu ⇒ blitz se hodí na 2+ kostky z pole dopadu (napřed případně pomocník) — dřív nabídka dala přednost
//       za jednoho blitzujícího a rozbalení hodilo jiným na 1 kostku (6 porušení / 1 050 pozic);
//   (2) příznak [11] surové akce BLITZ = kostky, ze kterých hra bije (surová akce chodí bez stropu úhybu; dřív 12 % vedle).
namespace {
GameState p389Random(uint32_t seed) {
    std::mt19937 rng(seed);
    auto U = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };
    auto P = [&](double p) { return std::uniform_real_distribution<double>(0, 1)(rng) < p; };
    GameState s;
    s.phase = GamePhase::PLAY; s.activeTeam = TeamSide::HOME; s.half = 1;
    s.homeTeam.turnNumber = 3; s.homeTeam.rerolls = 0; s.awayTeam.rerolls = 0;
    s.weather = Weather::NICE;
    s.homeTeam.blitzUsedThisTurn = false;
    bool occ[26][15] = {};
    const int x0 = U(0, 10), y0 = U(0, 4), nh = U(6, 11), na = U(6, 11);
    for (int id = 1; id <= 22; ++id) {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = id <= 11 ? TeamSide::HOME : TeamSide::AWAY;
        if ((id <= 11 && id > nh) || (id > 11 && id - 11 > na)) { p.state = PlayerState::OFF_PITCH; p.position = {-1, -1}; continue; }
        int x, y;
        do { x = x0 + U(0, 14); y = y0 + U(0, 10); } while (x > 25 || y > 14 || occ[x][y]);
        occ[x][y] = true;
        p.position = {static_cast<int8_t>(x), static_cast<int8_t>(y)};
        p.state = P(0.1) ? PlayerState::PRONE : PlayerState::STANDING;
        const int st = P(0.6) ? 3 : (P(0.5) ? 4 : (P(0.6) ? 2 : 5));
        p.stats = {static_cast<int8_t>(U(4, 8)), static_cast<int8_t>(st), static_cast<int8_t>(U(2, 4)), 8};
        p.movementRemaining = p.stats.movement;
        p.hasMoved = false; p.hasActed = false;
        for (SkillName k : {SkillName::Dodge, SkillName::Block, SkillName::Guard, SkillName::Horns, SkillName::BreakTackle,
                            SkillName::SureFeet, SkillName::Sprint, SkillName::Tackle, SkillName::StandFirm})
            if (P(0.12)) p.skills.add(k);
    }
    for (int t = 0; t < 50; ++t) {
        const int id = U(1, nh);
        if (s.getPlayer(id).state == PlayerState::STANDING) { s.ball = BallState::carried(s.getPlayer(id).position, id); return s; }
    }
    s.ball = BallState::onGround({0, 0});
    return s;
}
// Kostky hozené při bloku: stav v okamžiku prvního hodu kostkou bloku.
struct BlockSnap : DiceRollerBase {
    GameState* st = nullptr;
    int d6 = 6;
    std::optional<GameState> snap;
    int rollD6() override { return d6; }
    int rollD8() override { return 1; }
    BlockDiceFace rollBlockDie() override {
        if (!snap && st) snap = st->clone();
        return BlockDiceFace::ATTACKER_DOWN;
    }
};
}  // namespace

TEST(MacroActions, LaneBlitzOfferMatchesTheExpansionOnRandomPositions) {
    int laneThrown = 0, violations = 0, helpers = 0, rawCompared = 0, rawMismatch = 0;
    // semínka 1000–1159 + pozice, kde nezávislá kontrola našla porušení H1 (týž generátor jako její gen.h)
    std::vector<uint32_t> seeds;
    for (uint32_t k = 1000; k < 1160; ++k) seeds.push_back(k);
    for (uint32_t k : {1186u, 4196u, 1120u}) seeds.push_back(k);
    for (const uint32_t seed : seeds) {
        const GameState s0 = p389Random(seed);
        std::vector<Macro> ms;
        getAvailableMacros(s0, ms);
        for (const Macro& m : ms) {
            if (m.type != MacroType::BLITZ || m.targetId <= 0 || !s0.ball.isHeld) continue;
            const Player& car = s0.getPlayer(s0.ball.carrierId);
            if (car.teamSide != TeamSide::HOME || !inCageLaneForTest(s0.getPlayer(m.targetId), car)) continue;
            setExtraFeaturesOff(kN2CageLaneBlitz);
            std::vector<Macro> off;
            getAvailableMacros(s0, off);
            setExtraFeaturesOff(0);
            int offTarget = -1;
            for (const Macro& q : off) if (q.type == MacroType::BLITZ) { offTarget = q.targetId; break; }
            if (offTarget == m.targetId) continue;   // cíl vyhrál i bez přednosti pruhu
            GameState s = s0.clone();
            BlockSnap r;
            r.st = &s;
            long before[kP389Counters], after[kP389Counters];
            p389Snapshot(before);
            const MacroExpansionResult res = greedyExpandMacro(s, m, r);
            p389Snapshot(after);
            if (after[0] > before[0]) ++helpers;
            int blitzer = -1;
            for (const Action& a : res.actions) if (a.type == ActionType::BLITZ && a.targetId > 0) blitzer = a.playerId;
            if (blitzer < 0 || !r.snap) continue;
            ++laneThrown;
            const int thrown = blitzDiceFromLanding(*r.snap, r.snap->getPlayer(blitzer), r.snap->getPlayer(m.targetId));
            if (thrown < 2) ++violations;
        }
        if (seed % 3 != 0) continue;   // surové akce na každé třetí pozici (čas testu)
        std::vector<Action> acts;
        getAvailableActions(s0, acts);
        for (const Action& a : acts) {
            if (a.type != ActionType::BLITZ || a.targetId <= 0) continue;
            // Break Tackle: plánovač ho počítá utracený na prvním úhybu, kde platí; při samých šestkách se nevyužije a hra
            //   jde jinou cestou — hlídá `DodgeCap.BlitzLandingMatchesTheRealWalk` (hází přesně cíl), tady se vynechá.
            if (s0.getPlayer(a.playerId).hasSkill(SkillName::BreakTackle)) continue;
            float f[NUM_ACTION_FEATURES] = {};
            extractActionFeatures(s0, a, f);
            GameState s = s0.clone();
            BlockSnap r;
            r.st = &s;
            executeAction(s, a, r, nullptr);
            if (!r.snap) continue;
            ++rawCompared;
            const int thrown = blitzDiceFromLanding(*r.snap, r.snap->getPlayer(a.playerId), r.snap->getPlayer(a.targetId));
            if (static_cast<int>(std::lround(f[11] * 3)) != thrown) {
                if (++rawMismatch <= 3) {
                    const Player& b = s0.getPlayer(a.playerId);
                    const Player& t = s0.getPlayer(a.targetId);
                    ADD_FAILURE() << "semínko " << seed << " blitzující " << a.playerId << " (" << int(b.position.x) << ","
                                  << int(b.position.y) << ") na " << a.targetId << " (" << int(t.position.x) << ","
                                  << int(t.position.y) << "): příznak " << std::lround(f[11] * 3) << ", hra " << thrown
                                  << " z (" << int(r.snap->getPlayer(a.playerId).position.x) << ","
                                  << int(r.snap->getPlayer(a.playerId).position.y) << ")";
                }
            }
        }
    }
    std::printf("[P389 vlastnost] pruh rozhodl %d, pomocník %d, surových blitzů %d\n", laneThrown, helpers, rawCompared);
    ASSERT_GT(laneThrown, 20) << "vzorek: blitzy, kde rozhodla přednost pruhu";
    EXPECT_GT(helpers, 0) << "vzorek: pomocník přišel";
    EXPECT_EQ(violations, 0) << "přednost pruhu ⇒ 2+ kostky";
    ASSERT_GT(rawCompared, 1500);
    EXPECT_EQ(rawMismatch, 0) << "příznak surové akce = hra";
}

// P389 kontrola M3 (19.12.2026): příznak [11] makra BLITZ_AND_SCORE = kostky BLITZU toho, kdo blokaře opravdu blitzuje
//   (`playerId` makra je nosič). Nosič 1 (ST 3) na (21,7), blitzující 2 (ST 7) vedle blokaře 12 (ST 3) na (20,0):
//   ST 7 proti 3 = víc než dvojnásobek ⇒ 3 kostky (pravidla ř. 1662-1669). Dřív blok nosiče z jeho pole = 2 kostky
//   (3 + asistence hráče 2 proti 3).
TEST(MacroActions, BlitzAndScoreDiceFeatureIsTheBlitzersBlitz) {
    GameState s = makeMinimalState();
    s.homeTeam.rerolls = 0;
    Player& car = s.getPlayer(1);
    car.position = {21, 7};
    Player& b = s.getPlayer(2);
    b.id = 2; b.teamSide = TeamSide::HOME; b.state = PlayerState::STANDING;
    b.position = {20, 1}; b.stats = {6, 7, 3, 8}; b.movementRemaining = 6;
    s.getPlayer(12).position = {20, 0};
    s.ball = BallState::carried({21, 7}, 1);
    ASSERT_EQ(blockDiceCount(s, car, s.getPlayer(12)), 2) << "nosič by měl 2 kostky (starý příznak 2/3)";
    float f[NUM_ACTION_FEATURES] = {};
    extractMacroFeatures(s, Macro{MacroType::BLITZ_AND_SCORE, 1, 12, {-1, -1}}, f);
    EXPECT_FLOAT_EQ(f[11], 1.0f) << "blitz hráče 2 na 3 kostky";
}

// P389 (kontrola č. 4, M1 — vlastní jednotka): nosič blitz makro nehraje (`pickBlitzer`, P154), takže jeho dvojice nesmí
//   dávat skóre cíle. Nosič ST 7 by na cíl 12 o dvě pole dál hodil 3 kostky; blitz tam ale hraje hráč 2 na 1 kostku.
//   Cíl 13 má hráč 2 na 2 kostky (asistence) a je u kraje. Plán = exekuce ⇒ nabídka jde na 13. Bez pruhu klece (N2 vyp.),
//   ať rozhoduje jen skóre dvojic.
TEST(MacroActions, CarrierPairDoesNotScoreABlitzTarget) {
    GameState s = proneLaneState(6);
    Player& car = s.getPlayer(1);
    car.stats = {6, 7, 3, 8};
    Player& b = s.getPlayer(2);
    b.position = {14, 9}; b.state = PlayerState::STANDING; b.stats = {6, 3, 3, 8}; b.movementRemaining = 6;
    Player& a = s.getPlayer(3);
    a.position = {17, 4}; a.hasMoved = true; a.hasActed = true;   // asistuje na 13, sám neblitzuje
    s.getPlayer(12).position = {12, 7};
    s.getPlayer(13).position = {16, 4};
    ASSERT_EQ(blitzDiceFromLanding(s, car, s.getPlayer(12)), 3) << "nosič by měl 3 kostky";
    ASSERT_EQ(blitzDiceFromLanding(s, s.getPlayer(2), s.getPlayer(12)), 1) << "hráč 2 na 12: 1 kostka";
    ASSERT_EQ(blitzDiceFromLanding(s, s.getPlayer(2), s.getPlayer(13)), 2) << "hráč 2 na 13: 2 kostky";
    setExtraFeaturesOff(kN2CageLaneBlitz);
    const int offered = offeredBlitzTarget(s);
    GameState far = s.clone();   // pozitivní kontrola: hráč 2 má na 12 tytéž 3 kostky jako nosič ⇒ 12
    far.getPlayer(2).stats.strength = 7;
    const int offeredStrong = offeredBlitzTarget(far);
    setExtraFeaturesOff(0);
    EXPECT_EQ(offeredStrong, 12) << "pozitivní kontrola: 3 kostky hráče 2 ⇒ 12";
    EXPECT_EQ(offered, 13) << "nosičovy 3 kostky skóre cíle nedávají";
}

// P389 kontrola č. 5 (L2): při shodném skóre rozhoduje pořadí vzniku kandidáta (`ord`), i když líné potvrzení pruhu
//   (`confirmLaneAt`) kandidáta s nepotvrzeným pruhem přesune dozadu — tak jako dychtivé potvrzení všech předem.
//   Pozice z generátoru kontroly (gen5, semínko 800780): cíle 12 a 13 mají po zrušení stupně pruhu stejné skóre.
//   Dychtivě i líně 12; bez `ord` (jen stabilní řazení) 13.
TEST(MacroActions, LaneConfirmationKeepsTheGenerationOrderOnTies) {
    GameState s;
    s.phase = GamePhase::PLAY; s.half = 1; s.weather = Weather::POURING_RAIN; s.activeTeam = TeamSide::HOME;
    s.homeTeam.turnNumber = 2; s.awayTeam.turnNumber = 2; s.homeTeam.rerolls = 2; s.awayTeam.rerolls = 1;
    s.homeTeam.blitzUsedThisTurn = false; s.awayTeam.blitzUsedThisTurn = false;
    for (int id = 1; id <= 22; ++id) {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = id <= 11 ? TeamSide::HOME : TeamSide::AWAY; p.state = PlayerState::OFF_PITCH; p.position = {-1, -1};
    }
    struct Row { int id, x, y; PlayerState st; PlayerStats stats; bool done; std::vector<SkillName> sk; };
    const std::vector<Row> rows = {
        {1, 5, 2, PlayerState::STANDING, {6, 4, 2, 9}, false, {}},
        {2, 4, 1, PlayerState::STANDING, {8, 4, 2, 9}, false, {}},
        {3, 6, 1, PlayerState::STANDING, {3, 2, 4, 8}, false, {SkillName::Sprint}},
        {4, 11, 6, PlayerState::STANDING, {8, 3, 4, 7}, false, {SkillName::Block, SkillName::JumpUp}},
        {5, 8, 8, PlayerState::STANDING, {5, 3, 4, 10}, true, {SkillName::Block, SkillName::Horns}},
        {6, 7, 7, PlayerState::PRONE, {5, 2, 2, 10}, false, {}},
        {12, 7, 2, PlayerState::STANDING, {7, 3, 4, 10}, false, {SkillName::DivingTackle}},
        {13, 7, 1, PlayerState::STANDING, {8, 3, 3, 9}, false, {SkillName::Tentacles, SkillName::DivingTackle}},
        {14, 8, 0, PlayerState::STANDING, {7, 3, 3, 10}, false, {SkillName::Guard, SkillName::Tackle}},
        {15, 8, 4, PlayerState::STANDING, {6, 2, 4, 9}, false,
         {SkillName::StandFirm, SkillName::PrehensileTail, SkillName::Tentacles, SkillName::DivingTackle}},
        {16, 2, 0, PlayerState::STANDING, {7, 5, 4, 10}, false, {SkillName::Tentacles}},
        {17, 11, 5, PlayerState::STANDING, {5, 3, 4, 10}, false, {SkillName::Tentacles}},
        {18, 10, 7, PlayerState::STANDING, {5, 2, 2, 7}, false, {SkillName::Tentacles}},
        {19, 7, 5, PlayerState::STANDING, {5, 2, 3, 9}, false, {}},
        {20, 10, 3, PlayerState::STANDING, {3, 2, 4, 10}, false, {SkillName::Tentacles}},
    };
    for (const Row& r : rows) {
        Player& p = s.getPlayer(r.id);
        p.position = {static_cast<int8_t>(r.x), static_cast<int8_t>(r.y)}; p.state = r.st; p.stats = r.stats;
        p.movementRemaining = r.stats.movement; p.hasMoved = r.done; p.hasActed = r.done;
        for (SkillName k : r.sk) p.skills.add(k);
    }
    s.ball = BallState::carried(s.getPlayer(1).position, 1);
    std::vector<Macro> macros;
    getAvailableMacros(s, macros, true);
    std::vector<int> targets;
    for (const Macro& m : macros)
        if (m.type == MacroType::BLITZ) targets.push_back(m.targetId);
    EXPECT_EQ(targets, std::vector<int>{12}) << "shoda skóre 12 × 13: vyhrává dřív vzniklý kandidát (12), jako dychtivě";
}

// Kontrola P389 č. 7 (L): čítače P389 se ze všech rozbalení (`g_p389All`) do skutečného tahu (`addP389Real`) a do
//   `takeP389LaneHelper` přenášejí VŠECHNY (`kP389Counters`), i pojistka [3]: rozdíl i+1 na položce i se objeví na téže
//   položce. Výpis dál (`take_p389` v bb_module.cpp, řádek mcts_cli) tenhle test NEhlídá (kontrola č. 8) — pořadí
//   položek tam dokládá párové měření ve hře (shoda po položkách se starším během, P389 v knize).
TEST(MacroActions, P389CountersCarryEveryItemToTheRealTurn) {
    long drained[kP389Counters];
    takeP389LaneHelper(drained);
    long before[kP389Counters];
    p389Snapshot(before);
    for (int i = 0; i < kP389Counters; ++i) before[i] -= i + 1;
    addP389Real(before);
    long out[kP389Counters];
    takeP389LaneHelper(out);
    for (int i = 0; i < kP389Counters; ++i) EXPECT_EQ(out[i], i + 1) << "položka " << i;
    takeP389LaneHelper(out);
    for (int i = 0; i < kP389Counters; ++i) EXPECT_EQ(out[i], 0) << "take vynuluje položku " << i;
}

// Leader (26.12.2026; kontrola přenosu LEADER-CPP, F1): nabídka přihrávky `buildMacroOffer` bere týmový přehoz přes
//   `canUseTeamReroll`, tedy i Leader přehoz — jen s Leaderem (hráč 3) na hřišti a dokud není přehoz v kole použit. Běžné
//   přehozy 0, Leader přehoz 1. Animosity (ř. 7796-7811) cenu násobí 5/6. Nosič 1 (AG3, skaven) na (5,7), příjemce 2 na (x,7).
namespace {
GameState leaderPassState(bool leaderOnPitch, bool animosity, bool used, int receiverAg, int x) {
    GameState state = p253PassState();
    state.homeTeam.rerolls = 0;
    state.homeTeam.leaderRerolls = 1;
    state.homeTeam.rerollUsedThisTurn = used;
    p253Receiver(state, 2, {static_cast<int8_t>(x), 7});
    state.getPlayer(2).stats.agility = static_cast<int8_t>(receiverAg);
    state.getPlayer(1).race = Race::SKAVEN;
    state.getPlayer(2).race = animosity ? Race::GOBLIN : Race::SKAVEN;
    if (animosity) state.getPlayer(1).skills.add(SkillName::Animosity);
    p253Receiver(state, 3, {1, 1});
    state.getPlayer(3).skills.add(SkillName::Leader);
    if (!leaderOnPitch) {
        state.getPlayer(3).state = PlayerState::OFF_PITCH;
        state.getPlayer(3).position = {-1, -1};
    }
    return state;
}
}  // namespace

// AG3 → AG3, 5 polí: bez přehozu 0,33; s Leader přehozem ≈0,61 (s Animosity ×5/6 ≈0,51 — stále nad 0,5)
TEST(MacroActions, LeaderRerollMakesAPassLikelyOnlyWithTheLeaderOnThePitch) {
    EXPECT_TRUE(p253Offered(leaderPassState(true, false, false, 3, 10), 2));
    EXPECT_FALSE(p253Offered(leaderPassState(false, false, false, 3, 10), 2)) << "Leader v záloze: přehoz nejde použít";
    EXPECT_FALSE(p253Offered(leaderPassState(true, false, true, 3, 10), 2)) << "přehoz už použit v tomto kole";
}

TEST(MacroActions, LeaderRerollWithAnimosityStillClearsTheGate) {
    EXPECT_TRUE(p253Offered(leaderPassState(true, true, false, 3, 10), 2));
    EXPECT_FALSE(p253Offered(leaderPassState(false, true, false, 3, 10), 2));
    EXPECT_FALSE(p253Offered(leaderPassState(true, true, true, 3, 10), 2));
}

// Animosity faktor 5/6 rozhoduje: AG3 → AG4 na 8 polí (dlouhá) s Leader přehozem je nad 0,5, s Animosity pod ním
TEST(MacroActions, AnimosityFactorPushesTheLeaderRerollPassBelowTheGate) {
    EXPECT_TRUE(p253Offered(leaderPassState(true, false, false, 4, 13), 2)) << "pozitivní kontrola: bez Animosity nabídnuto";
    EXPECT_FALSE(p253Offered(leaderPassState(true, true, false, 4, 13), 2)) << "s Animosity × 5/6 pod 0,5";
    EXPECT_FALSE(p253Offered(leaderPassState(false, false, false, 4, 13), 2)) << "bez použitelného přehozu nenabídnuto";
}
