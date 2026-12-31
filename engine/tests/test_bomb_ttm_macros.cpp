#include <optional>
#include <gtest/gtest.h>
#include "bb/rules_engine.h"
#include "bb/macro_actions.h"
#include "bb/ttm_handler.h"
#include "bb/bomb_handler.h"
#include "bb/helpers.h"
#include "bb/dice.h"
#include "bb/macro_mcts.h"

using namespace bb;

// P268 (uživatel 9.11.2026: „bomba i hod spoluhráčem“): hlavní AI (MCTS na makroakcích) neměla makro pro bombu ani
// pro hod spoluhráčem — v kouři s goblini TV1500 (P267) 0 bomb a 0 hodů v 6 hrách.
//  - BOMB: bombař (nepohnul se, ř. 7949-7955) hodí na pole, kde výbuch srazí soupeře a nás ne
//    (cílové pole vždy, sousední na 4+, ř. 7968-7972; sražený náš = turnover, ř. 7956-7958).
//  - THROW_TEAM_MATE: Troll/Ripper hodí sousedního nosiče míče s Right Stuff aspoň 4 sloupce vpřed (jen rychlá/
//    krátká, ř. 8608-8609; vždy 3 rozptyly; po přistání smí nosič ještě táhnout — Right Stuff).
// Vedlejší vady téhož principu: nabídky TTM po mřížce do vzdálenosti 13 (i dlouhé, které resolver odmítne)
// a resolver TTM spotřeboval akci házeče i týmovou přihrávku DŘÍV, než zjistil, že cíl je mimo dosah.

static void place(GameState& gs, int id, Position pos, TeamSide side, std::initializer_list<SkillName> skills = {},
                  PlayerStats st = {6, 3, 3, 8}, int16_t cost = 50) {
    Player& p = gs.getPlayer(id);
    EXPECT_EQ(p.teamSide, side) << "placePlayer: id " << id << " patří druhé straně (strana se bere z id, R10 6.12.)";
    p.state = PlayerState::STANDING;
    p.position = pos;
    p.stats = st;
    p.movementRemaining = st.movement;
    p.cost = cost;   // P351: hodnota ze soupisky v tisících (lineman 50)
    for (SkillName s : skills) p.skills.add(s);
}

static GameState base() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.turnNumber = 3;
    gs.awayTeam.turnNumber = 3;
    gs.homeTeam.rerolls = 0;
    return gs;
}

static std::vector<Macro> macros(const GameState& gs) {
    std::vector<Macro> ms;
    getAvailableMacros(gs, ms);
    return ms;
}

// R11 7.12.2026 (ASan heap-use-after-free): dřív vracelo ukazatel do vektoru — `find(macros(gs), …)` pak ukazovalo
//   do dočasného vektoru zničeného na konci řádku a test četl uvolněnou paměť. Kopie místo ukazatele.
static std::optional<Macro> find(const std::vector<Macro>& ms, MacroType t, int playerId) {
    for (const auto& m : ms)
        if (m.type == t && m.playerId == playerId) return m;
    return std::nullopt;
}

// ───────────── BOMB ─────────────
static GameState bombState() {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
    place(gs, 12, {10, 7}, TeamSide::AWAY);
    place(gs, 13, {10, 8}, TeamSide::AWAY);
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    return gs;
}

TEST(BombTtmMacros, P268BombMacroOfferedAtAnOpponent) {
    const auto ms = macros(bombState());
    const std::optional<Macro> m = find(ms, MacroType::BOMB, 1);
    ASSERT_TRUE(m.has_value());
    // cíl u shluku 12+13: oba v dosahu výbuchu (review M2: stojící v cílovém poli by bombu spíš chytil, takže se
    // míří i na prázdné pole vedle)
    EXPECT_LE(m->targetPos.distanceTo(Position{10, 7}), 1);
    EXPECT_LE(m->targetPos.distanceTo(Position{10, 8}), 1);
}

TEST(BombTtmMacros, P268NoBombWhereOurPlayerWouldBeHit) {
    GameState gs = bombState();
    gs.getPlayer(13).position = {20, 1};
    place(gs, 2, {11, 7}, TeamSide::HOME);   // náš vedle jediného cíle
    EXPECT_FALSE(find(macros(gs), MacroType::BOMB, 1).has_value());
}

TEST(BombTtmMacros, P268NoBombAfterTheBombardierMoved) {
    GameState gs = bombState();
    gs.getPlayer(1).hasMoved = true;           // ř. 7953-7955: nesmí se pohnout před hodem
    EXPECT_FALSE(find(macros(gs), MacroType::BOMB, 1).has_value());
}

TEST(BombTtmMacros, P268BombMacroExpandsToABombThrow) {
    GameState gs = bombState();
    const std::optional<Macro> m = find(macros(gs), MacroType::BOMB, 1);
    ASSERT_TRUE(m.has_value());
    const Macro mc = *m;
    FixedDiceRoller dice(std::vector<int>(40, 6));   // přesný hod, sousedé 4+ zasaženi, zbroj neprorazí? 6+6 > 8
    auto r = greedyExpandMacro(gs, mc, dice);
    ASSERT_FALSE(r.actions.empty());
    EXPECT_EQ(r.actions.front().type, ActionType::BOMB_THROW);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_NE(gs.getPlayer(12).state, PlayerState::STANDING);
}

// ───────────── THROW_TEAM_MATE ─────────────
static GameState ttmState() {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::ThrowTeamMate}, {4, 5, 1, 9});   // Troll
    place(gs, 2, {6, 7}, TeamSide::HOME, {SkillName::RightStuff, SkillName::Stunty}, {6, 2, 3, 7});
    place(gs, 12, {3, 1}, TeamSide::AWAY);
    gs.ball.isHeld = true;
    gs.ball.carrierId = 2;
    gs.ball.position = {6, 7};
    return gs;
}

TEST(BombTtmMacros, P268TtmMacroThrowsTheCarrierForward) {
    const auto ms = macros(ttmState());
    const std::optional<Macro> m = find(ms, MacroType::THROW_TEAM_MATE, 1);
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->targetId, 2);
    // aspoň 4 sloupce vpřed (3 rozptyly; po přistání goblin smí táhnout dál), v dosahu rychlá/krátká
    EXPECT_GE(m->targetPos.x, 6 + 4);
    PassRange band;
    ASSERT_TRUE(passRangeFromOffset(m->targetPos.x - 5, m->targetPos.y - 7, band));
    EXPECT_TRUE(band == PassRange::QUICK_PASS || band == PassRange::SHORT_PASS);
}

TEST(BombTtmMacros, P268NoTtmWithoutRightStuffOrAfterThePassAction) {
    GameState gs = ttmState();
    gs.getPlayer(2).skills = SkillSet{};
    EXPECT_FALSE(find(macros(gs), MacroType::THROW_TEAM_MATE, 1).has_value());
    GameState gs2 = ttmState();
    gs2.homeTeam.passUsedThisTurn = true;         // TTM je přihrávková akce týmu
    EXPECT_FALSE(find(macros(gs2), MacroType::THROW_TEAM_MATE, 1).has_value());
}

TEST(BombTtmMacros, P268TtmMacroExpandsToAThrow) {
    GameState gs = ttmState();
    const std::optional<Macro> m = find(macros(gs), MacroType::THROW_TEAM_MATE, 1);
    ASSERT_TRUE(m.has_value());
    const Macro mc = *m;
    FixedDiceRoller dice(std::vector<int>(40, 6));
    auto r = greedyExpandMacro(gs, mc, dice);
    ASSERT_FALSE(r.actions.empty());
    EXPECT_EQ(r.actions.front().type, ActionType::THROW_TEAM_MATE);
    EXPECT_TRUE(gs.homeTeam.passUsedThisTurn);
}

