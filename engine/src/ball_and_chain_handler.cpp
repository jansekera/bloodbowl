#include "bb/ball_and_chain_handler.h"
#include "bb/helpers.h"
#include "bb/injury.h"
#include "bb/ball_handler.h"
#include "bb/block_handler.h"
#include <algorithm>

namespace bb {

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
    static const Position dirs[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    Position best = dirs[0];
    double bestScore = -1e9;
    for (const Position& dir : dirs) {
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

// P284 (10.11.2026): `mightyBlow` = blokující B&C má Mighty Blow a cíl je soupeř (ř. 8293-8295 „when an opponent is
//   Knocked Down by this player during a block“); dřív se házelo vždy bez něj.
void knockDownTarget(GameState& state, Player& target, DiceRollerBase& dice,
                     std::vector<GameEvent>* events, bool mightyBlow) {
    if (!target.isOnPitch()) return;
    target.setState(PlayerState::PRONE);
    emitEvent(events, {GameEvent::Type::KNOCKED_DOWN, target.id, -1,
                      target.position, {}, 0, false});
    InjuryContext ctx;
    ctx.mightyBlow = mightyBlow;
    resolveArmourAndInjury(state, target.id, dice, ctx, events);
    handleBallOnPlayerDown(state, target.id, dice, events);
}

// Strana kostky: proti VLASTNIMU voli nas kouc a bere, co nejmene ublizi
// (rozhodnuti uzivatele 25.09.); proti souperi nejlepsi pro B&C, nebo
// nejhorsi, kdyz voli souper.
BlockDiceFace chooseFace(const BlockDiceFace* faces, int n, bool ownTarget, bool attackerChooses) {
    static const BlockDiceFace own[] = {BlockDiceFace::PUSHED, BlockDiceFace::DEFENDER_STUMBLES,
        BlockDiceFace::BOTH_DOWN, BlockDiceFace::ATTACKER_DOWN, BlockDiceFace::DEFENDER_DOWN};
    static const BlockDiceFace good[] = {BlockDiceFace::DEFENDER_DOWN, BlockDiceFace::DEFENDER_STUMBLES,
        BlockDiceFace::PUSHED, BlockDiceFace::BOTH_DOWN, BlockDiceFace::ATTACKER_DOWN};
    BlockDiceFace order[5];
    for (int i = 0; i < 5; ++i)
        order[i] = ownTarget ? own[i] : (attackerChooses ? good[i] : good[4 - i]);
    for (BlockDiceFace f : order)
        for (int i = 0; i < n; ++i)
            if (faces[i] == f) return f;
    return faces[0];
}

// Blok podle beznych pravidel (r. 7840-7842): kostky podle sily vc. asistenci.
// Vraci true = turnover: sražený B&C, nebo sražený spoluhráč (P281, ř. 366-367 „A player on the moving team is
// Knocked Down“; B&C blokuje „friend or foe“, ř. 7820-7822). Vytlačený do davu sražen není.
bool bncBlock(GameState& state, Player& bcp, Player& target, DiceRollerBase& dice,
              std::vector<GameEvent>* events) {
    const int attAssists = countAssists(state, target.position, bcp.teamSide, bcp.id, target.id, target.id);
    const int defAssists = countAssists(state, bcp.position, target.teamSide, bcp.id, target.id, bcp.id);
    const BlockDiceInfo info = getBlockDiceInfo(bcp.stats.strength + attAssists,
                                                target.stats.strength + defAssists);
    BlockDiceFace faces[3];
    for (int i = 0; i < info.count; ++i) faces[i] = dice.rollBlockDie();
    const bool ownTarget = target.teamSide == bcp.teamSide;
    const bool mb = !ownTarget && bcp.hasSkill(SkillName::MightyBlow);   // P284
    BlockDiceFace face = chooseFace(faces, info.count, ownTarget, info.attackerChooses);
    // P320 (uživatel 21.11.: „ano“, parita s PHP `BlockHandler::kostkaKouce`): blok B&C „following normal blocking
    //   rules“ (ř. 7819-7822) ⇒ kostku vybírá kouč silnějšího (ř. 633-634); proti spoluhráči kouč B&C. OPRAVENO
    //   24.11.2026 -- dřív `chooseFace` volil i za kouče-člověka (živá partie se neptala, běžný blok ano).
    const bool bncChooses = ownTarget || info.attackerChooses;
    const Player& chooser = bncChooses ? bcp : target;
    if (coachDecides(chooser.teamSide)) {
        bool differ = false;
        int opts = 0, packed = 0;
        for (int i = 0; i < info.count; ++i) {
            differ = differ || faces[i] != faces[0];
            opts |= 1 << static_cast<int>(faces[i]);
            packed |= (static_cast<int>(faces[i]) + 1) << (3 * i);
        }
        if (differ)
            face = static_cast<BlockDiceFace>(askCoach(CoachQuestion::BLOCK_FACE, chooser.id,
                                                       bncChooses ? target.id : bcp.id, packed, info.count, opts));
    }
    emitEvent(events, {GameEvent::Type::BLOCK, bcp.id, target.id, bcp.position,
                      target.position, static_cast<int>(face), true});

    switch (face) {
        case BlockDiceFace::ATTACKER_DOWN:
            injureBnC(state, bcp.id, dice, events);
            return true;
        case BlockDiceFace::BOTH_DOWN: {
            const bool bcFalls = !bcp.hasSkill(SkillName::Block);
            const bool targetFalls = !target.hasSkill(SkillName::Block);
            if (targetFalls) knockDownTarget(state, target, dice, events, mb);
            if (bcFalls) injureBnC(state, bcp.id, dice, events);
            return bcFalls || (targetFalls && ownTarget);
        }
        case BlockDiceFace::PUSHED:
            pushAwayFrom(state, bcp, target, /*isBlock=*/true, dice, events);
            return false;
        case BlockDiceFace::DEFENDER_STUMBLES: {
            const bool down = !target.hasSkill(SkillName::Dodge) || bcp.hasSkill(SkillName::Tackle);
            const bool surfed = pushAwayFrom(state, bcp, target, /*isBlock=*/true, dice, events);
            if (down && !surfed) knockDownTarget(state, target, dice, events, mb);
            return down && !surfed && ownTarget;
        }
        default: {   // DEFENDER_DOWN
            const bool surfed = pushAwayFrom(state, bcp, target, /*isBlock=*/true, dice, events);
            if (!surfed) knockDownTarget(state, target, dice, events, mb);
            return !surfed && ownTarget;
        }
    }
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
        const Position dir = chooseOrientation(state, bcp);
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
                if (bncBlock(state, bcp, *occupant, dice, events)) { knockedInBlock = true; break; }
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
