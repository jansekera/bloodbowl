#include <gtest/gtest.h>
#include "test_support.h"
#include "bb/ball_and_chain_handler.h"
#include "bb/helpers.h"
#include "bb/injury.h"
#include "bb/coach_choice.h"
#include "bb/game_simulator.h"
#include "bb/roster.h"
#include <algorithm>
#include <vector>

using namespace bb;
using bb::test::placePlayer;

// ============================================================================
// P72 (30.09.2026) -- port PHP e373bf23 + 04e4946c; rozhodnuti uzivatele 25.09.
// (znovu 30.09.: "vzdy k souperi a pozor na svoje i lezici"). BB2016
// r. 7820-7850:
//  - smer kazdeho kroku = sablona vhazovani (natoceni voli kouc) + D6;
//    natoceni: k nejblizsimu STOJICIMU souperi, vyhnout se VSEM nasim;
//  - obsazene pole: blok podle beznych pravidel (sila + asistence), povinny
//    follow-up; lezici/omraceny = odtlacit + hod na brneni;
//  - mimo hriste: dav (hod na zraneni, ne automaticke KO), turnover NENI;
//  - sraženy B&C: rovnou hod na zraneni bez brneni, Stunned = KO; sraženy
//    pri BLOKU je hrac tymu na tahu => turnover (r. 368).
// Stare testy kodovaly D8, auto-KO v davu a "nikdy turnover".
// Sablona: D6 1-2 = vlevo od smeru, 3-4 = rovne, 5-6 = vpravo.
// ============================================================================

static void makeBnC(GameState& gs, int id, Position pos, int ma, int st) {
    placePlayer(gs, id, pos, TeamSide::HOME, ma, st, 1, 8);
    gs.getPlayer(id).skills.add(SkillName::BallAndChain);
    gs.getPlayer(id).skills.add(SkillName::NoHands);
}

static GameState bncState() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    return gs;
}

TEST(BallAndChainHandler, P72WalksTheTemplateTowardTheNearestStandingOpponent) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 2, 7);
    placePlayer(gs, 12, {20, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({3, 3});                   // rovne, rovne
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{12, 7}));
}

TEST(BallAndChainHandler, P72TurnsAwayFromOwnPlayersEvenProneOnes) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 7);
    placePlayer(gs, 12, {20, 7}, TeamSide::AWAY);
    for (int id : {2, 3, 4}) {
        placePlayer(gs, id, {11, static_cast<int8_t>(6 + (id - 2))}, TeamSide::HOME);
        gs.getPlayer(id).state = PlayerState::PRONE;
    }
    FixedDiceRoller dice({3});
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{9, 7})) << "natocil se na vlastni lezici";
}

TEST(BallAndChainHandler, P72TheCrowdIsAnInjuryRollNotAnAutomaticKO) {
    auto gs = bncState();
    makeBnC(gs, 1, {0, 7}, 1, 3);
    for (int id : {2, 3, 4, 5, 6}) placePlayer(gs, id, {0, 0}, TeamSide::HOME);
    gs.getPlayer(2).position = {1, 6};
    gs.getPlayer(3).position = {1, 7};
    gs.getPlayer(4).position = {1, 8};
    gs.getPlayer(5).position = {0, 6};
    gs.getPlayer(6).position = {0, 8};
    // jen smer -x (tri pole v davu) je lepsi nez vlastni hraci
    FixedDiceRoller dice({3, 5, 5, 6, 6, 6, 6});    // rovne = dav; zraneni 10 = casualty
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_FALSE(r.turnover) << "dav turnover neni (r. 369-370)";
    EXPECT_NE(gs.getPlayer(1).state, PlayerState::KO) << "dav hodil automaticke KO";
    EXPECT_FALSE(gs.getPlayer(1).isOnPitch());
}