// ───────────── vedlejší vady (týž princip) ─────────────
TEST(BombTtmMacros, P268TtmOffersOnlyQuickOrShort) {
    std::vector<Action> acts;
    getAvailableActions(ttmState(), acts);
    int n = 0;
    for (const auto& a : acts) {
        if (a.type != ActionType::THROW_TEAM_MATE) continue;
        ++n;
        PassRange band;
        ASSERT_TRUE(passRangeFromOffset(a.target.x - 5, a.target.y - 7, band));
        EXPECT_TRUE(band == PassRange::QUICK_PASS || band == PassRange::SHORT_PASS) << a.target.x << "," << a.target.y;
    }
    EXPECT_GT(n, 0);   // pozitivní kontrola
}

TEST(BombTtmMacros, P268IllegalTtmTargetDoesNotSpendTheAction) {
    GameState gs = ttmState();
    FixedDiceRoller dice({});
    auto r = resolveThrowTeamMate(gs, 1, 2, {17, 7}, dice, nullptr);   // 12 polí = dlouhá
    EXPECT_FALSE(r.success);
    EXPECT_FALSE(gs.getPlayer(1).hasActed);
    EXPECT_FALSE(gs.homeTeam.passUsedThisTurn);
}

// ───────────── P351: cena zásahu podle hodnoty hráče ─────────────
// Uživatel 8.12.2026: „cena pole se měří podle ceny hráče“ (hodnota ze soupisky, lineman 50 tis. = 1) a „cenu dej
// i našim - zasáhnout našeho cenného je horší“. Na agilního dál jen šance, že přesnou bombu nechytí (ř. 7959-7961).
TEST(BombTtmMacros, P351BombGoesForTheMoreValuablePlayer) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
    place(gs, 12, {8, 3}, TeamSide::AWAY, {SkillName::NoHands}, {6, 3, 3, 8}, 50);     // lineman
    place(gs, 13, {8, 11}, TeamSide::AWAY, {SkillName::NoHands}, {5, 5, 2, 9}, 140);   // ogre
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    bool nas = false;
    EXPECT_DOUBLE_EQ(bombSquareValue(gs, {8, 3}, TeamSide::HOME, nas), 1.0);   // cílové pole srazí vždy (ř. 7968-7972)
    EXPECT_DOUBLE_EQ(bombSquareValue(gs, {8, 11}, TeamSide::HOME, nas), 2.8);
    EXPECT_DOUBLE_EQ(bombSquareValue(gs, {9, 11}, TeamSide::HOME, nas), 1.4);  // sousední na 4+ ⇒ polovina
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), false);
    EXPECT_EQ(c.pos, (Position{8, 11}));
    EXPECT_DOUBLE_EQ(c.value, 2.8);
}

TEST(BombTtmMacros, P351HittingOurValuablePlayerCostsMore) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
    place(gs, 2, {12, 7}, TeamSide::HOME, {}, {6, 3, 3, 8}, 50);     // náš lineman
    place(gs, 3, {12, 11}, TeamSide::HOME, {}, {5, 5, 2, 9}, 140);   // náš ogre
    bool nas = false;
    EXPECT_DOUBLE_EQ(bombSquareValue(gs, {13, 7}, TeamSide::HOME, nas), -1.0);   // −2 × 0,5 × 1
    EXPECT_TRUE(nas);
    EXPECT_DOUBLE_EQ(bombSquareValue(gs, {13, 11}, TeamSide::HOME, nas), -2.8);  // −2 × 0,5 × 2,8
    EXPECT_TRUE(nas);
}

// P418f (24.12.2026): validace plánu v MacroMCTSPolicy žádala přesnou shodu cíle s nabídkou rules_engine, která TTM
//   nabízí jen po mřížce 3 polí ⇒ makro hodu na jiné pole v dosahu se zamítlo a hrál greedy (14× zvoleno, 0× hod).
//   Nově: u hodu stačí vrhač + hozený + cíl v dosahu (ttmTargetLegal); u ostatních akcí přesná shoda dál.
TEST(BombTtmMacros, P418fPlannedTtmOffGridTargetIsAvailable) {
    const GameState gs = ttmState();
    std::vector<Action> avail;
    getAvailableActions(gs, avail);
    auto offered = [&](Position t) {
        for (const auto& a : avail)
            if (a.type == ActionType::THROW_TEAM_MATE && a.target == t) return true;
        return false;
    };
    int offGrid = 0, onGrid = 0;
    for (int8_t x = 0; x < 26; ++x)
        for (int8_t y = 0; y < 15; ++y) {
            const Position t{x, y};
            const Action planned{ActionType::THROW_TEAM_MATE, 1, 2, t};
            const bool legal = t != gs.getPlayer(1).position && ttmTargetLegal(gs.getPlayer(1), t);
            EXPECT_EQ(planActionAvailable(planned, avail, gs), legal || offered(t)) << int(x) << "," << int(y);
            if (legal && !offered(t)) ++offGrid;
            if (offered(t)) ++onGrid;
        }
    EXPECT_GT(offGrid, 0) << "pozitivní kontrola: existují cíle v dosahu mimo mřížku (dřív zamítnuté)";
    EXPECT_GT(onGrid, 0);
    // jiný vrhač / hozený ⇒ ne; MOVE na pole mimo nabídku ⇒ ne (přesná shoda zůstává)
    EXPECT_FALSE(planActionAvailable(Action{ActionType::THROW_TEAM_MATE, 1, 12, {9, 7}}, avail, gs));
    EXPECT_FALSE(planActionAvailable(Action{ActionType::MOVE, 1, -1, {20, 7}}, avail, gs));
    // cíl mimo hřiště ⇒ ne (kontrola P418f, mutace bez isOnPitch přežila)
    EXPECT_FALSE(planActionAvailable(Action{ActionType::THROW_TEAM_MATE, 1, 2, {-1, 7}}, avail, gs));
    // hráč bez Throw Team-Mate vedle hozeného ⇒ ne, i když cíl je v dosahu (mutace bez shody vrhače přežila)
    GameState gs3 = gs;
    place(gs3, 3, {7, 7}, TeamSide::HOME);
    std::vector<Action> avail3;
    getAvailableActions(gs3, avail3);
    ASSERT_TRUE(ttmTargetLegal(gs3.getPlayer(3), {10, 7}));
    EXPECT_FALSE(planActionAvailable(Action{ActionType::THROW_TEAM_MATE, 3, 2, {10, 7}}, avail3, gs3));
}

// P418h (24.12.2026): týž princip jako P418f u bomby — makro (chooseBombTarget) míří i na prázdné pole vedle soupeřů,
//   rules_engine nabízí BOMB_THROW jen na pole stojících soupeřů ⇒ plán se zamítl (kontrola P418f: ~1/3 bomb fallback).
//   Bomba se hází podle pravidel přihrávky na libovolné pole (ř. 7949-7952); legalitu cíle hlídá passTargetLegal.
TEST(BombTtmMacros, P418hPlannedBombOnEmptySquareIsAvailable) {
    const GameState gs = bombState();
    std::vector<Action> avail;
    getAvailableActions(gs, avail);
    auto offered = [&](Position t) {
        for (const auto& a : avail)
            if (a.type == ActionType::BOMB_THROW && a.target == t) return true;
        return false;
    };
    int extra = 0;
    for (int8_t x = 0; x < 26; ++x)
        for (int8_t y = 0; y < 15; ++y) {
            const Position t{x, y};
            const bool legal = t != gs.getPlayer(1).position && passTargetLegal(gs, gs.getPlayer(1), t).legal;
            EXPECT_EQ(planActionAvailable(Action{ActionType::BOMB_THROW, 1, -1, t}, avail, gs), legal || offered(t))
                << int(x) << "," << int(y);
            extra += legal && !offered(t);
        }
    EXPECT_GT(extra, 0) << "pozitivní kontrola: prázdná pole v dosahu mimo nabídku (dřív zamítnutá)";
    EXPECT_TRUE(planActionAvailable(Action{ActionType::BOMB_THROW, 1, -1, {9, 7}}, avail, gs)) << "prázdné pole u soupeře";
    EXPECT_FALSE(planActionAvailable(Action{ActionType::BOMB_THROW, 1, -1, {-1, 7}}, avail, gs));
    // bombardier, který se už pohnul, v nabídce není ⇒ ne
    GameState moved = gs;
    moved.getPlayer(1).hasMoved = true;
    std::vector<Action> availMoved;
    getAvailableActions(moved, availMoved);
    EXPECT_FALSE(planActionAvailable(Action{ActionType::BOMB_THROW, 1, -1, {9, 7}}, availMoved, moved));
    // hráč bez Bombardier ⇒ ne
    GameState other = gs;
    place(other, 3, {5, 9}, TeamSide::HOME);
    std::vector<Action> availOther;
    getAvailableActions(other, availOther);
    ASSERT_TRUE(passTargetLegal(other, other.getPlayer(3), {9, 7}).legal);
    EXPECT_FALSE(planActionAvailable(Action{ActionType::BOMB_THROW, 3, -1, {9, 7}}, availOther, other));
}

