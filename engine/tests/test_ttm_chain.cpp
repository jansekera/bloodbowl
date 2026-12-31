#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <tuple>
#include <gtest/gtest.h>
#include "bb/ttm_chain.h"
#include "bb/action_resolver.h"
#include "bb/dice.h"
#include "bb/helpers.h"
#include "bb/one_cage.h"
#include "bb/pathfinder.h"
#include "test_support.h"

using namespace bb;
using bb::test::placePlayer;

// ⭐ P418b1 (uživatel 24.12.2026: „3 pro celotah ano“; řetěz E = sběrač zvedne míč → předávka hráči s Right Stuff vedle
//   velkého s Throw Team-Mate → hod → přistání → hozený doběhne do zóny). Odhad šance celého řetězu (bestTtmChain) se
//   tu porovnává s Monte Carlem přes SKUTEČNÝ resolver (executeAction: chůze po polích, zvednutí, předávka, hod
//   spoluhráčem s hodem velkého hráče, Always Hungry, rozptyly, přistání, doběh) — ne s vlastním vzorcem.
//   Pravidla: rules_bb2016.txt ř. 1676-1692 (předávka), 8599-8622 (TTM: jen rychlá/krátká, vždy 3 rozptyly, obsazené
//   pole ⇒ vleže), 8417-8431 (Right Stuff: přistání AG −1 za zónu; „may take an Action later this turn if he has not
//   already done so“), 7782-7796 (Always Hungry), 8388-8405 (Really Stupid), 929-931 + 8287-8290 (týmový přehoz, Loner).

namespace {

void addSkills(GameState& gs, int id, std::initializer_list<SkillName> skills) {
    for (SkillName s : skills) gs.getPlayer(id).skills.add(s);
}

// Poslední tah domácích (útočí na x = 25). Troll (1) na (12,7) s RS goblinem (2) vedle na (11,7); goblin sběrač (3)
// na (4,7), míč na (5,7): 1 pole k míči, 5 polí k (10,7) vedle RS — bez hodu, bez GFI. Soupeři daleko.
GameState looseBallBoard(int rerolls = 1) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.half = 1;
    gs.homeTeam.turnNumber = 8;
    gs.awayTeam.turnNumber = 8;
    gs.homeTeam.rerolls = rerolls;
    placePlayer(gs, 1, {12, 7}, TeamSide::HOME, 4, 5, 1, 9);
    addSkills(gs, 1, {SkillName::ThrowTeamMate, SkillName::ReallyStupid, SkillName::AlwaysHungry, SkillName::Loner,
                      SkillName::Regeneration});
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME, 6, 2, 3, 7);
    addSkills(gs, 2, {SkillName::RightStuff, SkillName::Stunty, SkillName::Dodge});
    placePlayer(gs, 3, {4, 7}, TeamSide::HOME, 6, 2, 3, 7);
    addSkills(gs, 3, {SkillName::Stunty});
    placePlayer(gs, 12, {20, 1}, TeamSide::AWAY);
    placePlayer(gs, 13, {20, 13}, TeamSide::AWAY);
    gs.ball = BallState::onGround({5, 7});
    return gs;
}

// Totéž, ale kolem pásma dopadu soupeři (zóny na přistání, obsazená pole dopadu, úhyby v doběhu).
GameState crowdedLandingBoard(int rerolls = 1) {
    GameState gs = looseBallBoard(rerolls);
    placePlayer(gs, 14, {17, 5}, TeamSide::AWAY);
    placePlayer(gs, 15, {17, 9}, TeamSide::AWAY);
    placePlayer(gs, 16, {21, 7}, TeamSide::AWAY);
    return gs;
}

// Míč drží goblin (3) na (7,9), soupeř (14) vedle na (8,10) ⇒ k RS jde přes úhyb; bez přehozu na začátku.
GameState heldBallBoard(int rerolls = 1) {
    GameState gs = looseBallBoard(rerolls);
    gs.getPlayer(3).position = {7, 9};
    placePlayer(gs, 14, {8, 10}, TeamSide::AWAY);
    gs.ball = BallState::carried({7, 9}, 3);
    return gs;
}

// Míč drží sám RS (2), stojí vedle trolla a nejednal ⇒ řetěz začíná hodem.
GameState rsCarrierBoard(int rerolls = 1) {
    GameState gs = looseBallBoard(rerolls);
    gs.ball = BallState::carried({11, 7}, 2);
    return gs;
}

// U zóny (N1/N2 kontroly 25.12.): troll (1) na (19,7), RS goblin (2) vedle na (18,7) — 7 polí od zóny, takže doběh
// jde i z pole původu (propadlá aktivace, fumble). Sběrač (3) na (13,7), míč na (14,7). `trollSkills` = vedle TTM.
GameState nearBoard(int rerolls, std::initializer_list<SkillName> trollSkills) {
    GameState gs = looseBallBoard(rerolls);
    gs.getPlayer(1).position = {19, 7};
    gs.getPlayer(1).skills = SkillSet{};
    addSkills(gs, 1, {SkillName::ThrowTeamMate});
    addSkills(gs, 1, trollSkills);
    gs.getPlayer(2).position = {18, 7};
    gs.getPlayer(3).position = {13, 7};
    gs.ball = BallState::onGround({14, 7});
    return gs;
}

// Druhá kontrola 25.12. (F2/F3): vrhač ST5 AG2 MA5 na (tx,ty) jen s TTM, RS AG3 MA6 Stunty na (tx−1,ty+1), sběrač
// (3) na (tx−5,ty+3), míč na (tx−4,ty+3), soupeři daleko. `rsCarries` = míč drží RS (řetěz začíná hodem).
GameState ogreBoard(int rerolls, int tx, int ty, bool rsCarries) {
    GameState gs = looseBallBoard(rerolls);
    placePlayer(gs, 1, {static_cast<int8_t>(tx), static_cast<int8_t>(ty)}, TeamSide::HOME, 5, 5, 2, 9);
    gs.getPlayer(1).skills = SkillSet{};
    addSkills(gs, 1, {SkillName::ThrowTeamMate});
    const Position rs{static_cast<int8_t>(tx - 1), static_cast<int8_t>(ty + 1)};
    placePlayer(gs, 2, rs, TeamSide::HOME, 6, 2, 3, 7);
    gs.getPlayer(2).skills = SkillSet{};
    addSkills(gs, 2, {SkillName::RightStuff, SkillName::Stunty});
    placePlayer(gs, 3, {static_cast<int8_t>(tx - 5), static_cast<int8_t>(ty + 3)}, TeamSide::HOME);
    gs.getPlayer(3).skills = SkillSet{};
    gs.ball = rsCarries ? BallState::carried(rs, 2) : BallState::onGround({static_cast<int8_t>(tx - 4), static_cast<int8_t>(ty + 3)});
    return gs;
}

int budgetOf(const Player& p) { return movementAfterStandUp(p) + maxGfiSquares(p); }