TEST(BallAndChainHandler, P72KnockedDownInABlockIsAnInjuryRollStunnedIsKOAndATurnover) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 3);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({3, 1, 3, 3});             // rovne => blok; AD; zraneni 6 = Stunned
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_TRUE(r.turnover) << "sraženy pri bloku = turnover (r. 368)";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::KO) << "Stunned se u B&C pocita jako KO";
}

TEST(BallAndChainHandler, P72BlocksWithStrengthDiceAndMustFollowUp) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 7);                  // ST7 proti ST3 = 3 kostky
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({3, 1, 1, 6, 1, 1, 1, 1}); // rovne; AD AD DD => DD; brneni 1+1
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING) << "hazela se jedna kostka";
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7})) << "povinny follow-up";
}

// P320 (uživatel 21.11.: „ano“): blok B&C „following normal blocking rules“ (ř. 7819-7822) ⇒ stranu kostky volí
// kouč silnějšího (ř. 633-634). Dřív C++ `chooseFace` volil sám i v živé partii.
TEST(BallAndChainHandler, P320LiveGameAsksTheStrongerSidesCoachForTheFace) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 7);                  // ST7 proti ST3 = 3 kostky, volí B&C
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({3, 1, 1, 6, 1, 1, 1, 1});
    CoachChoiceScope scope(TeamSide::HOME, {0});   // P385 A4: natočení šablony = AI (0)
    try {
        resolveBallAndChain(gs, 1, dice, nullptr);
        FAIL() << "otázka BLOCK_FACE nepřišla";
    } catch (const CoachChoicePending& p) {
        EXPECT_EQ(p.question, CoachQuestion::BLOCK_FACE);
        EXPECT_EQ(p.playerId, 1);
        EXPECT_EQ(p.otherId, 12);
        EXPECT_EQ(p.target, 3);
    }
}

// Kouč zvolí lebku (index ATTACKER_DOWN), ač by AI vzala Defender Down ⇒ platí jeho volba.
TEST(BallAndChainHandler, P320CoachsFaceIsApplied) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 7);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({3, 1, 1, 6, 1, 1, 1, 1, 1, 1});
    CoachChoiceScope scope(TeamSide::HOME, {0, static_cast<int>(BlockDiceFace::ATTACKER_DOWN)});
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_TRUE(r.turnover) << "sražený B&C při bloku = turnover (ř. 368)";
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING);
}

// Soupeř-člověk je silnější (dvě asistence) ⇒ volí on.
TEST(BallAndChainHandler, P320StrongerHumanDefenderPicksTheFace) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 3);                  // ST3
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY, 6, 4);
    placePlayer(gs, 13, {10, 6}, TeamSide::AWAY);   // asistence obránci (vedle B&C)
    FixedDiceRoller dice({3, 1, 6, 1, 1, 1, 1});
    CoachChoiceScope scope(TeamSide::AWAY, {});
    try {
        resolveBallAndChain(gs, 1, dice, nullptr);
        FAIL() << "otázka BLOCK_FACE obránci nepřišla";
    } catch (const CoachChoicePending& p) {
        EXPECT_EQ(p.question, CoachQuestion::BLOCK_FACE);
        EXPECT_EQ(p.playerId, 12);
    }
}

TEST(BallAndChainHandler, P72AProneOrStunnedPlayerInTheWayIsPushedAndArmourRolled) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 5);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    placePlayer(gs, 13, {20, 7}, TeamSide::AWAY);   // nejblizsi STOJICI
    FixedDiceRoller dice({3, 1, 1, 1, 1});          // rovne; brneni 1+1
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
    EXPECT_NE(gs.getPlayer(12).position, (Position{11, 7}));
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE);
}