// ───────────── P418i-1: očekávaná hodnota hodu bombou ─────────────
// Uživatel 24.12.2026 („2 ano“): AI má cíl bomby hodnotit včetně fumble, rozptylu a vlastních sražených. Fumble =
// kostka 1 nebo kostka + modifikátory ≤ 1 (ř. 1739-1747), bomba se hází jako míč (ř. 7949-7958: Stunty −1 ř. 8533,
// zóny), fumble vybuchne v poli házeče (ř. 7967-7968), cílové pole srazí vždy, sousední na 4+ (ř. 7968-7972).
// Házeč (5,7) se Stunty, AG 3; soupeři bez rukou (8,6) a (8,8) ⇒ cíl (8,7): cena 0,5 + 0,5 = 1, rychlá přihrávka.
static GameState p418iState(bool crowd) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::Stunty});
    place(gs, 12, {8, 6}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {8, 8}, TeamSide::AWAY, {SkillName::NoHands});
    if (crowd) {   // bombař mezi čtyřmi našimi, dva soupeři v kontaktu (2 zóny) ⇒ rychlá +1, Stunty −1, zóny −2 ⇒ 6+
        place(gs, 2, {4, 7}, TeamSide::HOME);
        place(gs, 3, {6, 7}, TeamSide::HOME);
        place(gs, 4, {5, 6}, TeamSide::HOME);
        place(gs, 5, {5, 8}, TeamSide::HOME);
        place(gs, 14, {4, 6}, TeamSide::AWAY, {SkillName::NoHands});
        place(gs, 15, {4, 8}, TeamSide::AWAY, {SkillName::NoHands});
    }
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    return gs;
}

TEST(BombTtmMacros, P418iLonelyBomberThrowsAtFourPlus) {
    const GameState gs = p418iState(false);
    const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(1), {8, 7});
    // rychlá +1, Stunty −1 ⇒ 4+; fumble jen kostka 1; bez přehozu
    EXPECT_DOUBLE_EQ(e.pFumble, 1.0 / 6.0);
    EXPECT_DOUBLE_EQ(e.pAccurate, 3.0 / 6.0);
    EXPECT_DOUBLE_EQ(e.pInaccurate, 2.0 / 6.0);
    EXPECT_DOUBLE_EQ(e.evAccurate, 0.5 * 1.0);           // oba soupeři vedle cíle
    EXPECT_DOUBLE_EQ(e.evFumble, -2.0 / 6.0);            // výbuch v poli házeče: náš lineman −2
    EXPECT_DOUBLE_EQ(e.pIntercept, 0.0);                 // bez rukou nezachytí
    EXPECT_GT(e.ev, 0.0);
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), false);
    ASSERT_GE(c.pos.x, 0) << "osamělý bombař s 4+ hází";
    EXPECT_GT(c.ev, 0.0);
    EXPECT_TRUE(find(macros(gs), MacroType::BOMB, 1).has_value());
}

TEST(BombTtmMacros, P418iRerollLowersTheFumble) {
    GameState gs = p418iState(false);
    gs.homeTeam.rerolls = 1;   // týmový přehoz na fumble (bomb_handler, P251)
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), {8, 7}).pFumble, 1.0 / 36.0);
    gs.getPlayer(1).skills.add(SkillName::Loner);   // Loner týmový přehoz na bombu nebere
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), {8, 7}).pFumble, 1.0 / 6.0);
    gs.homeTeam.rerolls = 0;
    gs.getPlayer(1).skills.add(SkillName::Pro);      // Pro 4+ ⇒ přehoz s pravděpodobností ½
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), {8, 7}).pFumble, 1.0 / 6.0 * (0.5 + 0.5 / 6.0));
}

TEST(BombTtmMacros, P418iBomberAmongOwnPlayersAtSixPlusDoesNotThrow) {
    const GameState gs = p418iState(true);
    bool nas = true;
    ASSERT_DOUBLE_EQ(bombSquareValue(gs, {8, 7}, TeamSide::HOME, nas), 1.0);
    ASSERT_FALSE(nas) << "cíl sám je bez našich — dřívější pravidlo by hodilo";
    const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(1), {8, 7});
    EXPECT_DOUBLE_EQ(e.pFumble, 3.0 / 6.0);   // kostka 1-3: 3 − 2 ≤ 1
    EXPECT_LT(e.evFumble, -2.0);              // házeč −2, čtyři naši vedle −1, dva soupeři vedle +0,5: ½ · (−5)
    EXPECT_LT(e.ev, 0.0);
    long cnt[8];
    takeBombEvCounters(cnt);
    EXPECT_EQ(chooseBombTarget(gs, gs.getPlayer(1), false).pos.x, -1);
    takeBombEvCounters(cnt);
    EXPECT_EQ(cnt[0], 1);
    EXPECT_EQ(cnt[1], 1) << "dřívější pravidlo by hodilo";
    EXPECT_EQ(cnt[2], 0);
    EXPECT_EQ(cnt[3], 1);
    EXPECT_EQ(cnt[4], 1) << "hlavní důvod fumble";
    EXPECT_FALSE(find(macros(gs), MacroType::BOMB, 1).has_value()) << "makro BOMB se nenabídne";
    // povinný hod chycené bomby (mustThrow) zůstává: hodit se musí
    EXPECT_GE(chooseBombTarget(gs, gs.getPlayer(1), true).pos.x, 0);
}

// Kostky: model počítá fumble 6+ na kostce 1-3 (ř. 1739-1747). Kostka 3 bez přehozu ⇒ výbuch v poli házeče a turnover
// (ř. 7956-7958, 7967-7968); kostka 4 ⇒ nepřesná, 3 rozptyly (D8 3 = východ) ⇒ dopad (11,7), mimo naše ⇒ bez turnoveru.
TEST(BombTtmMacros, P418iFixedDiceMatchTheModelBranches) {
    {
        GameState gs = p418iState(true);
        std::vector<int> rolls(80, 4);   // kostka 3, pak sousedé výbuchu, zbroj a zranění
        rolls[0] = 3;
        FixedDiceRoller dice(rolls);
        const ActionResult r = resolveBombThrow(gs, 1, {8, 7}, dice, nullptr);
        EXPECT_TRUE(r.turnover);
        EXPECT_NE(gs.getPlayer(1).state, PlayerState::STANDING) << "fumble: házeč ve středu výbuchu";
    }
    {
        GameState gs = p418iState(true);
        std::vector<int> rolls(80, 4);   // kostka 4, rozptyl D8 3 (východ) ×3
        rolls[1] = rolls[2] = rolls[3] = 3;
        FixedDiceRoller dice(rolls);
        const ActionResult r = resolveBombThrow(gs, 1, {8, 7}, dice, nullptr);
        EXPECT_FALSE(r.turnover);
        EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING) << "kostka 4 není fumble (pozitivní kontrola hranice)";
    }
}