// Chůze po polích přes executeAction (pole = jedna akce MOVE), cestou z `nextStepToward` (týž hledač jako chůze hry).
// Krok se v rámci jednoho Monte Carla pamatuje podle (hráč, pole, cíl, rozpočet): do téhož bodu přehrání vede jen
// úspěch všech dosavadních hodů, takže deska je pokaždé stejná (hledání je deterministické) — jen rychlost.
using StepCache = std::map<std::tuple<int, int, int, int, int, int>, Position>;
bool walkTo(GameState& s, int id, Position target, DiceRollerBase& dice, int& budget, StepCache& cache) {
    while (s.getPlayer(id).position != target) {
        if (budget <= 0) return false;
        const Position at = s.getPlayer(id).position;
        const auto key = std::make_tuple(id, int(at.x), int(at.y), int(target.x), int(target.y), budget);
        auto it = cache.find(key);
        if (it == cache.end()) {
            Position step{-1, -1};
            if (!nextStepToward(s, s.getPlayer(id), target, budget, Position{-1, -1}, step)) step = {-1, -1};
            it = cache.emplace(key, step).first;
        }
        const Position step = it->second;
        if (step.x < 0) return false;
        const ActionResult r = executeAction(s, Action{ActionType::MOVE, id, -1, step}, dice, nullptr);
        --budget;
        const Player& p = s.getPlayer(id);
        if (r.turnover || s.phase != GamePhase::PLAY || p.state != PlayerState::STANDING || p.position != step) return false;
    }
    return true;
}

// Jedno přehrání řetězu skutečným resolverem; true = TD domácích.
bool playChain(GameState s, const TtmChainPlan& plan, DiceRollerBase& dice, StepCache& cache) {
    // turnover v 8. kole by ukončil poločas (rozestavení druhého poločasu — pomalé a pro řetěz bez významu)
    s.homeTeam.turnNumber = s.awayTeam.turnNumber = 3;
    const int score0 = s.homeTeam.score;
    auto scored = [&]() { return s.homeTeam.score > score0; };
    if (plan.picker != plan.rs) {
        Player& p = s.getPlayer(plan.picker);
        int budget = budgetOf(p);   // pohyb + GFI na celý tah, chůze k míči ho ubírá
        if (!s.ball.isHeld) {
            if (!walkTo(s, plan.picker, s.ball.position, dice, budget, cache)) return false;
            if (!s.ball.isHeld || s.ball.carrierId != plan.picker) return false;
        }
        if (!walkTo(s, plan.picker, plan.via, dice, budget, cache)) return false;
        const ActionResult h = executeAction(s, Action{ActionType::HAND_OFF, plan.picker, plan.rs, {}}, dice, nullptr);
        if (h.turnover || !s.ball.isHeld || s.ball.carrierId != plan.rs) return false;
    } else if (plan.rsActed) {   // RS zvedne / nese míč a dojde vedle vrhače sám
        int budget = budgetOf(s.getPlayer(plan.rs));
        if (!s.ball.isHeld && !walkTo(s, plan.rs, s.ball.position, dice, budget, cache)) return false;
        if (!s.ball.isHeld || s.ball.carrierId != plan.rs) return false;
        if (!walkTo(s, plan.rs, plan.via, dice, budget, cache)) return false;
    }
    const ActionResult t = executeAction(s, Action{ActionType::THROW_TEAM_MATE, plan.thrower, plan.rs, plan.aim}, dice,
                                         nullptr);
    if (scored()) return true;
    const Player& r = s.getPlayer(plan.rs);
    if (t.turnover || s.phase != GamePhase::PLAY || !r.isOnPitch() || r.state != PlayerState::STANDING ||
        !s.ball.isHeld || s.ball.carrierId != plan.rs)
        return false;
    // RS stojí s míčem — po dopadu, nebo na svém poli, když hod neproběhl (propadlá aktivace vrhače; fumble ⇒
    // přistání na poli původu). Doběhnout smí, jen když ještě nejednal (ř. 8429-8430).
    if (plan.rsActed) return false;
    // doběh na pole zóny s nejmenším rizikem cesty (podle pole dopadu pamatované — deska je pro týž dopad stejná)
    const auto ezKey = std::make_tuple(-plan.rs, int(r.position.x), int(r.position.y), 0, 0, 0);
    auto it = cache.find(ezKey);
    if (it == cache.end()) {
        Position pick{-1, -1};
        double bestFail = 2.0;
        for (int y = 0; y < 15; ++y) {
            const Position sq{25, static_cast<int8_t>(y)};
            if (s.getPlayerAtPosition(sq)) continue;
            const double f = pathFailProb(s, r, sq, budgetOf(r), Position{-1, -1});
            if (f >= 0.0 && f < bestFail) { bestFail = f; pick = sq; }
        }
        it = cache.emplace(ezKey, pick).first;
    }
    const Position best = it->second;
    if (best.x < 0) return false;
    int budget = budgetOf(r);
    walkTo(s, plan.rs, best, dice, budget, cache);
    return scored();
}

double monteCarlo(const GameState& s, const TtmChainPlan& plan, int n, uint32_t seed) {
    int td = 0;
    StepCache cache;
    for (int i = 0; i < n; ++i) {
        DiceRoller dice(seed + static_cast<uint32_t>(i));
        td += playChain(s, plan, dice, cache);
    }
    return static_cast<double>(td) / n;
}

const int kTrials = std::getenv("P418B1_N") ? std::atoi(std::getenv("P418B1_N")) : 4000;

void expectMatchesMonteCarlo(const GameState& s, const char* name, uint32_t seed) {
    const TtmChainPlan plan = bestTtmChain(s);
    ASSERT_GT(plan.p, 0.0) << name << ": řetěz nenalezen";
    const double mc = monteCarlo(s, plan, kTrials, seed);
    EXPECT_NEAR(plan.p, mc, 0.03) << name << ": odhad " << plan.p << ", Monte Carlo " << mc << " (sběrač " << plan.picker
                                  << ", via " << int(plan.via.x) << "," << int(plan.via.y) << ", cíl " << int(plan.aim.x)
                                  << "," << int(plan.aim.y) << ")";
    std::printf("[ P418b1 ] %-22s odhad %.4f  MC %.4f  (cíl %d,%d; via %d,%d; cesta %.2f z %.2f cesta %.2f ch %.2f RS %.2f AH %.2f f %.2f "
                "rozptyl %.2f př %.2f doběh %.2f)\n",
                name, plan.p, mc, plan.aim.x, plan.aim.y, plan.via.x, plan.via.y, plan.part[kTcPathToBall], plan.part[kTcPickup], plan.part[kTcPathToVia],
                plan.part[kTcCatch], plan.part[kTcActivation], plan.part[kTcHungry], plan.part[kTcFumble],
                plan.part[kTcScatter], plan.part[kTcLanding], plan.part[kTcRun]);
}

}  // namespace

// (T1) Odhad = Monte Carlo přes skutečný resolver na pěti pozicích (±0,03; 4000 přehrání ⇒ směrodatná chyba ≤ 0,008).
TEST(TtmChain, P418b1EstimateMatchesMonteCarloThroughTheResolver) {
    expectMatchesMonteCarlo(looseBallBoard(1), "volný míč, přehoz", 41800);
    expectMatchesMonteCarlo(looseBallBoard(0), "volný míč, bez přehozu", 41900);
    expectMatchesMonteCarlo(crowdedLandingBoard(1), "soupeři u dopadu", 42000);
    expectMatchesMonteCarlo(heldBallBoard(1), "nosič přes úhyb", 42100);
    expectMatchesMonteCarlo(rsCarrierBoard(0), "RS nese míč sám", 42200);
    GameState gfi = looseBallBoard(1);
    gfi.getPlayer(3).position = {2, 6};   // 3 pole k míči + 5 k RS = 8 ⇒ 2× GFI (týmový přehoz i na cestě)
    expectMatchesMonteCarlo(gfi, "sběrač přes 2 GFI", 42300);
}

