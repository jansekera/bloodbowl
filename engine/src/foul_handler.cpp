#include "bb/foul_handler.h"
#include "bb/helpers.h"
#include "bb/injury.h"
#include "bb/ball_handler.h"

namespace bb {

// ⭐ MĚŘIDLO EXKLUZIVITY FAULU (30.08.2026, zadání uživatele).
// Otázka: když se fauluje, KOLIK ležících těl bylo v tu chvíli na výběr?
// Bez toho se týmová sazba faulů dosazuje jako riziko konkrétního hráče --
// a to je průměr přes všechna ležící těla, tedy přesně to, co pravidlo
// `OCEŇOVÁNÍ` zakazuje. Riziko pro NEBEZPEČNÉ tělo je jiné než pro čtvrtého
// Longbearda v hromadě, a rozdíl je právě v tom, s kolika soupeří.
//
// ⛔ „NA VÝBĚR" ZNAMENÁ FAULOVATELNÝ, NE JEN LEŽÍCÍ. Faulovat lze jen zblízka,
//   takže se počítají ležící soupeři, kteří SOUSEDÍ s některým naším stojícím
//   hráčem, jenž ještě může jednat. Bez té podmínky by měřidlo míchalo VOLBU
//   s DOSAŽITELNOSTÍ -- a přesně na tom ztroskotal offline rozbor korpusu
//   z 30.08. (tělo uprostřed mely je obklopené, elf spadlý v poli je sám).
thread_local long g_foulsSeen = 0;
thread_local long g_foulAlternatives = 0;   // součet „kolik bylo na výběr"
thread_local long g_foulsWithChoice = 0;    // z toho, kde byla víc než jedna

long takeFoulsSeenInSearch() { long v = g_foulsSeen; g_foulsSeen = 0; return v; }
long takeFoulAlternativesInSearch() {
    long v = g_foulAlternatives; g_foulAlternatives = 0; return v;
}
long takeFoulsWithChoiceInSearch() {
    long v = g_foulsWithChoice; g_foulsWithChoice = 0; return v;
}

// Kolik ležících soupeřů je právě teď faulovatelných týmem `by`.
static int foulableTargets(const GameState& state, TeamSide by) {
    int n = 0;
    state.forEachOnPitch(opponent(by), [&](const Player& t) {
        if (t.state != PlayerState::PRONE && t.state != PlayerState::STUNNED) return;
        for (const Position& adj : t.position.getAdjacent()) {
            if (!adj.isOnPitch()) continue;
            const Player* f = state.getPlayerAtPosition(adj);
            if (f && f->teamSide == by && f->state == PlayerState::STANDING &&
                !f->hasActed) { ++n; return; }
        }
    });
    return n;
}

ActionResult resolveFoul(GameState& state, int foulerId, int targetId,
                         DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& fouler = state.getPlayer(foulerId);
    Player& target = state.getPlayer(targetId);

    // Target must be prone or stunned
    if (target.state != PlayerState::PRONE && target.state != PlayerState::STUNNED) {
        return ActionResult::fail();
    }

    // Měřidlo exkluzivity: čte se PŘED vyhodnocením, tedy ve stavu, ve kterém
    // se ten faul rozhodoval.
    {
        const int alts = foulableTargets(state, fouler.teamSide);
        ++g_foulsSeen;
        g_foulAlternatives += alts;
        if (alts > 1) ++g_foulsWithChoice;
    }

    // P75 (30.09.2026), port PHP 78bf7601, r. 8006-8008: faul pilou -- nejdriv
    // hod na zpetny raz. Na 1 pila zasahne NOSITELE (+3 prida resolver, protoze
    // ma pilu) a obet zustane netknuta; jinak faul s +3 k brneni.
    const bool chainsawFoul = fouler.hasSkill(SkillName::Chainsaw);
    if (chainsawFoul) {
        const int kick = dice.rollD6();
        emitEvent(events, {GameEvent::Type::SKILL_USED, fouler.id, target.id, {}, {},
                          static_cast<int>(SkillName::Chainsaw), kick >= 2});
        if (kick == 1) {
            fouler.hasActed = true;
            state.getTeamState(fouler.teamSide).foulUsedThisTurn = true;
            InjuryContext kickCtx;
            if (!resolveArmourAndInjury(state, fouler.id, dice, kickCtx, events)) {
                return ActionResult::ok();   // "no effect"
            }
            emitEvent(events, {GameEvent::Type::KNOCKED_DOWN, fouler.id, -1,
                              fouler.position, {}, 0, false});
            handleBallOnPlayerDown(state, fouler.id, dice, events);
            return ActionResult::turnovr();
        }
    }

    // Calculate foul assists
    // guardApplies = false: BB2016 l. 8160 -- Guard nesmí asistovat FAULU.
    int friendlyAssists = countAssists(state, target.position, fouler.teamSide,
                                        fouler.id, target.id, -1, false);
    // tzExcludeId = fouler.id (P65, port PHP d0c6e1d7): a defender next to the
    // fouler always stands in the FOULER's tackle zone, so without excluding
    // him no defensive assist could ever arise (l. 1847-1850: "Defending
    // players adjacent to the fouler must also give assists"). Mirrors the
    // block rule, where the player being blocked does not cancel assists.
    int enemyAssists = countAssists(state, fouler.position, target.teamSide,
                                     fouler.id, target.id, fouler.id, false);
    int assistMod = friendlyAssists - enemyAssists;
    if (chainsawFoul) assistMod += 3;   // P75: faul pilou +3 k brneni


    // Roll two D6 individually (need to check for doubles)
    int die1 = dice.rollD6();
    int die2 = dice.rollD6();
    int armourRoll = die1 + die2 + assistMod;
    bool isDoubles = (die1 == die2);   // armour; injury se přičte níž (l. 1878)

    // P77 (30.09.2026), port PHP 6a6537ef. Dirty Player, r. 8080-8085: +1 k
    // brneni NEBO ke zraneni, ne k obojimu. Na brneni jen tehdy, kdyz o nem
    // rozhodne; jinak zustane na zraneni (tyz vzor jako Mighty Blow v injury.cpp).
    // C++ ho daval vzdy na brneni.
    const bool dirtyPlayer = fouler.hasSkill(SkillName::DirtyPlayer);
    bool dirtyOnInjury = false;
    if (dirtyPlayer) {
        const int av = target.stats.armour;
        if (armourRoll <= av && armourRoll + 1 > av) armourRoll += 1;
        else dirtyOnInjury = true;
    }

    bool armourBroken = (armourRoll > target.stats.armour);

    emitEvent(events, {GameEvent::Type::FOUL, fouler.id, target.id,
                      fouler.position, target.position, armourRoll, armourBroken,
                      die1, die2});

    if (armourBroken) {
        emitEvent(events, {GameEvent::Type::ARMOR_BREAK, target.id, -1,
                          target.position, {}, armourRoll, true, die1, die2});

        // Injury roll -- delegate to the shared helper (also used by
        // BLOCK/bomb/ball-and-chain) instead of the previous inline
        // reimplementation, which built this same InjuryContext but never
        // actually passed it anywhere: Decay was silently inert on FOUL-
        // caused injuries (no roll-twice-take-worse), and no INJURY/
        // CASUALTY/SKILL_USED/REGENERATION event was ever emitted, unlike
        // every other injury-causing path (see
        // project_bloodbowl_why_not_beating_frozen_20260723, item 3.6).
        InjuryContext ctx;
        ctx.armourModifier = 0; // already applied to armor roll
        if (dirtyOnInjury) ctx.injuryModifier += 1;   // P77: Dirty Player na zraneni
        // P374: Stakes ve faulu nic (ř. 8504-8508 jen Stab) — dřív rušily Regeneraci

        // BB2016 l. 1878: "if the Armour AND/OR Injury roll is a doubles".
        // Dosud se koukalo jen na armour kostky (oprava 21.08.).
        bool injuryDoubles = false;
        resolveInjuryRoll(state, target.id, dice, ctx, events, &injuryDoubles);
        if (injuryDoubles) isDoubles = true;

        handleBallOnPlayerDown(state, target.id, dice, events);
    }

    // Doubles: fouler ejected. OPRAVENO 19.11.2026 (audit parity 08.10., nález 20) -- Sneaky Git tu
    // chránil VŽDY. Pravidla ř. 8484-8486: „not ejected for rolling doubles on the Armour roll UNLESS THE
    // ARMOUR ROLL WAS SUCCESSFUL“ ⇒ chrání jen dublet na brnění, které vydrželo; dublet na zranění skill
    // nezmiňuje (ř. 1877-1878) a zranění se hází jen po proraženém brnění.
    bool sentToReserves = false;
    if (isDoubles) {
        if (!fouler.hasSkill(SkillName::SneakyGit) || armourBroken) {
            // OPRAVENO 09.10.2026 (T5.26) — pozice se nastavila na (−1,−1) DŘÍV, než se míč
            // pustil, takže se odrážel z pole mimo hřiště. Pravidla ř. 1882-1884: „If the sent
            // off player was holding the ball, the ball bounces from the square he was standing
            // in when sent off.“
            // 13.10.2026: pořadí (hráč pryč, pak odraz) drží removeFromPitch.
            // P287: úplatek / Argue the call (refereeSendOff). Úplatek ⇒ zůstává a bez turnoveru; protest 6 ⇒ do
            //   rezerv, turnover zůstává (ř. 1100-1101).
            const RefOutcome call = refereeSendOff(state, fouler.id, RefCall::FOUL, dice, events);
            if (call == RefOutcome::RESERVES) {
                removeFromPitch(state, fouler.id, PlayerState::OFF_PITCH, dice, events);
                sentToReserves = true;
            } else if (call == RefOutcome::SENT_OFF) {
                removeFromPitch(state, fouler.id, PlayerState::EJECTED, dice, events);
                emitEvent(events, {GameEvent::Type::EJECTED, fouler.id, -1, {}, {},
                                  0, false});
            }
        }
    }

    fouler.hasActed = true;
    state.getTeamState(fouler.teamSide).foulUsedThisTurn = true;

    // Being sent off for a foul ends the turn. CRP says so from the other
    // direction, in the Bribe text: a bribe is worth buying because it
    // prevents "a turnover if the player was ejected for fouling". Until
    // 2026-08-11 this returned ok() either way, which made fouling cheaper
    // than the rules make it -- for both sides, and by the largest margin
    // for whoever fouls most.
    if (fouler.state == PlayerState::EJECTED || sentToReserves) {
        return ActionResult::turnovr();
    }
    return ActionResult::ok();
}

} // namespace bb