TEST(BallAndChainHandler, NeverEntersASquareStillOccupied) {
    // ⛔ INVARIANT: dva hraci na jednom poli jsou rozbity stav.
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 4, 5);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    placePlayer(gs, 13, {20, 7}, TeamSide::AWAY);
    FixedDiceRoller dice(std::vector<int>(80, 3));
    resolveBallAndChain(gs, 1, dice, nullptr);
    for (int a : {1, 12, 13})
        for (int b : {1, 12, 13})
            if (a < b && gs.getPlayer(a).isOnPitch() && gs.getPlayer(b).isOnPitch()) {
                EXPECT_NE(gs.getPlayer(a).position, gs.getPlayer(b).position) << a << " a " << b;
            }
}

TEST(BallAndChainHandler, NoHandsBounce) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 7);
    placePlayer(gs, 12, {20, 7}, TeamSide::AWAY);
    gs.ball = BallState::onGround({11, 7});
    FixedDiceRoller dice({3, 3, 3, 3});             // rovne na mic; odraz D8 3 = E
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_FALSE(gs.ball.isHeld);                   // No Hands
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
}

// ============================================================================
// P222 (1): Ball & Chain smí použít Grab. Pravidla ř. 7829-7831: „A Ball & Chain player may use
// the Grab skill (as if a Block Action was being used) with his blocks (if he has learned it!)“.
// Grab ř. 8148-8154: „he may choose any empty square adjacent to his opponent … Grab and Side
// Step will cancel each other out … Grab will not work if there are no empty adjacent squares.“
// Dřív pushAwayFrom předával grab=false ⇒ B&C s Grabem tlačil jen běžně (řetěz).
// Hráč: goblinní fanatik z TV1500 (id 9, BallAndChain bez Grabu) — Grab mu přidává fixture.
// Za obráncem (11,7) stojí na všech třech polích odtlačení naši (12,6..8), vedle něj je volno.
// ============================================================================
namespace {
GameState fanaticBlocksFixture(bool withGrab, bool bystanders = true) {
    GameState real;
    setupHalf(real, *getDevelopedRoster("goblin", 1500), *getDevelopedRoster("orc", 1500));
    // 9.11.2026 (P267): fanatik se hledá podle skillu — dřív id 9 v základní goblinní soupisce, ta pro TV1500 byla
    //   jen náhradní; goblini mají od P267 vlastní soupisku TV1500.
    int fanaticId = -1;
    real.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { if (p.hasSkill(SkillName::BallAndChain)) fanaticId = p.id; });
    if (fanaticId < 0) ADD_FAILURE() << "soupiska: na hřišti chybí Ball & Chain";
    const Player& fanatic = real.getPlayer(fanaticId < 0 ? 0 : fanaticId);
    EXPECT_TRUE(fanatic.hasSkill(SkillName::BallAndChain));
    EXPECT_FALSE(fanatic.hasSkill(SkillName::Grab)) << "soupiska: Grab nemá, přidává ho test";

    auto gs = bncState();
    Player& bcp = gs.getPlayer(1);
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    bcp.stats = fanatic.stats;
    bcp.stats.movement = 1;                         // jeden krok = jeden blok
    bcp.movementRemaining = 1;
    bcp.skills = fanatic.skills;
    if (withGrab) bcp.skills.add(SkillName::Grab);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    if (bystanders)
        for (int id : {2, 3, 4}) placePlayer(gs, id, {12, static_cast<int8_t>(4 + id)}, TeamSide::HOME);
    return gs;
}
bool bystandersStayed(const GameState& gs) {
    return gs.getPlayer(2).position == (Position{12, 6}) && gs.getPlayer(3).position == (Position{12, 7}) &&
           gs.getPlayer(4).position == (Position{12, 8});
}
}  // namespace

TEST(BallAndChainHandler, P222WithGrabPushesToAnyEmptyAdjacentSquareInsteadOfAChain) {
    auto gs = fanaticBlocksFixture(true);
    FixedDiceRoller dice(std::vector<int>(30, 3));  // rovne na (11,7); kostky bloku Pushed
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_TRUE(gs.getPlayer(12).isOnPitch());
    EXPECT_NE(gs.getPlayer(12).position.x, 12) << "Grab: volné pole vedle obránce, ne řetěz";
    EXPECT_TRUE(bystandersStayed(gs)) << "s Grabem se nikdo neřetězí";
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7})) << "povinný follow-up";
}