// Stavy pro MC a paritu s PHP (BombTargetTest::p418iParita, tytéž stavy a čísla). Cíl ve `t`.
//  0 osamělý 4+, 1 dav 6+, 2 chytač soupeře v cíli (chycení +1, hod dál = řetěz), 3 zachycení obratným s Catch v lijáku
//  (házeč s Pass), 4 naši stojí v dosahu rozptylu (chytí a hodí dál), 5 Safe Throw proti zachycení, 6 Pro + týmový přehoz,
//  7 chytač soupeře s Catch v cíli, ležící soupeř u cíle, náš v rozptylu s týmovým přehozem.
// Leader (26.12.2026; kontrola leader-cpp2, G3): stavy 10-17 s týmovým přehozem v různých podobách, parita s PHP
//   BombTarget::odhad na týchž stavech. Házeč 1 (Bombardier) na (5,7), cíl (8,7) s chytačem soupeře 14 (Catch), soupeři 12, 13
//   (NoHands) vedle, Leader = hráč 2 na (4,7). 10 Leader leží, 11 omráčený, 12 v záloze, 13 přehoz už použit (běžný 1 + Leader
//   přehoz, spotřeboval se Leader), 14 Pro + Leader na hřišti, 15 Pro + přehoz už použit, 16 Pro + Leader KO, 17 běžný přehoz 1
//   bez Leader přehozu (Leader hráč 2 na hřišti).
static GameState p418iLeaderState(int k, Position& t) {
    GameState gs = base();
    t = {8, 7};
    const bool pro = k == 14 || k == 15 || k == 16;
    place(gs, 1, {5, 7}, TeamSide::HOME, pro ? std::initializer_list<SkillName>{SkillName::Bombardier, SkillName::Pro}
                                             : std::initializer_list<SkillName>{SkillName::Bombardier});
    place(gs, 12, {8, 6}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {8, 8}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 14, {8, 7}, TeamSide::AWAY, {SkillName::Catch});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    place(gs, 2, {4, 7}, TeamSide::HOME, {SkillName::Leader});   // i ve stavu 17 (jako PHP skript): jen bez Leader přehozu
    gs.homeTeam.leaderRerolls = k == 17 ? 0 : 1;
    Player& l = gs.getPlayer(2);
    if (k == 10) l.state = PlayerState::PRONE;
    if (k == 11) l.state = PlayerState::STUNNED;
    if (k == 12) { l.state = PlayerState::OFF_PITCH; l.position = {-1, -1}; }
    if (k == 16) { l.state = PlayerState::KO; l.position = {-1, -1}; }
    gs.homeTeam.rerolls = (k == 13 || k == 15 || k == 17) ? 1 : 0;
    if (k == 13) gs.homeTeam.rerolls = 1, gs.homeTeam.leaderRerolls = 0, gs.homeTeam.rerollUsedThisTurn = true;
    if (k == 15) gs.homeTeam.rerolls = 0, gs.homeTeam.leaderRerolls = 0, gs.homeTeam.rerollUsedThisTurn = true;
    return gs;
}

static GameState p418iParityState(int k, Position& t) {
    if (k >= 10) return p418iLeaderState(k, t);
    if (k <= 1) { t = {8, 7}; return p418iState(k == 1); }
    GameState gs = base();
    t = {11, 7};
    place(gs, 12, {11, 6}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {11, 8}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    switch (k) {
        case 2:
            place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
            place(gs, 14, {11, 7}, TeamSide::AWAY, {}, {6, 3, 2, 8}, 60);
            break;
        case 3:
        case 5:
            gs.weather = Weather::POURING_RAIN;
            place(gs, 1, {4, 7}, TeamSide::HOME, {SkillName::Bombardier, k == 3 ? SkillName::Pass : SkillName::SafeThrow});
            place(gs, 15, {7, 7}, TeamSide::AWAY, {SkillName::Catch}, {6, 3, 4, 8});
            break;
        case 4:
            place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
            place(gs, 2, {13, 7}, TeamSide::HOME);
            place(gs, 3, {11, 9}, TeamSide::HOME);
            break;
        case 6:
            place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::Stunty, SkillName::Pro});
            gs.homeTeam.rerolls = 1;
            break;
        case 8:   // Leader (26.12.2026, parita s PHP 27d4154ad): stav 7, běžný přehoz 0, Leader přehoz 1, Leader (hráč 2) na hřišti
        case 9:   // totéž, Leader KO ⇒ Leader přehoz nejde použít
            place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
            place(gs, 14, {11, 7}, TeamSide::AWAY, {SkillName::Catch});
            gs.getPlayer(13).state = PlayerState::PRONE;
            place(gs, 2, {13, 7}, TeamSide::HOME, {SkillName::Leader});
            gs.homeTeam.rerolls = 0;
            gs.homeTeam.leaderRerolls = 1;
            if (k == 9) { gs.getPlayer(2).state = PlayerState::KO; gs.getPlayer(2).position = {-1, -1}; }
            break;
        default:
            place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
            place(gs, 14, {11, 7}, TeamSide::AWAY, {SkillName::Catch});
            gs.getPlayer(13).state = PlayerState::PRONE;
            place(gs, 2, {13, 7}, TeamSide::HOME);
            gs.homeTeam.rerolls = 1;
            break;
    }
    return gs;
}

// Odhad proti skutečnému hodu enginem (resolveBombThrow, Monte Carlo 20000 hodů na stav): turnover ±0,02, hodnota
// (sražení: soupeř +cena, ležící 0,3, náš −2×cena) ±0,08 — šum MC a zbylé aproximace (Pro se v řetězu nespotřebuje).
TEST(BombTtmMacros, P418iEstimateMatchesTheEngine) {
    for (int k = 0; k <= 7; ++k) {
        Position t;
        const GameState gs = p418iParityState(k, t);
        const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(1), t);
        DiceRoller dice(4181 + k);
        double to = 0, v = 0;
        const int n = 20000;
        for (int i = 0; i < n; ++i) {
            GameState c = gs;
            std::vector<GameEvent> ev;
            to += resolveBombThrow(c, 1, t, dice, &ev).turnover;
            for (const auto& x : ev) {
                if (x.type != GameEvent::Type::KNOCKED_DOWN) continue;
                const Player& p = gs.getPlayer(x.playerId);
                v += p.teamSide == TeamSide::HOME ? -2.0 * p.cost / 50.0
                                                  : (p.state == PlayerState::STANDING ? 1.0 : 0.3) * p.cost / 50.0;
            }
        }
        EXPECT_NEAR(e.pTurnover, to / n, 0.02) << "stav " << k;
        EXPECT_NEAR(e.ev, v / n, 0.08) << "stav " << k;
    }
}