// (T1b, kontrola 25.12.) Totéž u zóny — větve, které T1 daleko od zóny nevidí: doběh z pole původu (N1: propadlá
// aktivace vrhače, fumble, vykroucení u Always Hungry), zóny soupeřů u dopadu, Swoop (+1 na přistání, jiný rozptyl),
// Loner (přehoz 4+) a dopad rovnou do zóny u RS, který už jednal. 8000 přehrání (směrodatná chyba ≤ 0,0056 ⇒ ±0,025).
//   Mutace odhadu ověřené 25.12. (kopie ttm_chain.cpp s jednou vadou, zkompilovaná proti testu) — každá test shodí:
//   bez větví z pole původu, zóny při přistání ignorovat, Loner ×0,5 vypnout, Swoop +1 vypnout, dopad v zóně ≠ TD.
TEST(TtmChain, P418b1EstimateMatchesMonteCarloNearTheEndZone) {
    const int n = std::max(kTrials, 8000);
    auto check = [&](const GameState& s, const char* name, uint32_t seed) {
        const TtmChainPlan plan = bestTtmChain(s);
        ASSERT_GT(plan.p, 0.0) << name << ": řetěz nenalezen";
        const double mc = monteCarlo(s, plan, n, seed);
        EXPECT_NEAR(plan.p, mc, 0.025) << name << ": odhad " << plan.p << ", Monte Carlo " << mc << " (cíl "
                                       << int(plan.aim.x) << "," << int(plan.aim.y) << ")";
        std::printf("[ P418b1 ] %-26s odhad %.4f  MC %.4f  (cíl %d,%d; via %d,%d; RS jednal %d; z pole původu %.4f; "
                    "př %.2f)\n", name, plan.p, mc, plan.aim.x, plan.aim.y, plan.via.x, plan.via.y, int(plan.rsActed),
                    plan.part[kTcFromOrigin], plan.part[kTcLanding]);
    };
    check(nearBoard(1, {SkillName::ReallyStupid, SkillName::AlwaysHungry, SkillName::Loner}), "Really Stupid + AH, přehoz", 44000);
    check(nearBoard(0, {SkillName::BoneHead}), "Bone-head, bez přehozu", 44100);
    check(nearBoard(1, {SkillName::AlwaysHungry}), "Always Hungry, přehoz", 44200);
    {   // soupeři těsně u pásma dopadu: přistání −1 / −2
        GameState g = nearBoard(1, {});
        int id = 14;
        for (const Position q : {Position{22, 5}, Position{22, 9}, Position{24, 7}, Position{21, 7}, Position{24, 3},
                                 Position{24, 11}})
            placePlayer(g, id++, q, TeamSide::AWAY);
        check(g, "soupeři těsně u dopadu", 44300);
    }
    {
        GameState g = nearBoard(1, {});
        addSkills(g, 2, {SkillName::Swoop});
        check(g, "Swoop", 44400);
    }
    {   // Loner u vrhače, RS i sběrače; přehoz jen jeden
        GameState g = nearBoard(1, {SkillName::Loner});
        addSkills(g, 2, {SkillName::Loner});
        addSkills(g, 3, {SkillName::Loner});
        check(g, "Loner všichni", 44500);
    }
    {   // RS nese míč a už se pohnul (jednal) vedle trolla 3 pole od zóny ⇒ TD jen dopadem přímo do zóny
        GameState g = nearBoard(1, {});
        g.getPlayer(1).position = {22, 7};
        g.getPlayer(2).position = {21, 7};
        g.getPlayer(2).hasMoved = true;
        g.getPlayer(2).movementRemaining = 0;
        g.ball = BallState::carried({21, 7}, 2);
        const TtmChainPlan plan = bestTtmChain(g);
        ASSERT_TRUE(plan.rsActed);
        check(g, "dopad přímo v zóně", 44600);
    }
}

// (T1c, druhá kontrola 25.12., F2/F3) Pozice, na kterých se jednotlivé kroky větví bez letu liší o víc než šum — každá
// zabije jednu mutaci, kterou T1b nechal žít (ověřeno zkompilovanou mutovanou kopií; čísla přeměřena 25.12. po třetí
// kontrole, N5 — odhad nemutovaný → mutovaný):
//   AH bez přehozu u zóny, RS AG4 nese míč — bez větve vykroucení u AH: 0,638 → 0,546;
//   Bone-head daleko od zóny (doběh z pole původu nejde), RS nese míč — Bone-head vypnout: 0,462 → 0,555;
//   RS zvedne míč sám u zóny a má zbytek pohybu — doběh z pole původu i u RS, který jednal: 0,049 → 0,152;
//   AH + Bone-head, dvě zóny na vrhači, přehoz — neúspěch nespotřebuje přehoz: 0,634 → 0,700;
//   zóny soupeře na poli původu (RS nese míč) — přistání na poli původu bez zón: 0,271 → 0,382;
//   vrhač s Pass a třemi zónami, přehoz — přistání na poli původu bez týmového přehozu (po fumble přehozeném Pass
//     zůstává týmový přehoz na přistání): 0,732 → 0,601;
//   AH bez přehozu, RS AG5 nese míč (20 000 přehrání, ±0,012) — AH: druhá jednička nesní (vykroutí se vždy): 0,799 → 0,822.
TEST(TtmChain, P418b1EstimateMatchesMonteCarloOnTheNoFlightBranches) {
    auto check = [&](const GameState& s, const char* name, uint32_t seed, int trials = 8000, double tol = 0.025) {
        const int n = std::max(kTrials, trials);
        const TtmChainPlan plan = bestTtmChain(s);
        ASSERT_GT(plan.p, 0.0) << name << ": řetěz nenalezen";
        const double mc = monteCarlo(s, plan, n, seed);
        EXPECT_NEAR(plan.p, mc, tol) << name << ": odhad " << plan.p << ", Monte Carlo " << mc;
        std::printf("[ P418b1 ] %-26s odhad %.4f  MC %.4f  (cíl %d,%d; via %d,%d; RS jednal %d; z pole původu %.4f)\n",
                    name, plan.p, mc, plan.aim.x, plan.aim.y, plan.via.x, plan.via.y, int(plan.rsActed),
                    plan.part[kTcFromOrigin]);
    };
    {
        GameState g = ogreBoard(0, 22, 6, true);
        addSkills(g, 1, {SkillName::AlwaysHungry});
        g.getPlayer(2).stats.agility = 4;
        check(g, "AH, bez přehozu, RS AG4", 45000);
    }
    {
        GameState g = ogreBoard(1, 13, 6, true);
        addSkills(g, 1, {SkillName::BoneHead});
        check(g, "Bone-head daleko", 45100);
    }
    {
        GameState g = ogreBoard(0, 21, 7, false);
        g.getPlayer(3).position = {5, 1};
        g.ball = BallState::onGround({19, 9});
        const TtmChainPlan plan = bestTtmChain(g);
        ASSERT_TRUE(plan.rsActed) << "RS má míč zvednout sám";
        check(g, "RS zvedne sám u zóny", 45200);
    }
    {
        GameState g = ogreBoard(1, 22, 6, true);
        addSkills(g, 1, {SkillName::AlwaysHungry, SkillName::BoneHead});
        placePlayer(g, 14, {23, 5}, TeamSide::AWAY);
        placePlayer(g, 15, {23, 7}, TeamSide::AWAY);
        check(g, "AH + Bone-head, 2 zóny", 45300);
    }
    {
        GameState g = ogreBoard(0, 22, 6, true);
        placePlayer(g, 14, {21, 6}, TeamSide::AWAY);
        placePlayer(g, 15, {22, 7}, TeamSide::AWAY);
        check(g, "zóny na poli původu", 45400);
    }
    {
        GameState g = ogreBoard(1, 22, 6, true);
        addSkills(g, 1, {SkillName::Pass});
        placePlayer(g, 14, {23, 5}, TeamSide::AWAY);
        placePlayer(g, 15, {23, 6}, TeamSide::AWAY);
        placePlayer(g, 16, {23, 7}, TeamSide::AWAY);
        check(g, "Pass, 3 zóny na vrhači", 45500);
    }
    {
        GameState g = ogreBoard(0, 22, 6, true);
        addSkills(g, 1, {SkillName::AlwaysHungry});
        g.getPlayer(2).stats.agility = 5;
        check(g, "AH, bez přehozu, RS AG5", 45600, 20000, 0.012);
    }
}