// Kontrola: tentýž blok BEZ Grabu řetězí (fixture měří, co má).
TEST(BallAndChainHandler, P222WithoutGrabTheSameBlockChains) {
    auto gs = fanaticBlocksFixture(false);
    FixedDiceRoller dice(std::vector<int>(30, 3));
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position.x, 12);
    EXPECT_FALSE(bystandersStayed(gs));
}

// „as if a Block Action was being used“ ⇒ i zrušení se Side Step (ř. 8151-8153): běžné odtlačení.
TEST(BallAndChainHandler, P222GrabCancelsTheDefendersSideStep) {
    auto gs = fanaticBlocksFixture(true);
    gs.getPlayer(12).skills.add(SkillName::SideStep);
    FixedDiceRoller dice(std::vector<int>(30, 3));
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position.x, 12) << "Grab × Side Step se ruší ⇒ řetěz";
}

// Grab je volba (ř. 8149 „may“; uživatel 10.10. „může grab nevyužít pro vysurfování“) — stejně
// jako v Block Action: vede-li běžné odtlačení do davu, útočník ho nepoužije.
TEST(BallAndChainHandler, P222DeclinesGrabWhenTheStandardPushGoesIntoTheCrowd) {
    auto gs = fanaticBlocksFixture(true, /*bystanders=*/false);
    gs.getPlayer(1).position = {11, 1};
    gs.getPlayer(12).position = {11, 0};            // natočení -y, rovně = blok; za ním dav
    FixedDiceRoller dice(std::vector<int>(30, 3));
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_FALSE(gs.getPlayer(12).isOnPitch()) << "Grab nepoužit ⇒ do davu";
}

// Grab jen „with his blocks“; ležícího B&C neblokuje, jen odtlačí (ř. 7843-7845 „instead of the
// block being thrown at them“) ⇒ běžné odtlačení i s Grabem.
TEST(BallAndChainHandler, P222PushingAProneOccupantIsNotABlockSoNoGrab) {
    auto gs = fanaticBlocksFixture(true);
    gs.getPlayer(12).state = PlayerState::PRONE;
    placePlayer(gs, 13, {20, 7}, TeamSide::AWAY);   // nejbližší STOJÍCÍ ⇒ natočení +x
    FixedDiceRoller dice(std::vector<int>(30, 3));
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position.x, 12) << "bez bloku Grab neplatí ⇒ řetěz";
}
// P222 (2): v živé partii se kouče B&C ptá, jestli Grab použije.
TEST(BallAndChainHandler, P222LiveGameAsksTheCoachAboutGrab) {
    auto gs = fanaticBlocksFixture(true);
    FixedDiceRoller dice(std::vector<int>(30, 3));
    CoachChoiceScope scope(TeamSide::HOME, {0});   // P385 A4: natočení = AI
    try {
        resolveBallAndChain(gs, 1, dice, nullptr);
        FAIL() << "otázka USE_GRAB nepřišla";
    } catch (const CoachChoicePending& p) {
        EXPECT_EQ(p.question, CoachQuestion::USE_GRAB);
        EXPECT_EQ(p.playerId, 1);
        EXPECT_EQ(p.otherId, 12);
    }
}