// Parita s PHP (BombTargetTest::testP418iEstimateEqualsTheCppNumbers): týž odhad na týchž stavech (na 1e-9).
TEST(BombTtmMacros, P418iEstimateEqualsThePhpNumbers) {
    const double want[18][2] = {
        {0.27487881978352874, 0.18534395429823133}, {-2.3659396789792786, 0.56095073052737943},
        {0.54550782501487571, 0.21496674997021478}, {0.16015755169273704, 0.1782071888778487},
        {0.1322066267199441, 0.25345037369926393}, {-0.23163863100973198, 0.33703452888834595},
        {0.26399739583333343, 0.16666666666666666}, {0.28004483999444918, 0.18215223523531521},
        // Leader (stavy 8, 9): PHP BombTarget::odhad v kopii main 27d4154ad (rr 0, Leader přehoz 1; Leader na hřišti / KO)
        {0.28004483996922991, 0.18215223524935287}, {0.0071424802846350999, 0.26314702221391512},
        // Leader (stavy 10-17, viz p418iLeaderState): PHP BombTarget::odhad na main, skript php_bomb_g3.php
        {-0.61488512152223473, 0.42128171320857566}, {-0.61488512152223473, 0.42128171320857566},
        {-0.19028137559145575, 0.34828712206501433}, {-0.69630934524420907, 0.43422306209334727},
        {-0.35400704083121659, 0.35032929212239816}, {-0.4754446725870754, 0.38007736730214858},
        {-0.017605291797488459, 0.28691330546165944}, {-0.2507002284755746, 0.32498288156478822},
    };
    for (int k = 0; k <= 17; ++k) {
        Position t;
        const GameState gs = p418iParityState(k, t);
        const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(1), t);
        EXPECT_NEAR(e.ev, want[k][0], 1e-9) << "stav " << k;
        EXPECT_NEAR(e.pTurnover, want[k][1], 1e-9) << "stav " << k;
    }
    Position t;
    const GameState lonely = p418iParityState(0, t);
    EXPECT_EQ(estimateBombThrow(lonely, lonely.getPlayer(1), {5, 7}).ev, 0.0) << "vlastní pole není cíl";
    // mimo hřiště (i {-1,-1} = chooseBombTarget „bez cíle“) samé nuly — dřív čtení mimo pole (pád)
    for (const Position off : {Position{-1, -1}, Position{5, -1}, Position{26, 7}}) {
        const BombThrowEstimate z = estimateBombThrow(lonely, lonely.getPlayer(1), off);
        EXPECT_EQ(z.ev, 0.0);
        EXPECT_EQ(z.pTurnover, 0.0);
    }
    // P418i-1c N5: házeč mimo hřiště (záloha s výchozím polem (0,0), vyloučený {-1,-1}) samé nuly — dřív hod z (0,0),
    //   PHP výjimka
    EXPECT_GT(estimateBombThrow(lonely, lonely.getPlayer(1), t).pFumble, 0.0) << "pozitivní kontrola: na hřišti hází";
    for (const Position from : {Position{0, 0}, Position{-1, -1}}) {
        GameState out = lonely;
        out.getPlayer(1).state = PlayerState::OFF_PITCH;
        out.getPlayer(1).position = from;
        EXPECT_GT(estimateBombThrow(lonely, lonely.getPlayer(1), Position{3, 3}).pFumble, 0.0) << "pozitivní kontrola: (3,3) v dosahu";
        const BombThrowEstimate z = estimateBombThrow(out, out.getPlayer(1), Position{3, 3});
        EXPECT_EQ(z.ev, 0.0);
        EXPECT_EQ(z.pTurnover, 0.0);
        EXPECT_EQ(z.pFumble, 0.0);
        // P418i-1d (kontrola 4, nález 7): ani výběr cíle — dřív AI větev vracela (8,0); PHP vyber() null
        for (const bool must : {false, true}) {
            ASSERT_TRUE(chooseBombTarget(lonely, lonely.getPlayer(1), must).pos.isOnPitch()) << "pozitivní kontrola " << must;
            EXPECT_EQ(chooseBombTarget(out, out.getPlayer(1), must).pos.x, -1) << must << " " << static_cast<int>(from.x);
        }
    }
}

// Pass přehodí i fumble bomby zdarma (ř. 8336-8337), Pro + týmový přehoz hodu Pro (ř. 8385-8387) ⇒ ½ + ½·½.
TEST(BombTtmMacros, P418iPassAndProWithTeamRerollTheFumble) {
    Position t;
    GameState gs = p418iParityState(6, t);
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), {8, 7}).pFumble, 1.0 / 6.0 * (1.0 - 0.75 + 0.75 / 6.0));
    gs.getPlayer(1).skills.add(SkillName::Pass);
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), {8, 7}).pFumble, 1.0 / 36.0) << "Pass má přednost";
}

// Rozptyl: 3× D8 od cíle, dopad mimo hřiště bez účinku (ř. 7964-7968). Kontrola výčtem všech 512 kombinací proti ceně
// pole; soupeři bez rukou (nikdo nechytá), cíl u kraje ⇒ velká část dopadů mimo hřiště.
TEST(BombTtmMacros, P418iScatterEnumeratesThreeD8AndIgnoresOffPitch) {
    GameState gs = base();
    place(gs, 1, {3, 3}, TeamSide::HOME, {SkillName::Bombardier});   // mimo dosah rozptylu (sám by bombu chytil)
    place(gs, 12, {7, 0}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {9, 0}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 14, {8, 2}, TeamSide::AWAY, {SkillName::NoHands}, {6, 3, 3, 8}, 90);
    gs.ball.isHeld = false;
    gs.ball.position = {20, 10};
    const Position t{8, 0};
    const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(1), t);
    double sum = 0.0;
    int off = 0;
    for (int a = 1; a <= 8; ++a)
        for (int b = 1; b <= 8; ++b)
            for (int c = 1; c <= 8; ++c) {
                const Position s1 = scatterDirection(a), s2 = scatterDirection(b), s3 = scatterDirection(c);
                const Position q{static_cast<int8_t>(t.x + s1.x + s2.x + s3.x), static_cast<int8_t>(t.y + s1.y + s2.y + s3.y)};
                if (!q.isOnPitch()) { ++off; continue; }
                bool nas = false;
                sum += bombSquareValue(gs, q, TeamSide::HOME, nas) / 512.0;
            }
    ASSERT_GT(off, 100) << "pozitivní kontrola: velká část rozptylů mimo hřiště";
    EXPECT_NEAR(e.evScatter, e.pInaccurate * sum, 1e-12);
}

// Hail Mary jen bez kandidáta na pravítku (P263, beze změny P418i-1): bombař s Hail Mary Pass, tři soupeři bez rukou
// v kontaktu a dva naši za ním (pravítko: rychlá +1, zóny −3 ⇒ fumble 1-3, záporná EV), shluk soupeřů daleko (Hail Mary: fumble jen 1, kladná EV).
TEST(BombTtmMacros, P418iHailMaryOnlyWithoutARulerCandidate) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::HailMaryPass});
    place(gs, 12, {6, 6}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {6, 7}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 14, {6, 8}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 2, {4, 6}, TeamSide::HOME);   // dva naši za bombařem: fumble na pravítku (1-3) je drahý, u Hail Mary (1) méně
    place(gs, 3, {4, 8}, TeamSide::HOME);
    int id = 15;
    for (int8_t x = 21; x <= 23; ++x)
        for (int8_t y = 6; y <= 8; ++y)
            if (!(x == 22 && y == 7) && id <= 22) place(gs, id++, {x, y}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    bool nas = true;
    ASSERT_GE(bombSquareValue(gs, {7, 7}, TeamSide::HOME, nas), 1.0);
    ASSERT_FALSE(nas) << "kandidát na pravítku existuje";
    EXPECT_LT(estimateBombThrow(gs, gs.getPlayer(1), {7, 7}).ev, 0.0);
    const BombThrowEstimate hm = estimateBombThrow(gs, gs.getPlayer(1), {22, 7});
    ASSERT_TRUE(passTargetLegal(gs, gs.getPlayer(1), {22, 7}).hailMary);
    EXPECT_GT(hm.ev, 0.0) << "pozitivní kontrola: Hail Mary by se vyplatila";
    EXPECT_EQ(chooseBombTarget(gs, gs.getPlayer(1), false).pos.x, -1) << "pravítkový kandidát Hail Mary nepustí";
}