// (T1d, třetí kontrola 25.12., N2) Kroky před hodem a vstupy výčtu, které T1–T1c nerozlišily — každá pozice zabije
// jednu mutaci kontroly (ověřeno zkompilovanou mutovanou kopií; odhad nemutovaný → mutovaný, MC v závorce):
//   Catch u RS bez přehozu (předávka) — Catch ignorovat: 0,288 → 0,216 (0,295);
//   Sure Hands sběrače AG2 bez přehozu — Sure Hands ignorovat: 0,243 → 0,162 (0,247);
//   sběrač (3) dojde k míči s GFI a k RS mu zbývá jen jedno pole — GFI cestou k míči neodečíst: nedovolený plán se
//     sběračem (3) 0,324 (MC 0) místo RS, který zvedne sám, 0,098 (0,102);
//   zakořeněný vrhač s Take Root (hod na aktivaci už nehází) — Take Root házet dál: 0,555 → 0,462 (0,554);
//   Wild Animal (TTM 4+, ř. 8662-8669) — 2+: 0,277 → 0,462 (0,278);
//   vrhač daleko, cíle jen s GFI hozeného — dosah cílů bez GFI: 0,026 → žádný řetěz.
TEST(TtmChain, P418b1EstimateMatchesMonteCarloBeforeTheThrow) {
    auto check = [&](const GameState& s, const char* name, uint32_t seed) {
        const int n = std::max(kTrials, 8000);
        const TtmChainPlan plan = bestTtmChain(s);
        ASSERT_GT(plan.p, 0.0) << name << ": řetěz nenalezen";
        const double mc = monteCarlo(s, plan, n, seed);
        EXPECT_NEAR(plan.p, mc, 0.025) << name << ": odhad " << plan.p << ", Monte Carlo " << mc;
        std::printf("[ P418b1 ] %-26s odhad %.4f  MC %.4f  (sběrač %d, cíl %d,%d; via %d,%d; RS jednal %d)\n", name,
                    plan.p, mc, plan.picker, plan.aim.x, plan.aim.y, plan.via.x, plan.via.y, int(plan.rsActed));
    };
    {
        GameState g = ogreBoard(0, 22, 6, false);
        addSkills(g, 2, {SkillName::Catch});
        check(g, "Catch u RS, bez přehozu", 46000);
    }
    {
        GameState g = ogreBoard(0, 22, 6, false);
        addSkills(g, 3, {SkillName::SureHands});
        g.getPlayer(3).stats.agility = 2;
        check(g, "Sure Hands AG2, bez přehozu", 46100);
    }
    {   // sběrač (11,8) → míč (18,8) = 7 polí (1 GFI), k nejbližšímu poli vedle RS (20,8) další 2 > zbylé 1
        GameState g = ogreBoard(1, 22, 6, false);
        g.getPlayer(3).position = {11, 8};
        g.ball = BallState::onGround({18, 8});
        check(g, "sběrač s GFI k míči", 46200);
    }
    {
        GameState g = ogreBoard(1, 13, 6, true);
        addSkills(g, 1, {SkillName::TakeRoot});
        g.getPlayer(1).rooted = true;
        check(g, "zakořeněný Take Root", 46300);
    }
    {
        GameState g = ogreBoard(1, 13, 6, true);
        addSkills(g, 1, {SkillName::WildAnimal});
        check(g, "Wild Animal", 46400);
    }
    {
        GameState g = ogreBoard(1, 8, 6, true);
        check(g, "cíle jen s GFI hozeného", 46500);
    }
}