// ============================================================================
// Uživatel 30.10.2026: Grab B&C JEN proti soupeři. Grab ř. 8146-8150: „grab his opponent …
// any empty square adjacent to his opponent to push back his opponent“; B&C blokuje „friend or
// foe“ (ř. 7820-7822), Grab smí jen „with his blocks“ (ř. 7830-7831) ⇒ blok spoluhráče bez Grabu.
// Dřív pushSkills tým cíle nečetl ⇒ spoluhráč šel na libovolné volné pole (a kouč dostal USE_GRAB).
// ============================================================================
namespace {
GameState fanaticBlocksTeammateFixture() {
    auto gs = fanaticBlocksFixture(true);
    // natočení +x: šablona +x = 0 (spoluhráč -2, dva soupeři +2), ±y = -1, -x = -4
    gs.getPlayer(12).position = {11, 6};
    placePlayer(gs, 13, {11, 8}, TeamSide::AWAY);
    placePlayer(gs, 6, {9, 6}, TeamSide::HOME);
    placePlayer(gs, 7, {9, 8}, TeamSide::HOME);
    placePlayer(gs, 5, {11, 7}, TeamSide::HOME);    // rovně stojí spoluhráč; vedle něj volno (10,6)
    return gs;
}
}  // namespace

TEST(BallAndChainHandler, GrabIsNotUsedAgainstATeammate) {
    auto gs = fanaticBlocksTeammateFixture();
    FixedDiceRoller dice(std::vector<int>(30, 3));
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7})) << "fixture: B&C šel rovně na spoluhráče";
    EXPECT_EQ(gs.getPlayer(5).position.x, 12) << "spoluhráč: běžné odtlačení ⇒ řetěz, ne Grab";
    EXPECT_FALSE(bystandersStayed(gs));
}

TEST(BallAndChainHandler, LiveGameDoesNotAskAboutGrabAgainstATeammate) {
    auto gs = fanaticBlocksTeammateFixture();
    FixedDiceRoller dice(std::vector<int>(30, 3));
    // P366a (14.12.): po krocích MA otázka na GFI (USE_BNC_GFI) — odpověď 0 = konec pohybu (vědomě doplněno).
    CoachChoiceScope scope(TeamSide::HOME, {0, 0});   // P385 A4: natočení = AI, GFI ne
    // Recenze 30.10. C/4: dřív `catch` přijal JAKOUKOLI jinou otázku a nic dál nekontroloval. Teď kouč
    // nedostane žádnou otázku a B&C musí dojít ke spoluhráči a odtlačit ho jako bez kouče. Přibude-li
    // jiná otázka (třeba natočení), test spadne a odpověď se do scope doplní vědomě.
    try {
        resolveBallAndChain(gs, 1, dice, nullptr);
    } catch (const CoachChoicePending& p) {
        FAIL() << "neočekávaná otázka " << static_cast<int>(p.question) << " (USE_GRAB = "
               << static_cast<int>(CoachQuestion::USE_GRAB) << ")";
    }
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7})) << "fixture: B&C šel rovně na spoluhráče";
    EXPECT_EQ(gs.getPlayer(5).position.x, 12) << "spoluhráč: běžné odtlačení ⇒ řetěz, ne Grab";
}

// P276 (audit goblinů 10.11.2026): „If the player is ever Knocked Down or Placed Prone roll immediately for injury
// (no Armour roll is required). Stunned results for any Injury rolls for the Ball & Chain player are always treated
// as KO’d“ (rules_bb2016.txt ř. 7827-7830). Dřív to platilo jen v jeho vlastním pohybu (injureBnC); sražený
// soupeřem, bombou apod. dostal běžný hod na brnění a omráčený zůstal ležet na hřišti. Místo, kudy jde každé
// sražení: resolveArmourAndInjury.
TEST(BallAndChain, P276KnockedDownByAnyoneSkipsArmourAndStunnedIsKo) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::AWAY;
    makeBnC(gs, 1, {10, 7}, 3, 7);
    gs.getPlayer(1).setState(PlayerState::PRONE);
    // 3+3 = 6: jako brnění by AV8 držel (bez zranění); jako zranění = Stunned ⇒ KO a pryč z hřiště
    FixedDiceRoller dice({3, 3});
    resolveArmourAndInjury(gs, 1, dice, InjuryContext{}, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::KO);
    EXPECT_FALSE(gs.getPlayer(1).isOnPitch());
    EXPECT_EQ(dice.remaining(), 0u);
}