// P418i-1d (kontrola 4, mutace C10): Hail Mary jen na pole, kde do 4 polí není náš (P263). Bez kandidáta na
// pravítku, shluk soupeřů u x = 21-23, náš na (18,7): nejlepší (22,7) je od něj přesně 4 ⇒ vyřazen, vyhraje pole dál.
TEST(BombTtmMacros, P418iHailMaryKeepsFourSquaresFromOurPlayer) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::HailMaryPass});
    place(gs, 2, {18, 7}, TeamSide::HOME);
    int id = 15;
    for (int8_t x = 21; x <= 23; ++x)
        for (int8_t y = 6; y <= 8; ++y)
            if (!(x == 22 && y == 7) && id <= 22) place(gs, id++, {x, y}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    ASSERT_TRUE(passTargetLegal(gs, gs.getPlayer(1), {22, 7}).hailMary);
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), false);
    ASSERT_TRUE(c.pos.isOnPitch());
    EXPECT_TRUE(c.hailMary);
    EXPECT_GT(c.pos.distanceTo({18, 7}), 4) << static_cast<int>(c.pos.x) << "," << static_cast<int>(c.pos.y);
    EXPECT_GT(estimateBombThrow(gs, gs.getPlayer(1), {22, 7}).ev, c.ev + 0.05) << "pozitivní kontrola: (22,7) by vyhrálo";
}

// P418i-1d (kontrola 4, mutace C6): náš chytač s Pro a Lonerem — po neúspěšném Pro bere týmový přehoz jen na 4+
// (½·½·½). Chytač má Pass, takže Loner mění jen chycení.
TEST(BombTtmMacros, P418iProAndLonerCatcherHalvesTheTeamReroll) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::Pass, SkillName::NoHands});
    place(gs, 2, {11, 7}, TeamSide::HOME, {SkillName::Pass, SkillName::Pro}, {6, 3, 2, 8});
    place(gs, 12, {11, 6}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    gs.homeTeam.rerolls = 1;
    const double ev = estimateBombThrow(gs, gs.getPlayer(1), {11, 7}).ev;
    gs.getPlayer(2).skills.add(SkillName::Loner);
    EXPECT_GT(std::abs(estimateBombThrow(gs, gs.getPlayer(1), {11, 7}).ev - ev), 1e-3);
}

// P418i-1d (PHP mutace PD9, parita): hod chycené bomby při shodě ceny nejdál od našich — vzdálenost po obou osách
TEST(BombTtmMacros, P418iCaughtBombDistanceCountsBothAxes) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME);
    place(gs, 12, {10, 7}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {10, 11}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 2, {12, 7}, TeamSide::HOME);
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    bool nas = false;
    ASSERT_DOUBLE_EQ(bombSquareValue(gs, {10, 7}, TeamSide::HOME, nas), bombSquareValue(gs, {10, 11}, TeamSide::HOME, nas));
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), true);
    EXPECT_EQ(c.pos, (Position{10, 11})) << static_cast<int>(c.pos.x) << "," << static_cast<int>(c.pos.y);
}

// P418i-1d (PHP mutace PD7, parita): šance nechycení podle hráče — dva soupeři s jinou AG
TEST(BombTtmMacros, P418iCatchChanceIsPerPlayer) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME);
    place(gs, 12, {8, 3}, TeamSide::AWAY, {}, {6, 3, 4, 8});
    place(gs, 13, {8, 11}, TeamSide::AWAY, {}, {6, 3, 1, 8});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    bool nas = false;
    const double v = bombSquareValue(gs, {8, 11}, TeamSide::HOME, nas);
    ASSERT_GT(v, 0.5) << "pozitivní kontrola: neobratný v cíli > soused";
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), true);
    EXPECT_EQ(c.pos, (Position{8, 11})) << static_cast<int>(c.pos.x) << "," << static_cast<int>(c.pos.y);
    EXPECT_EQ(c.value, v);
}

// Modifikátory hodu se v jednom volání chooseBombTarget počítají jednou na pásmo: první kandidát (7,7) je rychlý hod,
// vybraný cíl u shluku na x = 12 delší ⇒ EV vybraného = samostatný odhad (sdílená hodnota prvního pásma by ji změnila).
TEST(BombTtmMacros, P418iThrowModifiersArePerBand) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
    place(gs, 12, {7, 7}, TeamSide::AWAY, {SkillName::NoHands});
    int id = 13;
    for (int8_t y = 5; y <= 9; ++y) place(gs, id++, {12, y}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {20, 12};
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), false);
    ASSERT_GE(c.pos.x, 11) << "vybrán vzdálený shluk";
    ASSERT_NE(passTargetLegal(gs, gs.getPlayer(1), {7, 7}).band, passTargetLegal(gs, gs.getPlayer(1), c.pos).band);
    EXPECT_NEAR(c.ev, estimateBombThrow(gs, gs.getPlayer(1), c.pos).ev, 1e-12);
}

// Shoda EV (zrcadlové stavy) ⇒ první pole v pořadí x, y, stejně v PHP: dvě dvojice soupeřů souměrně kolem osy y = 7.
TEST(BombTtmMacros, P418iEqualEvTakesTheFirstSquare) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
    place(gs, 12, {8, 4}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {8, 5}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 14, {8, 9}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 15, {8, 10}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {20, 10};
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), false);
    ASSERT_GE(c.pos.x, 0);
    const Position mirror{c.pos.x, static_cast<int8_t>(14 - c.pos.y)};
    EXPECT_NEAR(estimateBombThrow(gs, gs.getPlayer(1), mirror).ev, c.ev, 1e-9) << "zrcadlo má stejnou EV";
    EXPECT_LT(c.pos.y, 7) << "ze dvou stejných první v pořadí x, y";
}

// Čítač důvodu zamítnutí — pozitivní kontrola větve „zachycení“ (v hrách 85/85 zamítnutí kvůli fumble): bombař s Pass
// (fumble se přehodí ⇒ 1/36), v cestě obratný soupeř s Catch (zachycení 5+, Catch přehodí, ř. 1761-1771) a jeho
// spoluhráči u cíle ⇒ zkusí to (P264). Zachycená bomba se vrací (řetěz) ⇒ hod se nevyplatí kvůli zachycení.
TEST(BombTtmMacros, P418iRejectionReasonCanBeTheInterception) {
    GameState gs = base();
    // No Hands: bombař bombu hozenou zpět nechytí ani nezachytí (od P418i-1n model hod zpět i chytá)
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::Pass, SkillName::NoHands});
    place(gs, 12, {10, 6}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {10, 8}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 14, {7, 7}, TeamSide::AWAY, {SkillName::Catch}, {6, 3, 4, 8});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(1), {10, 7});
    EXPECT_DOUBLE_EQ(e.pIntercept, 1.0 - (4.0 / 6.0) * (4.0 / 6.0));
    EXPECT_LT(e.evIntercept, e.evFumble);
    long cnt[8];
    takeBombEvCounters(cnt);
    EXPECT_EQ(chooseBombTarget(gs, gs.getPlayer(1), false).pos.x, -1);
    takeBombEvCounters(cnt);
    EXPECT_EQ(cnt[3], 1);
    EXPECT_EQ(cnt[6], 1) << "hlavní důvod zachycení";
}

// P418i-1m (kontrola 2, mutace CM5): Safe Throw zachycení nezruší proti Very Long Legs (pass_handler rollInterception).
TEST(BombTtmMacros, P418iSafeThrowDoesNotWorkAgainstVeryLongLegs) {
    Position t;
    GameState pass = p418iParityState(3, t), safe = p418iParityState(5, t);
    const double plain = estimateBombThrow(pass, pass.getPlayer(1), t).pIntercept;
    EXPECT_LT(estimateBombThrow(safe, safe.getPlayer(1), t).pIntercept, plain - 0.1) << "pozitivní kontrola: bez VLL ruší";
    pass.getPlayer(15).skills.add(SkillName::VeryLongLegs);
    safe.getPlayer(15).skills.add(SkillName::VeryLongLegs);
    EXPECT_DOUBLE_EQ(estimateBombThrow(safe, safe.getPlayer(1), t).pIntercept,
                     estimateBombThrow(pass, pass.getPlayer(1), t).pIntercept);
}

