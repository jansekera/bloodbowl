#include <optional>
#include <gtest/gtest.h>
#include "bb/rules_engine.h"
#include "bb/macro_actions.h"
#include "bb/ttm_handler.h"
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