TEST(BallAndChain, P276MightyBlowGoesOnTheInjuryRoll) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    makeBnC(gs, 1, {10, 7}, 3, 7);
    gs.getPlayer(1).setState(PlayerState::PRONE);
    // 4+5 = 9 + MB 1 = 10 ⇒ Casualty (bez MB 9 = KO); Casualty D6 1 + D8 1 = Badly Hurt
    FixedDiceRoller dice({4, 5, 1, 1});
    InjuryContext ctx{};
    ctx.mightyBlow = true;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::INJURED);
}

// P280 (audit goblinů 10.11.2026): B&C vstoupí na pole s míčem = pokus o zvednutí (ř. 436-438, „must attempt to pick
// it up“); No Hands ⇒ „will bounce, and will cause a turnover if it is his team's turn“ (ř. 8320-8322). Dřív jen
// odskok bez turnoveru a B&C šel dál.
TEST(BallAndChainHandler, P280StepOntoTheBallIsANoHandsPickUpAndATurnover) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 2, 7);
    placePlayer(gs, 12, {20, 7}, TeamSide::AWAY);
    gs.ball = BallState::onGround({11, 7});
    FixedDiceRoller dice({3, 3, 3, 3});             // rovně na míč; odraz D8 3 = E; (druhý krok už ne)
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7})) << "pohyb končí";
}

// P281: B&C blokuje „friend or foe“ (ř. 7820-7822); sražený spoluhráč = „A player on the moving team is Knocked Down“
// ⇒ turnover (ř. 366-367). Dřív turnover jen při pádu samotného B&C.
TEST(BallAndChainHandler, P281KnockingDownAnOwnTeamMateIsATurnover) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 7);
    placePlayer(gs, 12, {20, 7}, TeamSide::AWAY);
    // naši ve všech čtyřech směrech ⇒ každé natočení stojí stejně; při shodě k soupeři (východ), rovně = (11,7)
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    placePlayer(gs, 3, {9, 7}, TeamSide::HOME);
    placePlayer(gs, 4, {10, 6}, TeamSide::HOME);
    placePlayer(gs, 5, {10, 8}, TeamSide::HOME);
    // rovně ⇒ blok na 2 (útočník volí; všechny strany DD = vynucené), odtlačení na (12,7), brnění 1+1
    FixedDiceRoller dice({3, 6, 6, 6, 1, 1, 1, 1});
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_NE(gs.getPlayer(2).state, PlayerState::STANDING);
    EXPECT_TRUE(r.turnover);
}

// P284: blok B&C probíhá „following normal blocking rules“ (ř. 7820-7821) ⇒ Mighty Blow „Add 1 to any Armour or
// Injury roll … when an opponent is Knocked Down by this player during a block“ (ř. 8293-8295) platí i pro něj. Dřív
// knockDownTarget házel s prázdným InjuryContext. (Fanatic z BB2016 MB nemá — latentní, ale skill se učí.)
TEST(BallAndChainHandler, P284MightyBlowCountsOnABallAndChainBlock) {
    auto gs = bncState();
    makeBnC(gs, 1, {10, 7}, 1, 7);
    gs.getPlayer(1).skills.add(SkillName::MightyBlow);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY, 6, 3, 3, 8);
    // rovně ⇒ ST 7 proti 3 = blok na 3 (útočník volí) DD; odtlačení na (12,7); brnění 4+4 = 8 = AV ⇒ s MB 9 prorazí
    FixedDiceRoller dice({3, 6, 6, 6, 4, 4, 3, 3});
    std::vector<GameEvent> ev;
    resolveBallAndChain(gs, 1, dice, &ev);
    bool broken = false;
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::ARMOR_BREAK && e.playerId == 12) broken = e.success;
    EXPECT_TRUE(broken);
}