// P418i-1m (CM8): chytač s Diving Catch v cílovém poli chytá přesnou bombu snáz (+1, calculateCatchTarget).
TEST(BombTtmMacros, P418iDivingCatchHelpsTheAccurateCatch) {
    Position t;
    GameState gs = p418iParityState(2, t);
    const double ev = estimateBombThrow(gs, gs.getPlayer(1), t).ev;
    gs.getPlayer(14).skills.add(SkillName::DivingCatch);
    EXPECT_GT(std::abs(estimateBombThrow(gs, gs.getPlayer(1), t).ev - ev), 1e-3);
}

// P418i-1m (CM12): náš chytač s Lonerem týmový přehoz chycení použije jen na 4+ (chytač s Pass: hod dál přehodí
// zdarma, Loner tak mění jen chycení).
TEST(BombTtmMacros, P418iLonerHalvesTheTeamRerollOfTheCatch) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::Pass, SkillName::NoHands});
    place(gs, 2, {11, 7}, TeamSide::HOME, {SkillName::Pass}, {6, 3, 2, 8});
    place(gs, 12, {11, 6}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    gs.homeTeam.rerolls = 1;
    const double ev = estimateBombThrow(gs, gs.getPlayer(1), {11, 7}).ev;
    gs.getPlayer(2).skills.add(SkillName::Loner);
    EXPECT_GT(std::abs(estimateBombThrow(gs, gs.getPlayer(1), {11, 7}).ev - ev), 1e-3);
}

// P418i-1m (CM17): Pro už použité v tahu se nepočítá — odhad jako bez Pro.
TEST(BombTtmMacros, P418iProUsedThisTurnIsNotCounted) {
    Position t;
    GameState gs = p418iParityState(6, t), noPro = p418iParityState(6, t);
    noPro.getPlayer(1).skills.remove(SkillName::Pro);
    const double without = estimateBombThrow(noPro, noPro.getPlayer(1), t).ev;
    EXPECT_GT(std::abs(estimateBombThrow(gs, gs.getPlayer(1), t).ev - without), 1e-3) << "pozitivní kontrola: Pro mění";
    gs.getPlayer(1).proUsedThisTurn = true;
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), t).ev, without);
}

// P418i-1m: týmový přehoz smí jen tým na tahu — soupeř chytá i hází dál bez něj, ať má přehozů kolik chce, a náš
// přehoz mu nepomůže (bombař s Pass a No Hands přehoz sám nepotřebuje).
TEST(BombTtmMacros, P418iOpponentNeverUsesATeamReroll) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier, SkillName::Pass, SkillName::NoHands});
    place(gs, 14, {11, 7}, TeamSide::AWAY, {}, {6, 3, 2, 8}, 60);
    place(gs, 12, {11, 6}, TeamSide::AWAY, {SkillName::NoHands});
    place(gs, 13, {11, 8}, TeamSide::AWAY, {SkillName::NoHands});
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    const double ev = estimateBombThrow(gs, gs.getPlayer(1), {11, 7}).ev;
    gs.homeTeam.rerolls = 1;
    gs.awayTeam.rerolls = 3;
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), {11, 7}).ev, ev);
}

// P418i-1c (kontrola 3 N2): kandidát AI nesmí mít našeho v dosahu výbuchu, i kdyby jeho EV byla nejvyšší. Tři drazí
// soupeři bez rukou ve sloupci 11, náš levný u (11,7) ⇒ (11,7) má nejvyšší EV, ale vyhraje pole bez našeho.
TEST(BombTtmMacros, P418iAiCandidateNeverHasOurPlayerInTheBlast) {
    GameState gs = base();
    place(gs, 1, {5, 7}, TeamSide::HOME, {SkillName::Bombardier});
    place(gs, 2, {12, 8}, TeamSide::HOME, {SkillName::NoHands}, {6, 3, 3, 8}, 20);
    for (int id : {12, 13, 14}) place(gs, id, {11, static_cast<int8_t>(id - 6)}, TeamSide::AWAY, {SkillName::NoHands}, {6, 3, 3, 8}, 150);
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    const BombChoice c = chooseBombTarget(gs, gs.getPlayer(1), false);
    ASSERT_TRUE(c.pos.isOnPitch());
    EXPECT_GT(c.pos.distanceTo({12, 8}), 1) << static_cast<int>(c.pos.x) << "," << static_cast<int>(c.pos.y);
    EXPECT_GT(estimateBombThrow(gs, gs.getPlayer(1), {11, 7}).ev, c.ev + 0.05) << "pozitivní kontrola: bez brány by vyhrálo (11,7)";
}

// P418i-1c: během výkopu týmový přehoz nesmí nikdo (teamRerollAllowed, kickoffInProgress) — PHP fáze KICKOFF.
TEST(BombTtmMacros, P418iNoTeamRerollDuringTheKickoff) {
    Position t;
    GameState gs = p418iParityState(0, t);
    const double without = estimateBombThrow(gs, gs.getPlayer(1), t).ev;
    gs.homeTeam.rerolls = 1;
    const double with = estimateBombThrow(gs, gs.getPlayer(1), t).ev;
    EXPECT_GT(std::abs(with - without), 1e-3) << "pozitivní kontrola: přehoz mění";
    gs.kickoffInProgress = true;
    EXPECT_DOUBLE_EQ(estimateBombThrow(gs, gs.getPlayer(1), t).ev, without);
}

// Hodnota skutečného hodu enginem (resolveBombThrow, Monte Carlo): sražení soupeř +cena (ležící 0,3), náš −2×cena.
static double bombMcValue(const GameState& gs, int thrower, Position t, int n, uint32_t seed) {
    const TeamSide side = gs.getPlayer(thrower).teamSide;
    DiceRoller dice(seed);
    double sum = 0.0;
    for (int i = 0; i < n; ++i) {
        GameState g = gs;
        std::vector<GameEvent> ev;
        resolveBombThrow(g, thrower, t, dice, &ev);
        for (const GameEvent& x : ev) {
            if (x.type != GameEvent::Type::KNOCKED_DOWN) continue;
            const Player& p = gs.getPlayer(x.playerId);
            sum += p.teamSide == side ? -2.0 * p.cost / 50.0 : (p.state == PlayerState::STANDING ? 1.0 : 0.3) * p.cost / 50.0;
        }
    }
    return sum / n;
}

