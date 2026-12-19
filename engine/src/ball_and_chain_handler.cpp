#include "bb/ball_and_chain_handler.h"
#include "bb/coach_choice.h"
#include "bb/helpers.h"
#include "bb/injury.h"
#include "bb/ball_handler.h"
#include "bb/block_handler.h"
#include <algorithm>

namespace bb {

const Position kBallAndChainDirections[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

namespace {

// P321: šablona je sdílená se Swoop (ttm_handler.cpp) ⇒ helpers.cpp throwInTemplateStep.
Position templateStep(Position from, Position dir, int d6) { return throwInTemplateStep(from, dir, d6); }

// Natoceni sablony -- rozhodnuti uzivatele 25.09. (znovu 30.09.): "vzdy k
// souperi a pozor na svoje i lezici". Kazde natoceni ma tri pole po 1/3;
// skore = stojici soupere - 2 x NASI (i lezici a omraceni) - dav; shodu
// rozhodne blizkost rovneho pole k nejblizsimu STOJICIMU souperi.
struct Orientation {
    Position dir;
    double score;
};

Orientation chooseOrientationScored(const GameState& state, const Player& bcp) {
    Position best = kBallAndChainDirections[0];
    double bestScore = -1e9;
    for (const Position& dir : kBallAndChainDirections) {
        double score = 0.0;
        for (int d6 : {1, 3, 5}) {
            const Position sq = templateStep(bcp.position, dir, d6);
            if (!sq.isOnPitch()) { score -= 1.0; continue; }
            const Player* who = state.getPlayerAtPosition(sq);
            if (who && who->teamSide == bcp.teamSide) score -= 2.0;
            else if (who && who->state == PlayerState::STANDING) score += 1.0;
        }
        const Position straight{static_cast<int8_t>(bcp.position.x + dir.x),
                                static_cast<int8_t>(bcp.position.y + dir.y)};
        int nearest = 99;
        state.forEachOnPitch(opponent(bcp.teamSide), [&](const Player& e) {
            if (e.state == PlayerState::STANDING)
                nearest = std::min(nearest, straight.distanceTo(e.position));
        });
        if (nearest < 99) score -= nearest / 100.0;
        if (score > bestScore) { bestScore = score; best = dir; }
    }
    return {best, bestScore};
}

Position chooseOrientation(const GameState& state, const Player& bcp) { return chooseOrientationScored(state, bcp).dir; }

// P366a (14.12.2026, uživatel „2 a ano“; ř. 7817-7819 „You may then GFI using the same process if you wish“): AI jde
// GFI, jen když nejlepší natočení míří na stojícího soupeře (skóre ≥ 0,5) a žádný spoluhráč už nemůže jednat — pád
// je zranění B&C a turnover, který by ostatním vzal tah. PHP `BallAndChainHandler::gfiKrok`.
bool aiGoesForIt(const GameState& state, const Player& bcp) {
    bool waiting = false;
    state.forEachOnPitch(bcp.teamSide, [&](const Player& p) {
        if (p.id != bcp.id && !p.hasActed && canAct(p.state)) waiting = true;
    });
    return !waiting && chooseOrientationScored(state, bcp).score >= 0.5;
}

// Sraženy (nebo vyleteny) B&C: rovnou hod na ZRANENI bez brneni; Stunned se
// pocita jako KO (r. 7848-7850).
void injureBnC(GameState& state, int id, DiceRollerBase& dice,
               std::vector<GameEvent>* events) {
    Player& bcp = state.getPlayer(id);
    handleBallOnPlayerDown(state, id, dice, events);
    bcp.setState(PlayerState::PRONE);
    InjuryContext ctx{};
    resolveInjuryRoll(state, id, dice, ctx, events);   // Stunned = KO řeší resolveInjuryRoll (P276)
}

} // anonymous namespace

// P72 (30.09.2026) -- port PHP e373bf23 + 04e4946c, BB2016 r. 7820-7850.
// Viz komentar u testu `P72*`. C++ dosud: D8 misto sablony, jedna kostka bloku
// bez sily, auto-KO v davu, sraženy B&C s hodem na brneni, "nikdy turnover",
// lezici v ceste se preskocil.
ActionResult resolveBallAndChain(GameState& state, int playerId,
                                 DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& bcp = state.getPlayer(playerId);
    bcp.hasActed = true;
    bool knockedInBlock = false;

    // P366a: po krocích MA smí GFI (dřív jen MA kroků). Hod GFI před krokem šablonou; pád = na jeho poli, rovnou
    //   zranění (ř. 7826-7828) a turnover. Kouče se ptá (USE_BNC_GFI).
    const int steps = bcp.stats.movement + maxGfiSquares(bcp);
    for (int step = 0; step < steps; ++step) {
        if (!bcp.isOnPitch() || bcp.state != PlayerState::STANDING) break;
        if (step >= bcp.stats.movement) {
            const bool go = coachDecides(bcp.teamSide)
                ? askCoach(CoachQuestion::USE_BNC_GFI, playerId, -1, 0, 0, 3) == CoachAnswer::TEAM
                : aiGoesForIt(state, bcp);
            if (!go) break;
            if (!attemptRollLogged(state, playerId, dice, gfiTarget(state.weather), SkillName::SureFeet, false, true,
                                   events, GameEvent::Type::GFI, bcp.position, bcp.position)) {
                injureBnC(state, playerId, dice, events);
                return ActionResult::turnovr();
            }
        }
        Position dir = chooseOrientation(state, bcp);
        // P385 A4 (uživatel 19.12.2026): šablonu natáčí kouč (ř. 7810-7812); dřív AI i za člověka (PHP `natoceni` ptal).
        if (coachDecides(bcp.teamSide)) {
            const int ai = static_cast<int>(std::find(std::begin(kBallAndChainDirections), std::end(kBallAndChainDirections), dir) -
                                            std::begin(kBallAndChainDirections)) + 1;
            const int a = askCoach(CoachQuestion::BNC_ORIENTATION, playerId, -1, 4, ai, 0x1F);
            if (a > 0) dir = kBallAndChainDirections[a - 1];
        }
        const Position target = templateStep(bcp.position, dir, dice.rollD6());

        // Mimo hriste: dav ho zbije jako vytlaceneho (r. 7835-7837) -- hod na
        // zraneni, ne automaticke KO; turnover to neni (r. 369-370).
        if (!target.isOnPitch()) {
            handleBallOnPlayerDown(state, playerId, dice, events);
            const Position last = bcp.position;
            bcp.position = {-1, -1};
            resolveCrowdSurf(state, playerId, last, dice, events);
            if (bcp.state == PlayerState::STUNNED || bcp.state == PlayerState::OFF_PITCH) {
                bcp.setState(PlayerState::KO);
            }
            break;
        }

        Player* occupant = state.getPlayerAtPosition(target);
        if (occupant) {
            if (occupant->state == PlayerState::STANDING) {
                // OPRAVENO 14.12.2026 (P366b, uživatel „b ano“) — blok „following normal blocking rules“ (ř. 7819-7822)
                //   šel vlastní zjednodušenou kopií (`bncBlock`): bez Wrestle, přehozu kostek bloku, Piling On, Fend
                //   a Dauntless. Teď týž `resolveBlock` jako každý blok (příznak `ballAndChain`, Frenzy B&C nesmí
                //   ř. 7832-7834); follow-up povinný řeší `wantsFollowUp`, Fend / Stand Firm ho zastaví (moje čtení).
                BlockParams bp;
                bp.attackerId = playerId;
                bp.targetId = occupant->id;
                bp.ballAndChain = true;
                if (resolveBlock(state, bp, dice, events, /*frenzySecondBlock=*/false, /*noFollowUp=*/false,
                                 /*frenzyDisabled=*/true).turnover) {
                    knockedInBlock = true;
                    break;
                }
                continue;   // follow-up (nebo stání na místě) už rozhodl blok
            } else {
                // Lezici nebo omraceny: odtlacit a hod na brneni misto bloku
                // (r. 7843-7845). Omraceny zustava omraceny.
                const bool surfed = pushAwayFrom(state, bcp, *occupant, /*isBlock=*/false, dice, events);
                if (!surfed && occupant->isOnPitch()) {
                    InjuryContext ctx;
                    resolveArmourAndInjury(state, occupant->id, dice, ctx, events);
                }
            }
            // Povinny follow-up (r. 7845-7847): uvolnilo-li se pole, B&C postoupi.
            if (state.getPlayerAtPosition(target) != nullptr) continue;
        }

        const Position oldPos = bcp.position;
        bcp.position = target;
        emitEvent(events, {GameEvent::Type::PLAYER_MOVE, playerId, -1, oldPos, target, 0, true});
        // OPRAVENO 10.11.2026 (P280) — míč jen odskočil a B&C šel dál. Vstup na pole s míčem = pokus o zvednutí
        //   (ř. 436-438); No Hands ⇒ „will bounce, and will cause a turnover if it is his team's turn“ (ř. 8320-8322).
        if (!state.ball.isHeld && state.ball.position == target) {
            resolveBounce(state, target, dice, 0, events);
            return ActionResult::turnovr();
        }
    }

    // Sraženy pri bloku = hrac tymu na tahu Knocked Down = turnover (r. 368);
    // dav turnover neni (r. 369-370).
    return knockedInBlock ? ActionResult::turnovr() : ActionResult::ok();
}

} // namespace bb