// ============================================================================
// P366a (14.12.2026, uživatel „2 a ano“): GFI Ball & Chain — ř. 7817-7819 „Repeat this process for each and every
// square of normal movement the player has. You may then GFI using the same process if you wish“. Dřív jen MA kroků.
// AI jde, jen když nejlepší natočení míří na stojícího soupeře a žádný spoluhráč už nemůže jednat; kouče se ptá
// (USE_BNC_GFI). Hod GFI před krokem, pád na poli B&C = zranění a turnover. PHP: BallAndChainGfiTest.
// B&C (5,7) MA 1, ST 3; soupeř (7,7). Šablona 3 = rovně; kostka bloku 3 = Pushed.
// ============================================================================

namespace {
GameState gfiFixture(bool teammateWaiting = false, int8_t opponentX = 7) {
    auto gs = bncState();
    makeBnC(gs, 1, {5, 7}, 1, 3);
    placePlayer(gs, 12, {opponentX, 7}, TeamSide::AWAY);
    if (teammateWaiting) placePlayer(gs, 3, {1, 1}, TeamSide::HOME);
    return gs;
}

int gfiCount(const std::vector<GameEvent>& ev) {
    return static_cast<int>(std::count_if(ev.begin(), ev.end(),
                                          [](const GameEvent& e) { return e.type == GameEvent::Type::GFI; }));
}
}  // namespace

TEST(BallAndChainGfi, AiGoesForItAtAnOpponentTwice) {
    auto gs = gfiFixture();
    FixedDiceRoller dice({3, 2, 3, 3, 2, 3, 3});   // krok; GFI 2, rovně, Pushed; GFI 2, rovně, Pushed
    std::vector<GameEvent> ev;
    auto r = resolveBallAndChain(gs, 1, dice, &ev);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gfiCount(ev), 2);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{8, 7}));
}

TEST(BallAndChainGfi, AiStaysWhenATeammateCanStillAct) {
    auto gs = gfiFixture(true);
    FixedDiceRoller dice({3});
    std::vector<GameEvent> ev;
    resolveBallAndChain(gs, 1, dice, &ev);
    EXPECT_EQ(gfiCount(ev), 0);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{6, 7}));
}

TEST(BallAndChainGfi, AiStaysWithoutATarget) {
    auto gs = gfiFixture(false, 20);
    FixedDiceRoller dice({3});
    std::vector<GameEvent> ev;
    resolveBallAndChain(gs, 1, dice, &ev);
    EXPECT_EQ(gfiCount(ev), 0);
}

TEST(BallAndChainGfi, FailedGfiIsAnInjuryRollAndATurnover) {
    auto gs = gfiFixture();
    FixedDiceRoller dice({3, 1, 1, 1, 1, 1});   // krok; GFI 1 (bez přehozů), zranění
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_TRUE(r.turnover);
    EXPECT_NE(gs.getPlayer(1).state, PlayerState::STANDING);
}

TEST(BallAndChainGfi, CoachIsAskedAndMayStop) {
    {
        auto gs = gfiFixture(true);   // AI by nešla — kouče se ptá stejně
        FixedDiceRoller dice({3});
        CoachChoiceScope scope(TeamSide::HOME, {0});   // P385 A4: natočení = AI
        try {
            resolveBallAndChain(gs, 1, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_BNC_GFI);
            EXPECT_EQ(q.playerId, 1);
        }
    }
    auto gs = gfiFixture();
    FixedDiceRoller dice({3});
    CoachChoiceScope scope(TeamSide::HOME, {0, 0});   // P385 A4: natočení = AI, GFI ne
    std::vector<GameEvent> ev;
    resolveBallAndChain(gs, 1, dice, &ev);
    EXPECT_EQ(gfiCount(ev), 0);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{6, 7}));
}