// P418i-1m (kontrola 2, stav b/29): týmový přehoz je jeden za tah — v řetězu ho spotřebuje první, kdo ho vezme.
// Bombař bez Pass (fumble přehodí týmovým), v cíli náš chytač, který bombu hodí dál; odhad proti resolveru (MC).
// Bez spotřeby přehozu v řetězu model dával −1,42 proti MC −1,71 (stav kontroly 2).
TEST(BombTtmMacros, P418iTeamRerollIsSpentOnceInTheChain) {
    GameState gs = base();
    gs.weather = Weather::SWELTERING_HEAT;
    place(gs, 6, {1, 6}, TeamSide::HOME, {SkillName::Bombardier, SkillName::NervesOfSteel}, {7, 4, 3, 9}, 70);
    place(gs, 21, {11, 4}, TeamSide::AWAY, {SkillName::NervesOfSteel}, {7, 4, 4, 9}, 50);
    place(gs, 20, {10, 3}, TeamSide::AWAY, {SkillName::ExtraArms, SkillName::VeryLongLegs, SkillName::DisturbingPresence}, {7, 2, 5, 8}, 60);
    gs.getPlayer(20).state = PlayerState::STUNNED;
    place(gs, 3, {10, 6}, TeamSide::HOME, {}, {7, 3, 4, 7}, 140);
    place(gs, 2, {13, 1}, TeamSide::HOME, {SkillName::Pro, SkillName::Loner}, {6, 3, 1, 9}, 60);
    place(gs, 8, {16, 7}, TeamSide::HOME, {SkillName::DivingCatch, SkillName::ExtraArms}, {6, 3, 4, 8}, 140);
    place(gs, 5, {8, 5}, TeamSide::HOME, {SkillName::ExtraArms}, {7, 2, 2, 9}, 110);
    place(gs, 1, {15, 1}, TeamSide::HOME, {}, {6, 3, 3, 7}, 90);
    gs.getPlayer(1).state = PlayerState::PRONE;
    place(gs, 11, {14, 13}, TeamSide::HOME, {SkillName::NoHands}, {6, 3, 5, 7}, 50);
    place(gs, 10, {19, 4}, TeamSide::HOME, {}, {6, 2, 1, 8}, 60);
    place(gs, 16, {0, 5}, TeamSide::AWAY, {SkillName::Loner, SkillName::NervesOfSteel}, {7, 4, 1, 9}, 140);
    gs.getPlayer(16).state = PlayerState::STUNNED;
    place(gs, 22, {15, 10}, TeamSide::AWAY, {SkillName::VeryLongLegs, SkillName::Loner}, {5, 3, 3, 8}, 40);
    gs.getPlayer(22).state = PlayerState::PRONE;
    place(gs, 18, {2, 3}, TeamSide::AWAY, {}, {7, 3, 3, 9}, 60);
    gs.getPlayer(18).state = PlayerState::STUNNED;
    place(gs, 17, {4, 7}, TeamSide::AWAY, {SkillName::ExtraArms, SkillName::Loner, SkillName::DisturbingPresence}, {6, 3, 3, 9}, 90);
    gs.getPlayer(17).lostTacklezones = true;
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    gs.homeTeam.rerolls = 1;
    const Position t{10, 6};
    const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(6), t);
    EXPECT_NEAR(e.ev, -1.7168896475547262, 1e-9) << "parita s PHP testP418iTeamRerollIsSpentOnceInTheChain";
    EXPECT_NEAR(e.pTurnover, 0.5067721702949638, 1e-9);
    const double mc = bombMcValue(gs, 6, t, 40000, 4181);
    EXPECT_NEAR(e.ev, mc, 0.06) << "MC " << mc;   // chyba MC ~0,014
}

// P418i-1c (kontrola 3 N1, stav 500): ping-pong mezi chytači s Catch dosáhne stropu resolveru kMaxBombHops — hod dál
// s pořadím > 8 vybuchne v ruce držitele, odhad totéž. Bez stropu model dával −1,008 proti MC −0,668.
TEST(BombTtmMacros, P418iChainEndsAtTheResolverHopCap) {
    GameState gs = base();
    gs.weather = Weather::VERY_SUNNY;
    place(gs, 3, {20, 5}, TeamSide::HOME, {SkillName::Bombardier, SkillName::SafeThrow}, {6, 3, 2, 8}, 50);
    place(gs, 17, {9, 6}, TeamSide::AWAY, {SkillName::NoHands}, {6, 3, 3, 8}, 130);
    place(gs, 19, {11, 5}, TeamSide::AWAY, {SkillName::Catch, SkillName::Loner}, {6, 2, 2, 8}, 130);
    place(gs, 16, {11, 8}, TeamSide::AWAY, {SkillName::Pro, SkillName::Loner, SkillName::NoHands}, {6, 3, 2, 8}, 100);
    for (int id : {17, 19, 16}) gs.getPlayer(id).state = PlayerState::PRONE;
    place(gs, 14, {10, 7}, TeamSide::AWAY, {SkillName::Catch, SkillName::DivingCatch, SkillName::Loner}, {6, 3, 3, 8}, 50);
    place(gs, 21, {8, 5}, TeamSide::AWAY, {SkillName::Loner}, {6, 2, 3, 8}, 50);
    place(gs, 18, {17, 5}, TeamSide::AWAY, {SkillName::VeryLongLegs, SkillName::Catch, SkillName::ExtraArms}, {6, 2, 4, 8}, 40);
    place(gs, 12, {15, 7}, TeamSide::AWAY, {SkillName::VeryLongLegs}, {6, 3, 2, 8}, 40);
    place(gs, 22, {15, 5}, TeamSide::AWAY, {SkillName::Catch, SkillName::ExtraArms}, {6, 2, 2, 8}, 130);
    place(gs, 1, {19, 6}, TeamSide::HOME, {SkillName::Pro}, {6, 2, 4, 8}, 80);
    place(gs, 10, {19, 10}, TeamSide::HOME, {}, {6, 4, 3, 8}, 60);
    place(gs, 8, {1, 12}, TeamSide::HOME, {}, {6, 3, 3, 8}, 40);
    place(gs, 7, {14, 2}, TeamSide::HOME, {}, {6, 3, 5, 8}, 50);
    gs.getPlayer(7).state = PlayerState::PRONE;
    gs.ball.isHeld = false;
    gs.ball.position = {2, 2};
    gs.homeTeam.rerolls = 1;
    gs.awayTeam.rerolls = 1;
    const Position t{15, 4};
    const BombThrowEstimate e = estimateBombThrow(gs, gs.getPlayer(3), t);
    EXPECT_NEAR(e.ev, -0.68266446573610962, 1e-9) << "parita s PHP testP418iChainEndsAtTheResolverHopCap";
    EXPECT_NEAR(e.pTurnover, 0.3512013219787557, 1e-9);
    const double mc = bombMcValue(gs, 3, t, 40000, 4182);
    EXPECT_NEAR(e.ev, mc, 0.08) << "MC " << mc;   // chyba MC ~0,012
}

// Leader (26.12.2026; kontrola leader-cpp2, G1): „nejvýš jeden týmový přehoz za kolo“ (`rerollUsedThisTurn`) platí i pro odhad
//   bomby (`rr0_`): po použitém přehozu je odhad stejný jako bez přehozu, a to jak s běžným, tak s Leader přehozem.
TEST(BombTtmMacros, RerollAlreadyUsedThisTurnIsNotCountedInTheEstimate) {
    Position t;
    auto est = [&](int rr, int leaderRr, bool used) {
        GameState gs = p418iParityState(17, t);   // běžný přehoz 1, hráč 2 s Leader, bez Leader přehozu
        gs.homeTeam.rerolls = rr;
        gs.homeTeam.leaderRerolls = leaderRr;
        gs.homeTeam.rerollUsedThisTurn = used;
        return estimateBombThrow(gs, gs.getPlayer(1), t);
    };
    const BombThrowEstimate none = est(0, 0, false), ordinary = est(1, 0, false), ordinaryUsed = est(1, 0, true);
    const BombThrowEstimate leader = est(0, 1, false), leaderUsed = est(0, 1, true);
    ASSERT_GT(std::fabs(ordinary.pTurnover - none.pTurnover), 1e-3) << "pozitivní kontrola: přehoz odhad mění";
    EXPECT_DOUBLE_EQ(ordinaryUsed.ev, none.ev);
    EXPECT_DOUBLE_EQ(ordinaryUsed.pTurnover, none.pTurnover);
    EXPECT_DOUBLE_EQ(leader.pTurnover, ordinary.pTurnover) << "Leader přehoz s Leaderem na hřišti jako běžný";
    EXPECT_DOUBLE_EQ(leaderUsed.ev, none.ev);
    EXPECT_DOUBLE_EQ(leaderUsed.pTurnover, none.pTurnover);
}
