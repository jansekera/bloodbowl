#include "bb/move_handler.h"
#include "bb/helpers.h"
#include "bb/injury.h"
#include "bb/ball_handler.h"
#include <algorithm>

namespace bb {

// ⭐⭐ Q3 (03.09.2026): PROC pohyb skoncil turnoverem.
//   Kratky beh 03.09.: „vstat a odejit" konci turnoverem ve 42,83 %,
//   „vstat a zustat" v 0,00 %. NEVI SE ale, ktera kostka to dela.
//   Fable 03.09. tvrdi, ze u trpaslika hlavne GFI (Longbeard MA 4, vstani
//   stoji 3 => zbyva JEDNO pole, takze utek skoro vzdy pretece do GFI).
//   ⇒ Tohle to rozhodne MERENIM.
//   ⛔ Meri se tady, ne v makru: `ActionResult` nese jen success/turnover,
//     ne duvod. Jedine tady se prícina pozna.
//   ⭐ Berou se VSECHNY TRI priciny z resolveMoveStep, aby jejich SOUCET
//     musel sedet na celkovy pocet turnoveru — vestavena kontrola, ze
//     zadna prícina neutekla. (Leap ma vlastni tri mista, Q3 se ho netyka.)
thread_local long g_toDodge = 0, g_toGfi = 0, g_toPickup = 0;
// Vraci prectene hodnoty zpatky — pouziva Q3, ktery cte rozpad UVNITR
// jednoho makra a nesmi tim ochudit souhrnny radek.
void addBackMoveTurnoverCause(const long* in3) {
    g_toDodge += in3[0]; g_toGfi += in3[1]; g_toPickup += in3[2];
}

void takeMoveTurnoverCause(long* out3) {
    out3[0] = g_toDodge; out3[1] = g_toGfi; out3[2] = g_toPickup;
    g_toDodge = g_toGfi = g_toPickup = 0;
}

namespace {

// Check Tentacles: adjacent enemies with Tentacles contest the move
// Returns true if player is caught (movement ends)
bool checkTentacles(GameState& state, int playerId, Position from,
                    DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& mover = state.getPlayer(playerId);
    auto adj = from.getAdjacent();

    for (auto& pos : adj) {
        if (!pos.isOnPitch()) continue;
        const Player* opp = state.getPlayerAtPosition(pos);
        if (!opp || opp->teamSide == mover.teamSide) continue;
        if (!canAct(opp->state) || opp->lostTacklezones) continue;
        if (!opp->hasSkill(SkillName::Tentacles)) continue;

        // TA8 (24.08.2026) -- BB2016 l. 8588-8591: "The opposing player rolls
        // 2D6 ADDING THEIR OWN player's ST and SUBTRACTING the Tentacles
        // player's ST from the score. If the final result is 5 OR LESS, then
        // the moving player is held firm." Do 24.08. se tu hral protihod
        // D6 vs D6, tedy uplne jine rozdeleni: symetricke kolem nuly misto
        // 2D6 s prahem 5, a s jinou citlivosti na rozdil sil.
        int roll = dice.roll2D6();
        int total = roll + mover.stats.strength - opp->stats.strength;
        bool escaped = (total >= 6);

        emitEvent(events, {GameEvent::Type::SKILL_USED, opp->id, playerId, {}, {},
                          static_cast<int>(SkillName::Tentacles), !escaped});

        if (!escaped) {
            // Caught: movement ends, player stays at from
            mover.hasMoved = true;
            return true;
        }
        // Only one Tentacles check per dodge step
        break;
    }
    return false;
}

// Shadowing (ř. 8455-8469): po opuštění zón ze `from` smí JEDEN soupeř se Shadowing zkusit (2D6 + MA utíkajícího − MA
// stínujícího ≤ 7) a pak smí vstoupit na uvolněné pole. OPRAVENO 14.12.2026 (uživatel „bb nachystej všech 5 bodů …
// jako volitelné“): dřív zkoušel první nalezený a vždy vstoupil. Kouč stínujících volí, kdo zkusí (SHADOWING_ATTEMPT,
// jen při víc kandidátech; AI nejvyšší MA) a zda vstoupí (USE_SHADOWING; AI ano). PHP `MoveHandler::stin` totéž.
void checkShadowing(GameState& state, int playerId, Position from,
                    DiceRollerBase& dice, std::vector<GameEvent>* events) {
    const Player& mover = state.getPlayer(playerId);
    std::vector<int> candidates;
    for (auto& pos : from.getAdjacent()) {
        if (!pos.isOnPitch()) continue;
        const Player* opp = state.getPlayerAtPosition(pos);
        if (!opp || opp->teamSide == mover.teamSide) continue;
        if (!canAct(opp->state) || opp->lostTacklezones) continue;
        if (!opp->canUseSkill(SkillName::Shadowing)) continue;
        candidates.push_back(opp->id);
    }
    if (candidates.empty()) return;
    std::stable_sort(candidates.begin(), candidates.end(), [&](int a, int b) {
        return state.getPlayer(a).stats.movement > state.getPlayer(b).stats.movement;
    });
    const bool coach = coachDecides(opponent(mover.teamSide));
    int shadowerId = candidates.front();
    if (coach && candidates.size() > 1) {
        shadowerId = -1;
        for (int id : candidates) {
            if (askCoach(CoachQuestion::SHADOWING_ATTEMPT, id, playerId, static_cast<int>(candidates.size()), 0, 3) ==
                CoachAnswer::TEAM) {
                shadowerId = id;
                break;
            }
        }
        if (shadowerId < 0) return;
    }
    Player& opp = state.getPlayer(shadowerId);

    // TA9 (24.08.2026) -- BB2016 l. 8458-8464: "The opposing player rolls 2D6 ADDING THEIR OWN player's movement
    // allowance and SUBTRACTING the Shadowing player's movement allowance. If the final result is 7 OR LESS, the
    // player with Shadowing MAY move into the square vacated." Do 24.08. tu byl JEDEN D6 a znamenka OBRACENE.
    const int roll = dice.roll2D6();
    const bool follows = roll + mover.stats.movement - opp.stats.movement <= 7;
    emitEvent(events, {GameEvent::Type::SKILL_USED, opp.id, playerId, opp.position, from,
                      static_cast<int>(SkillName::Shadowing), follows});
    // pole musí být volné (ležící skokan Diving Tackle)
    if (!follows || state.getPlayerAtPosition(from)) return;
    if (coach && askCoach(CoachQuestion::USE_SHADOWING, opp.id, playerId, roll, from.x * 100 + from.y, 3) !=
                     CoachAnswer::TEAM) {
        return;
    }
    opp.position = from;
}

// Diving Tackle (ř. 8074-8075, 8083-8085): skokan „is Placed Prone in the square vacated by the dodging player“ —
// po vyhodnocení úhybu (úspěch i pád), před zbrojí úhybajícího, sám bez zbroje. Úhybající už je na cílovém poli;
// nesl-li skokan míč, odrazí se.
void divingTacklerGoesProne(GameState& state, int dodgerId, int tacklerId, Position from, Position to,
                            DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& dodger = state.getPlayer(dodgerId);
    dodger.position = to;
    if (state.ball.isHeld && state.ball.carrierId == dodgerId) state.ball.position = to;
    Player& tackler = state.getPlayer(tacklerId);
    tackler.position = from;
    tackler.setState(PlayerState::PRONE);
    emitEvent(events, {GameEvent::Type::SKILL_USED, tacklerId, dodgerId, from, from,
                      static_cast<int>(SkillName::DivingTackle), true});
    handleBallOnPlayerDown(state, tacklerId, dice, events);
}

// Hod úhybu s Diving Tackle (`DivingTackleDecl`): cíl bez skoku, skok po hodu; lehnutí skokana.
bool dodgeRoll(GameState& state, int playerId, Position from, Position to, DiceRollerBase& dice,
               std::vector<GameEvent>* events) {
    Player& player = state.getPlayer(playerId);
    // OPRAVENO 14.12.2026 (uživatel „bb nachystej všech 5 bodů … jako volitelné“): Break Tackle je volba (ř. 7987-7991
    // „MAY use his Strength … only be used once per turn“) — dřív na první úhyb, kde ST > AG, vždy. Kouč otázkou před
    // hodem (USE_BREAK_TACKLE; šetřit na těžší úhyb), AI použije. PHP `MoveHandler::uhyb` totéž.
    const bool bt = breakTackleApplies(player) &&
                    (!coachDecides(player.teamSide) ||
                     askCoach(CoachQuestion::USE_BREAK_TACKLE, playerId, -1, player.stats.strength, player.stats.agility, 3) ==
                         CoachAnswer::TEAM);
    const int target = calculateDodgeTarget(state, player, to, from, /*withDivingTackle=*/false, bt);
    DivingTackleDecl dt{calculateDodgeTarget(state, player, to, from, true, bt), divingTacklers(state, player, from)};
    // P77: Break Tackle "may only be used once per turn" -- tenhle uhyb ho spotrebuje, pokud ho hráč použil.
    if (bt) spendBreakTackleOnDodge(player);
    // Tackle rusi Dodge reroll -- JEDNA definice v `helpers.cpp`, sdilena s ocenovaci vrstvou (M6/B3(a), 09.09.2026).
    const bool tackleNegates = tackleNegatesDodgeReroll(state, player, from);
    // týmový přehoz jen tým na tahu (ř. 929-933) — hlídá `teamRerollAllowed` v attemptRoll
    const bool ok = attemptRollLogged(state, playerId, dice, target, SkillName::Dodge, tackleNegates, true, events,
                                      GameEvent::Type::DODGE, from, to, dt.tacklers.empty() ? nullptr : &dt);
    if (dt.tacklerId >= 0) divingTacklerGoesProne(state, playerId, dt.tacklerId, from, to, dice, events);
    return ok;
}

} // anonymous namespace

FreeStepResult resolveFreeStep(GameState& state, int playerId, Position to, DiceRollerBase& dice,
                               std::vector<GameEvent>* events) {
    Player& player = state.getPlayer(playerId);
    const Position from = player.position;
    const bool needsDodge = countTacklezones(state, from, player.teamSide) > 0;
    if (needsDodge) {
        if (checkTentacles(state, playerId, from, dice, events)) return FREE_STEP_HELD;
        if (!dodgeRoll(state, playerId, from, to, dice, events)) {
            player.position = to;
            player.setState(PlayerState::PRONE);
            InjuryContext ctx;
            resolveArmourAndInjury(state, playerId, dice, ctx, events);
            handleBallOnPlayerDown(state, playerId, dice, events);
            return FREE_STEP_FELL;
        }
    }
    player.position = to;
    emitEvent(events, {GameEvent::Type::PLAYER_MOVE, playerId, -1, from, to, 0, true});
    if (needsDodge) checkShadowing(state, playerId, from, dice, events);
    return FREE_STEP_OK;
}

ActionResult resolveMoveStep(GameState& state, int playerId, Position to,
                             DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& player = state.getPlayer(playerId);
    Position from = player.position;

    // Validate: adjacent and on-pitch
    if (from.distanceTo(to) != 1 || !to.isOnPitch()) {
        return ActionResult::fail();
    }

    // Validate: destination not occupied
    if (state.getPlayerAtPosition(to) != nullptr) {
        return ActionResult::fail();
    }

    // Check if leaving a tackle zone → dodge required
    bool needsDodge = countTacklezones(state, from, player.teamSide) > 0;

    // Check Tentacles before dodge (if leaving TZ)
    if (needsDodge) {
        if (checkTentacles(state, playerId, from, dice, events)) {
            return ActionResult::ok();  // Caught, movement ends, not turnover
        }
    }

    // Decrement movement
    player.movementRemaining--;
    player.hasMoved = true;

    // Check GFI
    bool needsGfi = false;
    if (player.movementRemaining < 0) {
        // Allow up to -2 GFI squares (or -3 with Sprint)
        // N11: zakorenený nesmi GFI (l. 8577-8578) -- tady to chybelo, takze
        // ho blitz smycka pres GFI protlacila i pres zakaz v nabidce.
        int maxGfi = player.rooted ? 0 : (player.hasSkill(SkillName::Sprint) ? -3 : -2);
        if (player.movementRemaining < maxGfi) {
            player.movementRemaining++; // undo
            return ActionResult::fail();
        }
        needsGfi = true;
    }

    // Perform dodge roll if needed
    if (needsDodge) {
        if (!dodgeRoll(state, playerId, from, to, dice, events)) {
            // Failed dodge: player falls at destination
            ++g_toDodge;
            player.position = to;
            player.setState(PlayerState::PRONE);
            player.hasActed = true;

            InjuryContext ctx;
            resolveArmourAndInjury(state, playerId, dice, ctx, events);
            handleBallOnPlayerDown(state, playerId, dice, events);

            return ActionResult::turnovr();
        }
    }

    // Perform GFI roll if needed
    if (needsGfi) {
        bool gfiOk = attemptRollLogged(state, playerId, dice, gfiTarget(state.weather), SkillName::SureFeet, false, true,
                                       events, GameEvent::Type::GFI, from, to);

        if (!gfiOk) {
            // Failed GFI: player falls at destination
            ++g_toGfi;
            player.position = to;
            player.setState(PlayerState::PRONE);
            player.hasActed = true;

            InjuryContext ctx;
            resolveArmourAndInjury(state, playerId, dice, ctx, events);
            handleBallOnPlayerDown(state, playerId, dice, events);

            return ActionResult::turnovr();
        }
    }

    // Move player
    player.position = to;

    // Update ball position if carrier
    if (state.ball.isHeld && state.ball.carrierId == playerId) {
        state.ball.position = to;
    }

    emitEvent(events, {GameEvent::Type::PLAYER_MOVE, playerId, -1, from, to, 0, true});

    // Shadowing: after successful dodge, enemy may follow
    if (needsDodge) {
        checkShadowing(state, playerId, from, dice, events);
    }

    // Pickup ball if on ground at destination
    if (!state.ball.isHeld && state.ball.position == to) {
        bool pickupOk = resolvePickup(state, playerId, dice, events);
        if (!pickupOk) {
            // Failed pickup — turnover
            ++g_toPickup;
            player.hasActed = true;
            return ActionResult::turnovr();
        }
    }

    return ActionResult::ok();
}

ActionResult resolveLeap(GameState& state, int playerId, Position to,
                         DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& player = state.getPlayer(playerId);
    Position from = player.position;

    // Validate: within distance 2, on pitch, unoccupied
    int dist = from.distanceTo(to);
    if (dist < 1 || dist > 2 || !to.isOnPitch()) {
        return ActionResult::fail();
    }
    if (state.getPlayerAtPosition(to) != nullptr) {
        return ActionResult::fail();
    }

    // Leap costs 2 MA
    player.movementRemaining -= 2;
    player.hasMoved = true;

    // ⛔ N7 (24.08.2026): skok o dve pole muze stat DVA GFI hody, ne jeden.
    // BB2016 l. 1701: "Roll a D6 for the player after they have moved EACH
    // EXTRA SQUARE." Pri deficitu 2 se tedy hazi dvakrat. Dokud byl Leap mrtvy
    // kod, nevadilo to; dnesnim zapojenim nabidky se to PROBUDILO -- tataz
    // trida jako 21.08. "oprava pravidla umi probudit spici vadu".
    int gfiSquares = 0;
    if (player.movementRemaining < 0) {
        // N11: zakorenený nesmi GFI (l. 8577-8578) -- tady to chybelo, takze
        // ho blitz smycka pres GFI protlacila i pres zakaz v nabidce.
        int maxGfi = player.rooted ? 0 : (player.hasSkill(SkillName::Sprint) ? -3 : -2);
        if (player.movementRemaining < maxGfi) {
            player.movementRemaining += 2; // undo
            return ActionResult::fail();
        }
        gfiSquares = -player.movementRemaining;   // 1 nebo 2
    }

    // ⛔ N6 (24.08.2026): Tentacles a Shadowing platí i na SKOK, a chybely tu.
    // BB2016 l. 8586-8587: Tentacles se pouziva, kdyz souper "attempts to DODGE
    // OR LEAP out of any of his tackle zones" -- leap je jmenovan vyslovne.
    // l. 8456-8458: Shadowing plati pri opusteni TZ "FOR ANY REASON".
    // Latentni to bylo jen proto, ze Leap nemel volajiciho; dnesnim zapojenim
    // nabidky se to probudilo.
    if (checkTentacles(state, playerId, from, dice, events)) {
        player.movementRemaining += 2;   // skok se nekonal
        return ActionResult::ok();       // "held firm, his action ends" -- ne turnover
    }

    // Leap agility check: plain Agility roll, NO modifiers except Very Long
    // Legs (rules parity, 2026-08-10). CRP Leap: "make an Agility roll for
    // the player. No modifiers apply to this D6 roll unless he has Very
    // Long Legs." We used to add the destination's tackle zones, which made
    // leaping into a cage far dearer than the rules intend.
    // T5.32 (26.08.): TEDDA se skok pocita za pouzity -- po VSECH validacich
    // a po Tentacles. Drive to delal action_resolver jeste pred validaci,
    // takze neplatny pokus sebral skok za cele kolo. Tentacles ("held firm")
    // skok take nespotrebuje: hrac se o nej nedostal pokusit.
    player.leapUsedThisTurn = true;

    int target = calculateLeapTarget(player);   // sdilene s ocenenim

    // T5.31 (26.08.): bylo DODGE -- skok se v korpusu nedal odlisit od dodge.
    bool leapOk = attemptRollLogged(state, playerId, dice, target, SkillName::SKILL_COUNT, false, true,
                                    events, GameEvent::Type::LEAP, from, to);

    if (!leapOk) {
        // Failed leap: player prone at destination, armor+injury, turnover
        player.position = to;
        player.setState(PlayerState::PRONE);
        player.hasActed = true;

        InjuryContext ctx;
        resolveArmourAndInjury(state, playerId, dice, ctx, events);
        handleBallOnPlayerDown(state, playerId, dice, events);

        return ActionResult::turnovr();
    }

    // GFI -- jeden hod za KAZDE pole nad ramec MA (l. 1701)
    for (int g = 0; g < gfiSquares; ++g) {
        bool gfiOk = attemptRoll(state, playerId, dice, gfiTarget(state.weather),
                                  SkillName::SureFeet, false, true, events);
        if (!gfiOk) {
            player.position = to;
            player.setState(PlayerState::PRONE);
            player.hasActed = true;

            InjuryContext ctx;
            resolveArmourAndInjury(state, playerId, dice, ctx, events);
            handleBallOnPlayerDown(state, playerId, dice, events);

            return ActionResult::turnovr();
        }
    }

    // Move player
    player.position = to;
    // Shadowing, l. 8456-8458: plati pri opusteni TZ "FOR ANY REASON",
    // tedy i po skoku (N6).
    checkShadowing(state, playerId, from, dice, events);

    if (state.ball.isHeld && state.ball.carrierId == playerId) {
        state.ball.position = to;
    }

    emitEvent(events, {GameEvent::Type::PLAYER_MOVE, playerId, -1, from, to, 0, true});

    // Pickup ball if on ground at destination
    if (!state.ball.isHeld && state.ball.position == to) {
        bool pickupOk = resolvePickup(state, playerId, dice, events);
        if (!pickupOk) {
            player.hasActed = true;
            return ActionResult::turnovr();
        }
    }

    return ActionResult::ok();
}

// ⭐ Q3 (30.08.2026): PROVEDENÍ vstávání, protějšek k měřidlu NABÍDKY
// v `macro_actions.cpp`. Nabídka je bezpodmínečná; tenhle čítač říká, co si
// z ní hledání skutečně vzalo. ⛔ Rozdíl mezi nimi je ta odpověď na Q3:
// když se provedení té drahé situaci samo vyhýbá, umí ji hledání ocenit
// i bez plánovače.
thread_local long g_stoodUp = 0;
thread_local long g_stoodUpNextToEnemy = 0;

long takeStoodUpInSearch() { long v = g_stoodUp; g_stoodUp = 0; return v; }
long takeStoodUpNextToEnemyInSearch() {
    long v = g_stoodUpNextToEnemy; g_stoodUpNextToEnemy = 0; return v;
}

// Zaznamená úspěšné vstání. Adjacence se čte PŘED tím, než hráč cokoli udělá.
static void noteStandUp(const GameState& state, Player& p) {
    ++g_stoodUp;
    p.stoodUpNextToEnemy = false;
    for (const Position& adj : p.position.getAdjacent()) {
        if (!adj.isOnPitch()) continue;
        const Player* e = state.getPlayerAtPosition(adj);
        if (e && e->teamSide != p.teamSide && e->state == PlayerState::STANDING) {
            ++g_stoodUpNextToEnemy;
            p.stoodUpNextToEnemy = true;   // Q3: dozit do souperovy odpovedi
            return;
        }
    }
}

ActionResult resolveStandUp(GameState& state, int playerId, DiceRollerBase& dice,
                            std::vector<GameEvent>* events) {
    Player& player = state.getPlayer(playerId);

    if (player.state != PlayerState::PRONE) {
        return ActionResult::fail();
    }

    if (player.hasSkill(SkillName::JumpUp)) {
        // Free stand up
        noteStandUp(state, player);
        player.state = PlayerState::STANDING;
        player.hasMoved = true;   // standing up IS movement (see below)
        // ⚠️ hasMoved je tu SPRÁVNĚ, ne regrese: BB2016 l. 8198 dává volné
        // vstání jen tomu, kdo deklaroval JINOU akci než blok, a pak platí
        // l. 674 ("a player who stands up may not take a Block Action").
        // Blok z lehu je samostatná cesta s hodem AG+2 (l. 8200), kterou
        // engine neumí -- chybí NABÍDKA blokové akce ležícímu, ne tenhle
        // řádek. Před 21.08. Jump Up vstal zdarma a blokoval NELEGÁLNĚ.
        emitEvent(events, {GameEvent::Type::STAND_UP, playerId, -1,
                          player.position, player.position, 0, true});
        return ActionResult::ok();
    }

    // BB2016 (rules_bb2016.txt, l. 690-695): "The only time a player can stand
    // up is at the beginning of an Action at a cost of three squares from his
    // movement. If the player has less than three squares of movement, he must
    // roll 4+ to stand up - if he stands up successfully, he may not move
    // further squares unless he Goes For It. Failure to stand successfully for
    // any reason is not a turnover."
    if (player.movementRemaining < 3) {
        // Přes attemptRoll, ne holým rollD6 (oprava 21.08.): každý jiný hod
        // v enginu (dodge :137, GFI :161, pickup) jde přes něj a vrstvi
        // skill reroll -> Pro -> týmový reroll s Loner bránou. Holý hod
        // znamenal, že Treemanovi nešel použít týmový reroll -- tedy přesně
        // to selhání, které měl P45 odstranit.
        // P321: Timmm-ber! snižuje cíl o pomocníky (helpers.cpp standUpTarget)
        bool ok = attemptRollLogged(state, playerId, dice, /*target=*/standUpTarget(state, player), SkillName::SKILL_COUNT,
                                    /*negated=*/false, /*canUseTeamReroll=*/true, events,
                                    GameEvent::Type::STAND_UP, player.position, player.position);
        if (!ok) {
            // Action is used up, but this is explicitly NOT a turnover.
            player.hasActed = true;
            return ActionResult::fail();
        }
        player.movementRemaining = 0;   // any further step must be a GFI
        noteStandUp(state, player);
        player.state = PlayerState::STANDING;
        player.hasMoved = true;
        return ActionResult::ok();
    }

    noteStandUp(state, player);
    player.movementRemaining -= 3;
    player.state = PlayerState::STANDING;
    // Standing up is movement, so it closes the activation the same way a step
    // does: the actor-switch close-out in executeAction() keys off hasMoved,
    // and l. 674-676 forbids a Block Action afterwards ("you may not move when
    // you take a Block Action"). Without this a prone player stood up for 3 MA
    // and then blocked as a fresh, unacted activation -- strictly better than
    // Jump Up, which at least costs an AG roll.
    player.hasMoved = true;
    emitEvent(events, {GameEvent::Type::STAND_UP, playerId, -1,
                      player.position, player.position, 0, true});
    return ActionResult::ok();
}

} // namespace bb