// ============================================================================
// P366b (14.12.2026, uživatel „b ano“): blok B&C „following normal blocking rules“ (ř. 7819-7822) jde týmž
// `resolveBlock` jako každý blok (dřív zjednodušená kopie `bncBlock`: bez Wrestle, přehozu kostek, Fend …).
// B&C (5,7) MA 1, ST 3 vs soupeř ST 3 na (6,7) ⇒ 1 kostka; šablona 3 = rovně. Spoluhráč na (1,1) čeká ⇒ bez GFI.
// ============================================================================

namespace {
GameState blockFixture() {
    auto gs = bncState();
    makeBnC(gs, 1, {5, 7}, 1, 3);
    placePlayer(gs, 12, {6, 7}, TeamSide::AWAY);
    placePlayer(gs, 3, {1, 1}, TeamSide::HOME);
    return gs;
}
}  // namespace

// Fend: „Opposing players may not follow-up blocks made against this player“ (ř. 8113-8118) — dřív B&C následoval vždy.
TEST(BallAndChainBlock, FendStopsTheMandatoryFollowUp) {
    auto gs = blockFixture();
    gs.getPlayer(12).skills.add(SkillName::Fend);
    FixedDiceRoller dice({3, 3});   // rovně, Pushed
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position.x, 7) << "odtlačen";
    EXPECT_EQ(gs.getPlayer(1).position, (Position{5, 7})) << "Fend: bez follow-upu";
}

// Bez Fend povinný follow-up (ř. 7824-7825) zůstává.
TEST(BallAndChainBlock, FollowUpIsStillMandatory) {
    auto gs = blockFixture();
    FixedDiceRoller dice({3, 3});
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{6, 7}));
}

// Týmový přehoz kostek bloku (ř. 926-933): Attacker Down ⇒ AI přehodí ⇒ Pushed. Dřív bez přehozu B&C padl.
TEST(BallAndChainBlock, TeamRerollOfTheBlockDice) {
    auto gs = blockFixture();
    gs.homeTeam.rerolls = 1;
    FixedDiceRoller dice({3, 1, 3, 3, 3, 3, 3});   // rovně, AD, přehoz → Pushed
    auto r = resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.homeTeam.rerolls, 0);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
}

// Wrestle obránce na Both Down (ř. 8671-8676): oba leží bez brnění; B&C „Placed Prone … roll immediately for injury“
// (ř. 7826-7828) ⇒ hod na zranění, Stunned = KO. Dřív Wrestle nebyl: obránce sražen s hodem na brnění.
TEST(BallAndChainBlock, DefenderWrestleOnBothDown) {
    auto gs = blockFixture();
    gs.getPlayer(12).skills.add(SkillName::Wrestle);
    FixedDiceRoller dice({3, 2, 3, 3, 3, 3});   // rovně, Both Down; zranění B&C 3+3 = KO
    std::vector<GameEvent> ev;
    auto r = resolveBallAndChain(gs, 1, dice, &ev);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE) << "položen Wrestlem, bez brnění";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::KO) << "B&C: hod na zranění, Stunned = KO";
    EXPECT_FALSE(r.turnover) << "Placed Prone není turnover (ř. 368-372)";
    EXPECT_TRUE(std::any_of(ev.begin(), ev.end(), [](const GameEvent& e) {
        return e.type == GameEvent::Type::SKILL_USED && e.roll == static_cast<int>(SkillName::Wrestle);
    }));
}

// Foul Appearance blok B&C nezastaví (ř. 7821-7822 „it even ignores Foul Appearance!“) — žádný hod na odpor.
TEST(BallAndChainBlock, IgnoresFoulAppearance) {
    auto gs = blockFixture();
    gs.getPlayer(12).skills.add(SkillName::FoulAppearance);
    FixedDiceRoller dice({3, 3});   // rovně, Pushed (hod Foul Appearance by vzal 3 a blok by šel z další kostky)
    resolveBallAndChain(gs, 1, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position.x, 7);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{6, 7}));
}