// (T1e, třetí kontrola 25.12., mutace exact_top1) Výběr: nejlepší řetěz = maximum přesné šance přes všechny kombinace
// (sběrač, via, cíl, rsActed) — hrubou silou přes `ttmChainChance`. Hledání přesně přepočítá jen 3 nejlepší podle
// přibližného suffixu (vědomé zjednodušení); na těchto pozicích to stačí, přepočet jen nejlepšího ne (Swoop u zóny:
// vrhač na x 25: 0,576 → 0,477).
TEST(TtmChain, P418b1BestChainIsTheMaximumOverAllCombinations) {
    for (int tx : {25, 19}) {
        GameState g = ogreBoard(1, tx, 6, false);
        addSkills(g, 2, {SkillName::Swoop});
        const TtmChainPlan best = bestTtmChain(g);
        ASSERT_GT(best.p, 0.0) << tx;
        double brute = 0.0;
        TtmChainPlan arg;
        const Player& t = g.getPlayer(1);
        const Player& rs = g.getPlayer(2);
        for (int picker : {2, 3}) {   // RS zvedne sám (pak jednal) / sběrač (3) předá RS
            const Position around = (picker == 2) ? t.position : rs.position;
            for (const Position& v : around.getAdjacent()) {
                if (!v.isOnPitch()) continue;
                for (int x = 0; x < Position::PITCH_WIDTH; ++x)
                    for (int y = 0; y < Position::PITCH_HEIGHT; ++y) {
                        const Position a{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                        if (!ttmTargetLegal(t, a)) continue;
                        TtmChainPlan q;
                        q.picker = picker; q.rs = 2; q.thrower = 1; q.via = v; q.aim = a; q.rsActed = picker == 2;
                        const double p = ttmChainChance(g, q);
                        if (p > brute) { brute = p; arg = q; }
                    }
            }
        }
        EXPECT_NEAR(best.p, brute, 1e-9) << "vrhač x " << tx << ": hledání " << best.p << " (sběrač " << best.picker
                                         << ", via " << int(best.via.x) << "," << int(best.via.y) << ", cíl "
                                         << int(best.aim.x) << "," << int(best.aim.y) << ") × hrubá síla " << brute
                                         << " (sběrač " << arg.picker << ", via " << int(arg.via.x) << ","
                                         << int(arg.via.y) << ", cíl " << int(arg.aim.x) << "," << int(arg.aim.y) << ")";
        std::printf("[ P418b1 ] vrhač x %d: hledání %.4f, hrubá síla %.4f\n", tx, best.p, brute);
    }
}

// (T3b, třetí kontrola 25.12., N2) Sběrač s vlastním hodem na aktivaci (Bone-head …) se nebere — jeho hod model
// nepočítá (konzervativně jako RS v F1). RS na míč nedosáhne (7 polí, pak k vrhači dalších 6), jediný sběrač je (3).
// Pozitivní kontrola: tentýž sběrač bez Bone-head řetěz má.
TEST(TtmChain, P418b1PickerWithAnActivationRollIsNotUsed) {
    GameState g = ogreBoard(1, 22, 6, false);
    g.getPlayer(3).position = {13, 9};
    g.ball = BallState::onGround({14, 9});
    const TtmChainPlan ok = bestTtmChain(g);
    ASSERT_GT(ok.p, 0.0);
    ASSERT_EQ(ok.picker, 3);
    for (SkillName bigGuy : {SkillName::BoneHead, SkillName::ReallyStupid, SkillName::WildAnimal, SkillName::TakeRoot,
                             SkillName::Bloodlust}) {
        GameState b = g;
        b.getPlayer(3).skills.add(bigGuy);
        EXPECT_EQ(bestTtmChain(b).p, 0.0) << "sběrač s hodem na aktivaci " << static_cast<int>(bigGuy);
    }
    // nosič drženého míče, který by předával RS: totéž (pozitivní kontrola bez Bone-head)
    const GameState held = heldBallBoard();
    const TtmChainPlan h = bestTtmChain(held);
    ASSERT_GT(h.p, 0.0);
    ASSERT_EQ(h.picker, 3);
    GameState hb = held;
    hb.getPlayer(3).skills.add(SkillName::BoneHead);
    const TtmChainPlan hbPlan = bestTtmChain(hb);
    EXPECT_NE(hbPlan.picker, 3) << "nosič s Bone-head jako sběrač, šance " << hbPlan.p;
    TtmChainPlan q = h;
    EXPECT_EQ(ttmChainChance(hb, q), 0.0);
}

// (T5b, mutace held_alt_no_handoff) Srovnání u drženého míče zahrnuje předávku: nosič (3) 13 polí od zóny sám nedojde,
// dojde bez hodu k příjemci (4), ten chytá 3+ s týmovým přehozem a doběhne 6 polí bez hodu ⇒ 1 − (1/3)² = 8/9.
TEST(TtmChain, P418b1HeldBallAlternativeCountsTheHandOff) {
    GameState g = looseBallBoard(1);
    g.getPlayer(3).position = {12, 9};
    g.ball = BallState::carried({12, 9}, 3);
    placePlayer(g, 4, {19, 9}, TeamSide::HOME, 6, 3, 3, 8);
    EXPECT_NEAR(heldBallChance(g), 8.0 / 9.0, 1e-9);
    g.getTeamState(TeamSide::HOME).handOffUsedThisTurn = true;
    EXPECT_EQ(heldBallChance(g), 0.0) << "předávka už byla, nosič sám nedojde";
    // (čtvrtá kontrola, mutace held_catch_ignored) bez týmového přehozu: příjemce bez Catch 2/3, s Catch 1 − (1/3)² = 8/9
    GameState c = looseBallBoard(0);
    c.getPlayer(3).position = {12, 9};
    c.ball = BallState::carried({12, 9}, 3);
    placePlayer(c, 4, {19, 9}, TeamSide::HOME, 6, 3, 3, 8);
    EXPECT_NEAR(heldBallChance(c), 2.0 / 3.0, 1e-9);
    addSkills(c, 4, {SkillName::Catch});
    EXPECT_NEAR(heldBallChance(c), 8.0 / 9.0, 1e-9);
}

// (čtvrtá kontrola, mutace pickrun_activation_ignored) „Zvednout a doběhnout“ (srovnání u volného míče) nebere sběrače
// s hodem na aktivaci (jako sběrač řetězu). Míč u zóny, jediný hráč v dosahu (3) zvedne a doběhne; s Bone-head 0.
TEST(TtmChain, P418b1PickupAndRunSkipsAPickerWithAnActivationRoll) {
    GameState g = looseBallBoard(1);
    g.getPlayer(3).position = {20, 9};
    g.ball = BallState::onGround({21, 9});
    const double p = pickupAndRunChance(g);
    ASSERT_GT(p, 0.0);
    g.getPlayer(3).skills.add(SkillName::BoneHead);
    EXPECT_EQ(pickupAndRunChance(g), 0.0);
}

// (čtvrtá kontrola, mutace counter_gt_to_ge) [2] „řetěz lepší“ jen při ostře větší šanci; rovnost se nepočítá.
TEST(TtmChain, P418b1DryRunCounterNeedsAStrictlyBetterChain) {
    TtmChainPlan plan;
    plan.pairs = 1;
    plan.p = 0.5;
    long c[kP418bCounters];
    takeP418b(c);
    noteP418bDryRun(plan, false, 0.5);
    takeP418b(c);
    EXPECT_EQ(c[1], 1);
    EXPECT_EQ(c[2], 0);
    noteP418bDryRun(plan, false, 0.4999);
    takeP418b(c);
    EXPECT_EQ(c[2], 1) << "pozitivní kontrola";
}

// (T3d, čtvrtá kontrola 25.12.) Bone-head sběrač (3) blíž k míči, dovolený sběrač (4) dál a s úhybem (soupeř vedle).
// Nedovolení kandidáti nesmí obsadit místa přesného přepočtu: plán je dovolený sběrač s p > 0 a odpovídá MC.
// Dřív (ochrana jen ve výčtu, bez filtru před přepočtem) stačilo vynechat ochranu ve výčtu a p kleslo 0,230 → 0.
TEST(TtmChain, P418b1IllegalCandidatesDoNotCrowdOutALegalPicker) {
    GameState g = looseBallBoard(1);
    placePlayer(g, 1, {16, 7}, TeamSide::HOME, 5, 5, 2, 9);
    g.getPlayer(1).skills = SkillSet{};
    addSkills(g, 1, {SkillName::ThrowTeamMate});
    placePlayer(g, 2, {15, 7}, TeamSide::HOME, 6, 2, 3, 7);
    g.getPlayer(2).skills = SkillSet{};
    addSkills(g, 2, {SkillName::RightStuff, SkillName::Stunty});
    placePlayer(g, 3, {10, 7}, TeamSide::HOME, 6, 3, 3, 8);
    g.getPlayer(3).skills = SkillSet{};
    addSkills(g, 3, {SkillName::BoneHead});
    placePlayer(g, 4, {6, 7}, TeamSide::HOME, 6, 3, 3, 8);
    g.getPlayer(12).position = {5, 7};
    g.getPlayer(13).position = {2, 13};
    g.ball = BallState::onGround({9, 7});
    const TtmChainPlan plan = bestTtmChain(g);
    ASSERT_GT(plan.p, 0.0);
    EXPECT_EQ(plan.picker, 4);
    const double mc = monteCarlo(g, plan, std::max(kTrials, 8000), 48000);
    EXPECT_NEAR(plan.p, mc, 0.025) << "odhad " << plan.p << ", Monte Carlo " << mc;
    std::printf("[ P418b1 ] Bone-head sběrač blíž: plán sběrač %d, odhad %.4f  MC %.4f\n", plan.picker, plan.p, mc);
}

// (T3e, pátá kontrola 25.12., V14) Míč drží vrhač (4), druhý vrhač (6) stojí vedle RS (5). Výčet z nosiče vytvoří
// i kandidáty „nosič = vrhač“ (nedovolené: vrhač by předal a pak házel); ty nesmí projít ani obsadit místa přesného
// přepočtu. Plán: nosič předá RS, hází vrhač (6); odhad ≈ MC (kontrola: 0,5756).
TEST(TtmChain, P418b1CarrierWhoIsAThrowerIsNotAlsoTheThrower) {
    GameState g;
    g.phase = GamePhase::PLAY;
    g.activeTeam = TeamSide::HOME;
    g.half = 2;
    g.homeTeam.turnNumber = 8;
    g.awayTeam.turnNumber = 8;
    g.homeTeam.rerolls = 1;
    placePlayer(g, 4, {22, 7}, TeamSide::HOME, 5, 5, 3, 9);
    addSkills(g, 4, {SkillName::ThrowTeamMate});
    placePlayer(g, 5, {21, 7}, TeamSide::HOME, 6, 2, 3, 7);
    addSkills(g, 5, {SkillName::RightStuff, SkillName::Stunty});
    placePlayer(g, 6, {20, 8}, TeamSide::HOME, 5, 5, 3, 9);
    addSkills(g, 6, {SkillName::ThrowTeamMate});
    placePlayer(g, 12, {10, 3}, TeamSide::AWAY);
    g.ball = BallState::carried({22, 7}, 4);
    const TtmChainPlan plan = bestTtmChain(g);
    ASSERT_GT(plan.p, 0.0);
    EXPECT_EQ(plan.picker, 4);
    EXPECT_EQ(plan.thrower, 6) << "nosič míče nesmí být i vrhačem";
    TtmChainPlan self = plan;
    self.thrower = 4;
    EXPECT_EQ(ttmChainChance(g, self), 0.0) << "nosič = vrhač je nedovolená kombinace";
    const double mc = monteCarlo(g, plan, std::max(kTrials, 8000), 50000);
    EXPECT_NEAR(plan.p, mc, 0.025) << "odhad " << plan.p << ", Monte Carlo " << mc;
    std::printf("[ P418b1 ] nosič je vrhač: plán vrhač %d, odhad %.4f  MC %.4f\n", plan.thrower, plan.p, mc);
}

// (T5c, čtvrtá kontrola 25.12.) Srovnání u drženého míče počítá hod na aktivaci nosiče i příjemce (jako u vrhače):
// pozice T5b, předávka 8/9; nosič s Bone-head 5/6 · 8/9, i příjemce s Bone-head (5/6)² · 8/9. Proti MC skutečným
// resolverem (chůze, předávka, doběh příjemce).
TEST(TtmChain, P418b1HeldBallAlternativeCountsActivationRolls) {
    auto board = [](bool carrierBh, bool receiverBh) {
        GameState g = looseBallBoard(1);
        g.getPlayer(3).position = {12, 9};
        g.getPlayer(3).skills = SkillSet{};
        if (carrierBh) g.getPlayer(3).skills.add(SkillName::BoneHead);
        g.ball = BallState::carried({12, 9}, 3);
        placePlayer(g, 4, {19, 9}, TeamSide::HOME, 6, 3, 3, 8);
        if (receiverBh) g.getPlayer(4).skills.add(SkillName::BoneHead);
        return g;
    };
    auto mcHandOff = [](const GameState& g0, int n, uint32_t seed) {
        int td = 0;
        StepCache cache;
        for (int i = 0; i < n; ++i) {
            DiceRoller dice(seed + static_cast<uint32_t>(i));
            GameState s = g0;
            s.homeTeam.turnNumber = s.awayTeam.turnNumber = 3;
            int b = budgetOf(s.getPlayer(3));
            if (!walkTo(s, 3, Position{18, 9}, dice, b, cache)) continue;
            const ActionResult h = executeAction(s, Action{ActionType::HAND_OFF, 3, 4, {}}, dice, nullptr);
            if (h.turnover || !s.ball.isHeld || s.ball.carrierId != 4) continue;
            int b4 = budgetOf(s.getPlayer(4));
            walkTo(s, 4, Position{25, 9}, dice, b4, cache);
            td += s.homeTeam.score > 0;
        }
        return static_cast<double>(td) / n;
    };
    const double k = 5.0 / 6.0;
    struct Case { bool c, r; double expected; const char* name; };
    for (const Case& cs : {Case{false, false, 8.0 / 9.0, "bez hodu"}, Case{true, false, k * 8.0 / 9.0, "nosič Bone-head"},
                           Case{true, true, k * k * 8.0 / 9.0, "oba Bone-head"}}) {
        const GameState g = board(cs.c, cs.r);
        const double est = heldBallChance(g);
        EXPECT_NEAR(est, cs.expected, 1e-9) << cs.name;
        const double mc = mcHandOff(g, std::max(kTrials, 8000), 49000);
        EXPECT_NEAR(est, mc, 0.025) << cs.name << ": odhad " << est << ", Monte Carlo " << mc;
        std::printf("[ P418b1 ] držený míč, %-16s odhad %.4f  MC %.4f\n", cs.name, est, mc);
    }
}

// (T3c, třetí kontrola 25.12., mutace bigGuyChecked_ignored) Vrhač, který hod na aktivaci v tomto tahu už prošel
// (`bigGuyCheckedThisTurn`, action_resolver ho pak znovu nehází), má šanci jako bez Bone-head.
TEST(TtmChain, P418b1ActivationAlreadyPassedIsNotRolledAgain) {
    GameState plain = ogreBoard(1, 13, 6, true);   // daleko: z pole původu RS sám nedojde (u zóny by Bone-head šanci zvýšil)
    GameState bh = plain;
    addSkills(bh, 1, {SkillName::BoneHead});
    GameState passed = bh;
    passed.getPlayer(1).bigGuyCheckedThisTurn = true;
    const double p0 = bestTtmChain(plain).p, pBh = bestTtmChain(bh).p, pPassed = bestTtmChain(passed).p;
    ASSERT_GT(p0, 0.0);
    EXPECT_LT(pBh, p0 - 0.01) << "pozitivní kontrola: Bone-head šanci snižuje";
    EXPECT_NEAR(pPassed, p0, 1e-12);
}

// (T4, třetí kontrola 25.12., N4) `ttmChainChance` nedovolenou kombinaci nepočítá: RS, který se už hnul, s předávkou
// (rsActed = false), vrhač bez TTM, sběrač, který nedrží míč, když je držený. Pozitivní kontrola: táž kombinace na
// čerstvé desce má šanci.
TEST(TtmChain, P418b1ChainChanceRejectsAnIllegalCombination) {
    const GameState fresh = looseBallBoard();
    TtmChainPlan plan = bestTtmChain(fresh);
    ASSERT_GT(plan.p, 0.0);
    ASSERT_FALSE(plan.rsActed);
    TtmChainPlan same = plan;
    EXPECT_NEAR(ttmChainChance(fresh, same), plan.p, 1e-12);
    GameState moved = fresh;
    moved.getPlayer(plan.rs).hasMoved = true;
    TtmChainPlan q = plan;
    EXPECT_EQ(ttmChainChance(moved, q), 0.0) << "RS se hnul, a přesto předávka a doběh";
    GameState noTtm = fresh;
    noTtm.getPlayer(plan.thrower).skills = SkillSet{};
    q = plan;
    EXPECT_EQ(ttmChainChance(noTtm, q), 0.0);
    GameState held = heldBallBoard();
    q = plan;
    q.picker = 1;   // míč drží (3); vrhač ho nemá a sběračem být nesmí
    EXPECT_EQ(ttmChainChance(held, q), 0.0);
    // (čtvrtá kontrola, mutace handoff_used_ignored_plan) předávka v tomto tahu už byla
    ASSERT_NE(plan.picker, plan.rs);
    GameState handedOff = fresh;
    handedOff.getTeamState(TeamSide::HOME).handOffUsedThisTurn = true;
    q = plan;
    EXPECT_EQ(ttmChainChance(handedOff, q), 0.0) << "druhá předávka v tahu";
}

// (T5, třetí kontrola 25.12., N1) Srovnání u drženého míče týmž modelem: RS (AG4, MA5) nese míč 6 polí od zóny vedle
// vrhače, přehoz je k dispozici. Nosič sám s přehozem (endzoneRolls: úspěch × (1 + Σ(1 − s))) má víc než řetěz ⇒
// čítač [2] „řetěz lepší“ netikne, [1] ano. Dřív se bral nosič bez přehozu (0,833 < řetěz 0,836) a [2] tikl.
TEST(TtmChain, P418b1HeldBallAlternativeUsesTheSameModel) {
    GameState g = rsCarrierBoard(1);
    placePlayer(g, 1, {20, 6}, TeamSide::HOME, 5, 5, 2, 9);
    g.getPlayer(1).skills = SkillSet{};
    addSkills(g, 1, {SkillName::ThrowTeamMate});
    placePlayer(g, 2, {19, 7}, TeamSide::HOME, 5, 2, 4, 7);
    g.getPlayer(2).skills = SkillSet{};
    addSkills(g, 2, {SkillName::RightStuff, SkillName::Stunty});
    g.ball = BallState::carried({19, 7}, 2);
    const Player& c = g.getPlayer(2);
    const PathRolls e = endzoneRolls(g, c, budgetOf(c));
    ASSERT_GT(e.success, 0.0);
    double f = 0.0;
    for (double sk : e.teamRerollable) f += 1.0 - sk;
    const double ownWithReroll = e.success * (1.0 + f);
    const double alt = heldBallChance(g);
    EXPECT_NEAR(alt, ownWithReroll, 1e-9) << "nosič sám s týmovým přehozem";
    const TtmChainPlan plan = bestTtmChain(g);
    ASSERT_GT(plan.p, 0.0);
    ASSERT_LT(plan.p, alt) << "pozice má mít nosiče lepšího než řetěz";
    double ownOld = 0.0;   // dřívější srovnání (lastTurnBestTd): nosič bez týmového přehozu
    for (int y = 0; y < 15; ++y) {
        const double fail = pathFailProb(g, c, Position{25, static_cast<int8_t>(y)}, budgetOf(c), Position{-1, -1});
        if (fail >= 0.0) ownOld = std::max(ownOld, 1.0 - fail);
    }
    EXPECT_GT(plan.p, ownOld) << "pozitivní kontrola: dřívější srovnání by [2] započítalo";
    std::printf("[ P418b1 ] držený míč: řetěz %.4f, nosič bez přehozu %.4f, týmž modelem %.4f\n", plan.p, ownOld, alt);
    // (N3) Krátký hod: pole dopadu zahrnují pole původu RS, které v letu je volné. Mutace „RS zůstane na desce letu“
    //   (dopad na pole původu = obsazené) dává 0,827 místo 0,836 — 40 000 přehrání, ±0,006 (σ ≈ 0,0019).
    const double mc = monteCarlo(g, plan, std::max(kTrials, 40000), 47000);
    EXPECT_NEAR(plan.p, mc, 0.006) << "odhad " << plan.p << ", Monte Carlo " << mc;
    std::printf("[ P418b1 ] držený míč, krátký hod: odhad %.4f  MC %.4f\n", plan.p, mc);
    long cnt[kP418bCounters];
    takeP418b(cnt);
    noteP418bDryRun(plan, /*ballLoose=*/false, alt);
    takeP418b(cnt);
    EXPECT_EQ(cnt[1], 1);
    EXPECT_EQ(cnt[2], 0) << "řetěz se počítal jako lepší než nosič sám";
}

// Pozitivní kontrola měřidla T1: odhad se ZÁMĚRNĚ chybnou šancí kroku (spočítaný na pozměněném stavu) se od Monte
// Carla na skutečném stavu odliší o víc než toleranci ⇒ T1 by takovou chybu našel.
TEST(TtmChain, P418b1MonteCarloComparisonCatchesAWrongStepChance) {
    {   // chybný krok „týmový přehoz“: odhad bez přehozu, hraje se s přehozem
        const TtmChainPlan wrong = bestTtmChain(looseBallBoard(0));
        ASSERT_GT(wrong.p, 0.0);
        const double mc = monteCarlo(looseBallBoard(1), wrong, kTrials, 43000);
        EXPECT_GT(std::abs(wrong.p - mc), 0.03) << "odhad " << wrong.p << ", MC " << mc;
        std::printf("[ P418b1 ] kontrola: odhad bez přehozu %.4f × MC s přehozem %.4f\n", wrong.p, mc);
    }
    {   // chybný krok „přistání a doběh“: odhad bez soupeřů u dopadu, hraje se s nimi
        TtmChainPlan wrong = bestTtmChain(looseBallBoard(1));
        ASSERT_GT(wrong.p, 0.0);
        const double mc = monteCarlo(crowdedLandingBoard(1), wrong, kTrials, 43100);
        EXPECT_GT(std::abs(wrong.p - mc), 0.03) << "odhad " << wrong.p << ", MC " << mc;
        std::printf("[ P418b1 ] kontrola: odhad bez soupeřů %.4f × MC se soupeři %.4f\n", wrong.p, mc);
    }
}

// (T2) Right Stuff, který už jednal (pohnul se / dokončil akci), se do řetězu s předávkou nezařadí — po přistání by
// nesměl táhnout (ř. 8429-8430). Pozitivní kontrola: tentýž hráč čerstvý řetěz má.
TEST(TtmChain, P418b1RightStuffWhoAlreadyActedIsNotThrown) {
    GameState fresh = looseBallBoard();
    ASSERT_GT(bestTtmChain(fresh).p, 0.0);
    GameState moved = looseBallBoard();
    moved.getPlayer(2).hasMoved = true;
    EXPECT_EQ(bestTtmChain(moved).p, 0.0);
    GameState acted = looseBallBoard();
    acted.getPlayer(2).hasActed = true;
    EXPECT_EQ(bestTtmChain(acted).p, 0.0);
    // RS nese míč a už se pohnul ⇒ jen varianta „dopad rovnou do zóny“ (TD po akci), nikdy doběh
    GameState carrierMoved = rsCarrierBoard();
    carrierMoved.getPlayer(2).hasMoved = true;
    const TtmChainPlan plan = bestTtmChain(carrierMoved);
    if (plan.p > 0.0) {
        EXPECT_TRUE(plan.rsActed);
        EXPECT_EQ(plan.part[kTcRun], 1.0) << "doběh se u RS, který jednal, nepočítá — jen dopad v zóně";
    }
    // Kontrola 25.12.: RS, který jednal, u zóny — `via` v soupeřově TD zóně je TD chůzí, ne řetěz (dřív ji odhad
    // volil, protože „hod neproběhl, RS stojí na poli původu v zóně“ počítal jako TD). Pozitivní kontrola: řetěz
    // s `via` mimo zónu tu je.
    GameState nearZone = rsCarrierBoard();
    nearZone.getPlayer(1).position = {24, 7};
    nearZone.getPlayer(2).position = {23, 7};
    nearZone.getPlayer(2).hasMoved = true;
    nearZone.ball = BallState::carried({23, 7}, 2);
    const TtmChainPlan nz = bestTtmChain(nearZone);
    ASSERT_GT(nz.p, 0.0);
    EXPECT_TRUE(nz.rsActed);
    EXPECT_NE(nz.via.x, 25) << "via (" << int(nz.via.x) << "," << int(nz.via.y) << ") v TD zóně";
}

// (T3) Bez dvojice vrhač + RS (nebo když vrhač nesmí hodit) ⇒ nic. Pozitivní kontrola: základní deska dvojici má.
TEST(TtmChain, P418b1NothingWithoutAThrowerAndRightStuffPair) {
    const TtmChainPlan base = bestTtmChain(looseBallBoard());
    ASSERT_EQ(base.pairs, 1);
    ASSERT_GT(base.p, 0.0);
    GameState noTtm = looseBallBoard();
    noTtm.getPlayer(1).skills = SkillSet{};
    EXPECT_EQ(bestTtmChain(noTtm).pairs, 0);
    EXPECT_EQ(bestTtmChain(noTtm).p, 0.0);
    GameState noRs = looseBallBoard();
    noRs.getPlayer(2).skills = SkillSet{};
    EXPECT_EQ(bestTtmChain(noRs).pairs, 0);
    EXPECT_EQ(bestTtmChain(noRs).p, 0.0);
    // F1 (druhá kontrola 25.12.): RS s vlastním hodem na aktivaci se nebere (jeho hod před doběhem se nepočítá)
    for (SkillName bigGuy : {SkillName::BoneHead, SkillName::ReallyStupid, SkillName::WildAnimal, SkillName::TakeRoot,
                             SkillName::Bloodlust}) {
        GameState g = looseBallBoard();
        g.getPlayer(2).skills.add(bigGuy);
        EXPECT_EQ(bestTtmChain(g).pairs, 0) << "RS s hodem na aktivaci " << static_cast<int>(bigGuy);
        EXPECT_EQ(bestTtmChain(g).p, 0.0);
    }
    GameState passUsed = looseBallBoard();
    passUsed.homeTeam.passUsedThisTurn = true;   // TTM je Pass Action, jedna za tah (ř. 430)
    EXPECT_EQ(bestTtmChain(passUsed).p, 0.0);
    GameState handOffUsed = looseBallBoard();
    handOffUsed.homeTeam.handOffUsedThisTurn = true;   // předávka jedna za tah (ř. 1676-1678)
    const TtmChainPlan noHandOff = bestTtmChain(handOffUsed);
    EXPECT_TRUE(noHandOff.p == 0.0 || noHandOff.picker == noHandOff.rs) << "řetěz s předávkou, i když byla použita";
}

// Suchý běh v řadiči klece: v posledním tahu s volným míčem čítač tikne a řetěz má šanci; v 7. kole ne. Chování
// (první makro řadiče) je v obou kolech totéž — b1 nic nezařazuje.
TEST(TtmChain, P418b1DryRunCountsInTheLastTurnOnly) {
    long c[kP418bCounters];
    takeP418b(c);
    takeBestTtmChainCalls();
    MCTSConfig cfg;
    cfg.maxIterations = 60;
    Macro last, seventh;
    {
        CageController cc(nullptr, cfg, 1);
        GameState s = looseBallBoard();
        ASSERT_TRUE(cc.next(s, last));
    }
    takeP418b(c);
    // hlídač ceny (ttm_chain.h): jeden tah řadiče i s MCTS (60 iterací) = právě jedno volání, ne v simulacích
    EXPECT_EQ(takeBestTtmChainCalls(), 1);
    EXPECT_EQ(c[0], 1);
    EXPECT_EQ(c[1], 1);
    EXPECT_EQ(c[17], 1);
    EXPECT_GT(c[16], 0);
    // řetěz (≈ 0,19) je lepší než „zvednout a doběhnout“ (sběrač 21 polí od zóny ⇒ 0): [2] tikne, [12] = Σ p z [2]
    EXPECT_EQ(c[2], 1);
    EXPECT_EQ(c[12], c[16]);
    {
        CageController cc(nullptr, cfg, 1);
        GameState s = looseBallBoard();
        s.homeTeam.turnNumber = 7;
        ASSERT_TRUE(cc.next(s, seventh));
    }
    takeP418b(c);
    EXPECT_EQ(takeBestTtmChainCalls(), 0);
    for (int i = 0; i < kP418bCounters; ++i) EXPECT_EQ(c[i], 0) << "index " << i;
    EXPECT_EQ(last.type, seventh.type);
    EXPECT_EQ(last.playerId, seventh.playerId);
    EXPECT_EQ(last.targetPos, seventh.targetPos);
}

// Leader (26.12.2026, přenos na main 0d37765f8): počáteční zásoba týmového přehozu řetězu (`startVec`) jde přes
//   `canUseTeamReroll` ⇒ s Leader přehozem a Leaderem na hřišti je odhad totéž jako s běžným přehozem, s Leaderem KO totéž
//   jako bez přehozu (dřív tu zbylo odstraněné `TeamState::canUseReroll`, které Leader přehoz nečetlo).
TEST(TtmChain, LeaderRerollCountsInTheChainEstimateOnlyWithTheLeaderOnThePitch) {
    auto withLeader = [](PlayerState st) {
        GameState gs = looseBallBoard(0);
        placePlayer(gs, 4, {2, 2}, TeamSide::HOME);
        gs.getPlayer(4).skills.add(SkillName::Leader);
        gs.getPlayer(4).state = st;
        if (st != PlayerState::STANDING) gs.getPlayer(4).position = {-1, -1};
        gs.homeTeam.leaderRerolls = 1;
        return gs;
    };
    const double ordinary = bestTtmChain(looseBallBoard(1)).p;
    const double none = bestTtmChain(looseBallBoard(0)).p;
    ASSERT_GT(ordinary, none + 1e-6) << "pozitivní kontrola: přehoz odhad mění";
    EXPECT_DOUBLE_EQ(bestTtmChain(withLeader(PlayerState::STANDING)).p, ordinary);
    EXPECT_DOUBLE_EQ(bestTtmChain(withLeader(PlayerState::KO)).p, none);
}

// Leader (26.12.2026; kontrola leader-cpp2, G1): přehoz už použitý v tomto tahu se do odhadu řetězu nepočítá (`startVec`),
//   ani běžný, ani Leader přehoz s Leaderem na hřišti.
TEST(TtmChain, RerollAlreadyUsedThisTurnIsNotCountedInTheChainEstimate) {
    const double none = bestTtmChain(looseBallBoard(0)).p;
    GameState ord = looseBallBoard(1);
    ord.homeTeam.rerollUsedThisTurn = true;
    GameState lead = looseBallBoard(0);
    placePlayer(lead, 4, {2, 2}, TeamSide::HOME);
    lead.getPlayer(4).skills.add(SkillName::Leader);
    lead.homeTeam.leaderRerolls = 1;
    const double leaderFree = bestTtmChain(lead).p;
    lead.homeTeam.rerollUsedThisTurn = true;
    ASSERT_GT(bestTtmChain(looseBallBoard(1)).p, none + 1e-6) << "pozitivní kontrola: přehoz odhad mění";
    EXPECT_DOUBLE_EQ(bestTtmChain(ord).p, none);
    EXPECT_GT(leaderFree, none + 1e-6);
    EXPECT_DOUBLE_EQ(bestTtmChain(lead).p, none);
}
