#include "bb/coach_choice.h"
#include "bb/pass_handler.h"
#include "bb/ball_handler.h"
#include "bb/helpers.h"
#include "bb/move_handler.h"
#include <algorithm>
#include <cmath>

namespace bb {

namespace {

// Čtverec vzdálenosti středu pole od přímky a→b, ×4 (celá čísla, dělení dolů). Jen kolmá vzdálenost: volající bere
// jen pole blíž k OBĚMA koncům, než je délka přihrávky — kde průmět padne mimo úsečku, je pole od přímky i od konců
// dál než 1 a vypadne tak jako tak (ověřeno výčtem všech poloh 12.12.2026; dřív větve pro konce, výsledek neměnily).
// Totéž PHP PassResolver::vzdalenostOdCary4.
static int distSqToSegment4(Position p, Position a, Position b) {
    const int abx = b.x - a.x, aby = b.y - a.y;
    const int cross = (p.x - a.x) * aby - (p.y - a.y) * abx;
    return 4 * cross * cross / (abx * abx + aby * aby);
}

// Check for interception. The RANGE RULER HAS WIDTH (rules parity,
// 2026-08-10): eligibility is "have the plastic Range Ruler pass over at
// least part of the square the intercepting player is standing in", i.e. a
// CORRIDOR of about one square either side of the thrower->target line, not
// the mathematical line itself. The BB2025 wording is blunter and agrees:
// "if the Range Ruler overlaps any squares containing a Standing opposition
// player". Walking a Bresenham line demanded distance ~0 and so allowed only
// a fraction of the players the rules let try -- which quietly favoured the
// throwing side. CRP also requires the interceptor to have a tackle zone and
// to be closer to each end than the ends are to each other, and lets only
// ONE player attempt; where several qualify we take the likeliest, since a
// free choice with no downside is always used (user's rule, 2026-08-10).
int checkInterception(GameState& state, int passerId, Position target,
                      DiceRollerBase& dice, std::vector<GameEvent>* events) {
    // P264 (9.11.2026): výběr a hod rozděleny (pickInterceptor / rollInterception), ať je sdílí bomba.
    const Player& passer = state.getPlayer(passerId);
    const int interceptorId = pickInterceptor(state, passer, target);
    if (interceptorId < 0 || !rollInterception(state, passer, interceptorId, dice, events)) return -1;
    const Player& interceptor = state.getPlayer(interceptorId);
    state.ball = BallState::carried(interceptor.position, interceptor.id);
    return interceptor.id;
}

} // anonymous namespace

// Cíl hodu na zachycení (ř. 1736-1737, 1800-1802): 7 − AG + 2, Very Long Legs a Extra Arms −1, zóny (ne s Nerves of
// Steel), Disturbing Presence, liják; ořez 2..6. Jedno místo pro výběr i hod (L2: „musí být na OBOU místech“).
int interceptionTarget(const GameState& state, const Player& p) {
    int mod = -2;   // modifikátory hodu (+ pomáhá)
    if (p.hasSkill(SkillName::VeryLongLegs)) mod += 1;
    if (p.hasSkill(SkillName::ExtraArms)) mod += 1;
    if (!p.hasSkill(SkillName::NervesOfSteel)) mod -= countTacklezones(state, p.position, p.teamSide);
    mod -= countDisturbingPresence(state, p.position, p.teamSide);
    if (state.weather == Weather::POURING_RAIN) mod -= 1;
    return agilityRollTarget(p.stats.agility, mod);
}

bool canInterceptAt(const Player& p, Position at, Position from, Position to) {
    const int throwLen = from.distanceTo(to);
    return canAct(p.state) && !p.lostTacklezones && !p.hasSkill(SkillName::NoHands)   // stojí, má zónu i ruce
        // Closer to each end than the ends are to each other (CRP) — tím vypadne i pole házeče a cíle.
        && at.distanceTo(from) < throwLen && at.distanceTo(to) < throwLen
        // Ruler overlaps the square: centre within ~1 square of the line.
        && distSqToSegment4(at, from, to) <= 4;
}

int pickInterceptor(const GameState& state, const Player& passer, Position target) {
    TeamSide enemySide = opponent(passer.teamSide);
    const Player* interceptor = nullptr;
    int bestTarget = 99;
    state.forEachOnPitch(enemySide, [&](const Player& p) {
        if (!canInterceptAt(p, p.position, passer.position, target)) return;
        const int t = interceptionTarget(state, p);
        // shoda: přednost Catch, pak nižší id (review 9.11.: výslovně, ať nerozhoduje pořadí procházení — parita s PHP)
        const bool catchBetter = interceptor && p.hasSkill(SkillName::Catch) && !interceptor->hasSkill(SkillName::Catch);
        const bool sameCatch = interceptor && p.hasSkill(SkillName::Catch) == interceptor->hasSkill(SkillName::Catch);
        if (t < bestTarget || (t == bestTarget && (catchBetter || (sameCatch && p.id < interceptor->id)))) {
            bestTarget = t;
            interceptor = &p;
        }
    });
    return interceptor ? interceptor->id : -1;
}

bool rollInterception(GameState& state, const Player& passer, int interceptorId, DiceRollerBase& dice,
                      std::vector<GameEvent>* events) {
    const Player& interceptor = state.getPlayer(interceptorId);
    const int intTarget = interceptionTarget(state, interceptor);
    // Interception attempt
    int roll = dice.rollD6();
    bool success = (roll >= intTarget);

    // Catch re-rolls a FAILED interception (rules parity, 2026-08-10).
    // CRP Catch: "allowed to re-roll the D6 if he fails a catch roll.
    // It also allows the player to re-roll the D6 if he drops a hand-off
    // or fails to make an interception." A skill re-roll is free and
    // never competes with the scarce team re-roll, so it is always taken
    // (user's rule, 2026-08-10: optional skills default ON when they
    // cost nothing).
    if (!success && interceptor.hasSkill(SkillName::Catch)) {
        emitEvent(events, {GameEvent::Type::SKILL_USED, interceptor.id, -1, {}, {},
                          static_cast<int>(SkillName::Catch), true});
        roll = dice.rollD6();
        success = (roll >= intTarget);
    }

    // SafeThrow: if intercepted, passer can force a reroll -- but Very
    // Long Legs blocks it (rules parity, 2026-08-10). CRP Very Long
    // Legs: "the Safe Throw skill may not be used to affect any
    // Interception rolls made by this player."
    // P78 (30.09.2026), port PHP faef31f3: Safe Throw je NEMODIFIKOVANY hod
    // na Obratnost HAZECE ("may make an unmodified Agility roll"), ne
    // prehoz kostky zachycujiciho proti jeho cili.
    if (success && passer.hasSkill(SkillName::SafeThrow) &&
        !interceptor.hasSkill(SkillName::VeryLongLegs)) {
        const int safeTarget = agilityRollTarget(passer.stats.agility, 0);
        const int safeRoll = dice.rollD6();
        if (safeRoll != 1 && (safeRoll == 6 || safeRoll >= safeTarget)) {
            success = false;
            emitEvent(events, {GameEvent::Type::SKILL_USED, passer.id, -1, {}, {},
                              static_cast<int>(SkillName::SafeThrow), true});
        }
    }
    // Review 9.11. (L11): výsledek se zapisuje vždy, i nepovedený (dřív jen úspěch, a to u volajícího) — jako PHP
    //   hodZachyceni (událost interception).
    emitEvent(events, {GameEvent::Type::CATCH, interceptor.id, passer.id, interceptor.position, {}, intTarget, success});
    return success;
}


// BB2016 l. 735-737: "Roll for scatter THREE TIMES, ONE AFTER THE OTHER, to see
// where the ball ends up. Note that each of the Scatter rolls is made
// separately, so it is possible for the ball to end up back in the target
// square." Tri nezavisle kroky o JEDNO pole, ne jeden dlouhy skok.
//
// P67 (port PHP cd2f72fe, 29.09.2026): jakmile míč opustí hřiště, DÁL SE
// NEROZPTYLUJE a hned se vhazuje z posledního pole na hřišti (l. 866-869).
// Hozený míč došel do klidu: turnover není jen tehdy, když ho drží hráč týmu, který házel
// (ř. 881-889).
// P363 (12.12.2026, převod PHP PassBlockResolver; uživatel „1 ano“). Pass Block, ř. 8338-8360: hráč soupeře házeče
// smí „move up to three squares … after the range has been measured, but before any interception attempts“, jen do
// LEGÁLNÍHO cíle (pozice k zachycení, prázdné cílové pole, zóna na házeči / chytajícím), úhyb ze zón; každý hráč s Pass
// Block jednou. Dřív C++ Pass Block neměl vůbec. Volba AI jako PHP: hodnota cíle × šance úhybů, jen když je lepší než
// zůstat. Pád ve vlastním tahu (Dump-Off — C++ ho zatím nemá, P311) by byl turnover; vrací true.
namespace {
constexpr double PB_INTERCEPT = 10.0, PB_TZ_CATCHER = 3.0, PB_TZ_THROWER = 2.0, PB_TARGET = 1.0, PB_FALL = 5.0;

double passBlockValue(const GameState& state, const Player& p, Position q, Position from, Position to) {
    double v = 0.0;
    if (canInterceptAt(p, q, from, to)) {
        GameState s = state;
        s.getPlayer(p.id).position = q;
        v = std::max(v, PB_INTERCEPT * (7 - interceptionTarget(s, s.getPlayer(p.id))) / 6.0);
    }
    if (q == to) v = std::max(v, PB_TARGET);
    if (!p.lostTacklezones) {
        if (q.distanceTo(from) == 1) v = std::max(v, PB_TZ_THROWER);
        const Player* catcher = state.getPlayerAtPosition(to);
        if (catcher && catcher->teamSide != p.teamSide && q.distanceTo(to) == 1) v = std::max(v, PB_TZ_CATCHER);
    }
    return v;
}

double passBlockDodgeChance(const GameState& state, const Player& p, Position z, Position q) {
    Player at = p;
    at.position = z;
    const double c = (7 - calculateDodgeTarget(state, at, q, z)) / 6.0;
    return p.hasSkill(SkillName::Dodge) && !p.dodgeRerollUsedThisTurn ? 1 - (1 - c) * (1 - c) : c;
}

} // namespace

// P385 A4: dřív `passBlockPath` rovnou vracel nejlepší cestu AI (max. přes všechny cesty v·c − pád·(1−c)). Pro pevný cíl
//   výraz roste s c ⇒ vítězí nejbezpečnější cesta do cíle; nabídka kouči proto drží pro každý cíl tu nejbezpečnější
//   (shoda = dřív nalezená) a AI bere maximum přes cíle se shodou podle pořadí nalezení — tentýž výběr jako dřív.
PassBlockTargets passBlockTargets(const GameState& state, const Player& p, Position from, Position to) {
    struct Node { Position at; std::vector<Position> path; double chance; };
    struct Found { PassBlockTarget t; int order; };
    std::vector<Found> found;
    int order = 0;
    std::vector<Node> frontier{{p.position, {}, 1.0}};
    for (int step = 0; step < 3; ++step) {
        std::vector<Node> next;
        for (const Node& n : frontier) {
            const bool dodge = countTacklezones(state, n.at, p.teamSide) > 0;
            for (const Position& q : n.at.getAdjacent()) {
                if (!q.isOnPitch() || q == p.position || state.getPlayerAtPosition(q) != nullptr ||
                    std::find(n.path.begin(), n.path.end(), q) != n.path.end()) continue;
                const double c = dodge ? n.chance * passBlockDodgeChance(state, p, n.at, q) : n.chance;
                std::vector<Position> path = n.path;
                path.push_back(q);
                const double v = passBlockValue(state, p, q, from, to);
                if (v > 0) {
                    const double expected = v * c - PB_FALL * (1 - c);
                    auto it = std::find_if(found.begin(), found.end(), [&](const Found& f) { return f.t.at == q; });
                    if (it == found.end()) found.push_back({{q, path, c, expected}, order});
                    else if (c > it->t.chance) *it = {{q, path, c, expected}, order};
                    ++order;
                }
                next.push_back({q, std::move(path), c});
            }
        }
        frontier = std::move(next);
    }
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        if (a.t.expected != b.t.expected) return a.t.expected > b.t.expected;
        return a.order < b.order;
    });
    PassBlockTargets out;
    for (size_t i = 0; i < found.size() && i < 30; ++i) out.targets.push_back(std::move(found[i].t));
    const double stay = std::max(0.0, passBlockValue(state, p, p.position, from, to));
    out.aiMoves = !out.targets.empty() && out.targets[0].expected > stay;
    return out;
}

bool resolvePassBlock(GameState& state, const Player& passer, Position target, DiceRollerBase& dice,
                      std::vector<GameEvent>* events, int blockerId) {
    const Position from = passer.position;
    std::vector<int> ids;
    state.forEachOnPitch(opponent(passer.teamSide), [&](const Player& p) {
        if (p.canUseSkill(SkillName::PassBlock) && p.id != blockerId) ids.push_back(p.id);
    });
    std::sort(ids.begin(), ids.end());
    for (int id : ids) {
        const Player& p = state.getPlayer(id);
        if (p.state != PlayerState::STANDING) continue;
        const PassBlockTargets offer = passBlockTargets(state, p, from, target);
        if (offer.targets.empty()) continue;
        size_t pick = offer.aiMoves ? 1 : 0;   // 0 = zůstat, i = i-tý cíl
        // P385 A4 (uživatel 19.12.2026): dřív volila cíl AI i za kouče-člověka (PHP P367 už ptal, „smí“ ⇒ i zůstat).
        if (coachDecides(p.teamSide)) {
            const int n = static_cast<int>(offer.targets.size());
            std::vector<Position> squares;
            for (const PassBlockTarget& t : offer.targets) squares.push_back(t.at);
            pick = static_cast<size_t>(askCoach(CoachQuestion::PASS_BLOCK_TARGET, id, passer.id, n,
                                                static_cast<int>(pick), static_cast<int>((1u << (n + 1)) - 1u),
                                                std::move(squares)));
        }
        if (pick == 0) continue;
        for (const Position& q : offer.targets[pick - 1].path) {
            const FreeStepResult r = resolveFreeStep(state, id, q, dice, events);
            if (r == FREE_STEP_HELD) break;
            if (r == FREE_STEP_FELL) {
                if (state.getPlayer(id).teamSide == state.activeTeam) return true;   // ř. 8357-8359
                break;
            }
        }
    }
    return false;
}

static long g_animosity[3] = {0, 0, 0};

// Animosity (ř. 7796-7811): „If this player at the end of his Hand-off or Pass Action attempts to hand-off or pass the
// ball to a team-mate that is not the same race as the Animosity player, roll a D6. On a 2+, the pass/hand-off is
// carried out as normal. On a 1, the player refuses to try to give the ball to any team-mate except one of his own race.
// The coach may choose to change the target … to another team-mate of the same race …, however no more movement is
// allowed …, so the current Action may be lost for the turn.“ Vrací id příjemce (původní = hod prošel nebo hod nebyl,
// jiný = přesměrováno), -1 = házeč si míč nechá (akce propadla, turnover není — žádné pravidlo ho nedává).
// AI míč nepřesměruje (bez hodu si ho nechá — přesměrovaná přihrávka by nesla nové riziko, které plán nepočítal);
// kouč volí `ANIMOSITY_TARGET`.
// P427a (31.12.2026): ZMĚNĚNO — dřív se 1 nepřehazovala. Hod je „any dice roll“ ve vlastním tahu (ř. 929-932) ⇒ přes
// `attemptRoll` (cíl 2+): Pro (ř. 8381-8386) nebo týmový přehoz (Loner 4+, ř. 8287-8290); kouč-člověk dostane otázku
// REROLL, AI přehodí, smí-li. Událost Animosity nese platný (konečný) hod, přehoz má vlastní události.
static int animosityCheck(GameState& state, const Player& giver, const Player& receiver, bool handOff,
                          DiceRollerBase& dice, std::vector<GameEvent>* events) {
    if (!animosityRollNeeded(giver, receiver)) return receiver.id;
    int roll = 0;
    attemptRoll(state, giver.id, dice, 2, SkillName::SKILL_COUNT, /*skillNegatedByOpponent=*/false,
                /*canUseTeamReroll=*/true, events, &roll, nullptr);
    ++g_animosity[0];
    emitEvent(events, {GameEvent::Type::SKILL_USED, giver.id, receiver.id, giver.position, receiver.position,
                       static_cast<int>(SkillName::Animosity), roll >= 2, roll});
    if (roll >= 2) return receiver.id;
    ++g_animosity[1];
    if (!coachDecides(giver.teamSide)) return -1;
    const std::vector<int> cands = animosityTargets(state, giver, handOff);
    if (cands.empty()) return -1;
    std::vector<Position> squares;
    for (int id : cands) squares.push_back(state.getPlayer(id).position);
    const int a = askCoach(CoachQuestion::ANIMOSITY_TARGET, giver.id, receiver.id, static_cast<int>(cands.size()), 0,
                           static_cast<int>((1u << (cands.size() + 1)) - 1u), squares);
    if (a == 0) return -1;
    ++g_animosity[2];
    return cands[static_cast<size_t>(a - 1)];
}

static ActionResult thrownBallTurnover(const GameState& state, TeamSide throwingSide) {
    const bool ours = state.ball.isHeld && state.ball.carrierId > 0 &&
                      state.getPlayer(state.ball.carrierId).teamSide == throwingSide;
    return ours ? ActionResult::ok() : ActionResult::turnovr();
}

// Vrací true, když míč vyletěl a byl vhozen; jinak je `land` místo dopadu.
static bool scatterOrThrowIn(GameState& state, Position target, DiceRollerBase& dice,
                             std::vector<GameEvent>* events, Position& land) {
    land = target;
    for (int i = 0; i < 3; i++) {
        const Position prev = land;
        Position step = scatterDirection(dice.rollD8());
        land = {static_cast<int8_t>(land.x + step.x),
                static_cast<int8_t>(land.y + step.y)};
        if (!land.isOnPitch()) {
            resolveThrowIn(state, prev, land, dice, events);
            return true;
        }
    }
    return false;
}

ActionResult resolvePass(GameState& state, int passerId, Position target,
                         DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& passer = state.getPlayer(passerId);

    // ZMĚNĚNO 6.11.2026 (P254 + review) — legalita hodu PŘED puštěním míče (dřív míč puštěn, zachycení, pak fail).
    // ZMĚNĚNO 7.11.2026 (P255/P257) — jedno místo `passTargetLegal` (helpers.cpp); Hail Mary jen MIMO pravítko
    // (dřív u každé přihrávky hráče s HMP, i rychlé — PHP to má jen mimo dosah). Ř. 8164-8171, CRP vánice.
    PassLegality legality = passTargetLegal(state, passer, target);
    if (!legality.legal) return ActionResult::fail();

    // Mark pass used
    state.getTeamState(passer.teamSide).passUsedThisTurn = true;
    passer.hasActed = true;

    // Ball must be held by passer
    if (!state.ball.isHeld || state.ball.carrierId != passerId) {
        return ActionResult::turnovr();
    }

    // Animosity (ř. 7796-7811): přihrávka na spoluhráče jiné rasy. Na 1 míč zůstane (akce propadla), nebo kouč
    // přesměruje na spoluhráče téže rasy — nový cíl (legální z `animosityTargets`). Prázdné pole = žádný spoluhráč.
    if (const Player* rcv = state.getPlayerAtPosition(target); rcv && rcv->teamSide == passer.teamSide) {
        const int to = animosityCheck(state, passer, *rcv, /*handOff=*/false, dice, events);
        if (to < 0) return ActionResult::ok();
        if (to != rcv->id) {
            target = state.getPlayer(to).position;
            legality = passTargetLegal(state, passer, target);
        }
    }
    const bool isHailMary = legality.hailMary;
    PassRange range = legality.band;

    // Release the ball from passer
    state.ball = BallState::onGround(passer.position);

    if (isHailMary) {
        // Hail Mary: no interception, D6: 1=fumble, 2+=inaccurate
        int hmpRoll = dice.rollD6();
        // P201 (9): roll = cílové číslo, die1 = kostka (jako ostatní hody, P145)
        emitEvent(events, {GameEvent::Type::PASS, passerId, -1, passer.position, target,
                          2, hmpRoll >= 2, hmpRoll});

        if (hmpRoll == 1) {
            // Fumble: ball bounces from thrower
            resolveBounce(state, passer.position, dice, 0, events);
            return ActionResult::turnovr();
        }

        // Inaccurate: 3 single scatters from target (l. 735-737)
        Position landPos;
        if (scatterOrThrowIn(state, target, dice, events, landPos)) {
            // OPRAVENO 08.10.2026 (P89) — tady byl turnover VŽDY. Pravidla ř. 881-889: turnover
            // nastává, až když míč „finally comes to rest“, a nenastane, když ho po vhození
            // chytí hráč týmu na tahu.
            return thrownBallTurnover(state, passer.teamSide);
        }

        resolveLanding(state, landPos, dice, events);
        return thrownBallTurnover(state, passer.teamSide);
    }

    // Normal pass

    // Pass Block (P363): po změření, před zachycením (ř. 8343-8344)
    resolvePassBlock(state, passer, target, dice, events, -1);

    // Check interception
    int interceptorId = checkInterception(state, passerId, target, dice, events);
    if (interceptorId >= 0) {
        return ActionResult::turnovr();
    }

    // P256 (7.11.2026): modifikátory hodu (Strong Arm, Accurate, zóny/NoS, DP, Very Sunny) na jednom místě —
    // helpers.cpp throwRollMods; dřív tu byly rozepsané (a v bombě a TTM jinak). F7 (24.08.): modifikátory jdou
    // do HODU, ne jen do cíle, protože fumble je „1 or less before or after modification“ (ř. 1742-1744).
    const int passMods = throwRollMods(state, passer, range);
    const int passTarget = agilityRollTarget(passer.stats.agility, passMods);

    // BB2016 l. 1742-1744 (F7): "if the D6 roll for a pass is 1 OR LESS BEFORE
    // OR AFTER MODIFICATION, then the thrower has fumbled". Do 24.08.2026 se
    // fumblovalo jen na PRIROZENOU 1, takze jsme fumblovali MIN, nez mame:
    // hazec se dvema tackle zonami fumbluje uz na 3, u nas to byla jen neprecna
    // prihravka.
    auto isFumble = [&](int r) { return isThrowFumble(r, passMods); };

    int roll = dice.rollD6();

    // P201 (9), 14.10.2026: roll = cílové číslo, die1 = kostka (jako ostatní hody, P145). Dřív
    // nesl `roll` kostku a výpis partie ji tiskl jako „potřeba N+“.
    emitEvent(events, {GameEvent::Type::PASS, passerId, -1, passer.position, target,
                      passTarget, roll >= passTarget && !isFumble(roll), roll});

    // P78 (PHP e81bb57d): Safe Throw -- fumble jinak nez prirozenou 1 hazec
    // "manages to keep hold of the ball ... and the team does not suffer a
    // turnover". Takovy fumble nehrozi turnoverem, takze se za nej neplati
    // prehozem (fumble zachraneny Safe Throw se neprehazuje).
    auto safeThrowKeeps = [&](int r) {
        return passer.hasSkill(SkillName::SafeThrow) && r != 1 && isFumble(r);
    };
    // P260 (úklid 7.11.): od P247 se přehazuje fumble i nepřesná stejně ⇒ jedna podmínka. Fumble, který Safe Throw
    // podrží (review P78), se nepřehazuje — nový hod by mohl být skutečný fumble.
    const bool needsReroll = !(roll >= passTarget && !isFumble(roll)) && !safeThrowKeeps(roll);

    if (needsReroll) {
        // F6, l. 8336-8337: "A player with the Pass skill is allowed to re-roll
        // the D6 if he throws AN INACCURATE PASS OR FUMBLES." Do 24.08. se
        // rerollovalo jen na fumble, tj. na polovinu pripadu, ktere pravidlo
        // jmenuje.
        // ⚠️ TA1 (l. 925-927): jeden hod = nejvýš jeden přehoz — Pass, jinak kouč | Pro | týmový (dřív se stupně
        // řetězily). Žebříček je společný s bombou (rerollThrow, helpers.cpp). P130/P247: kouč se ptá u fumble
        // I u nepřesné.
        rerollThrow(state, passer, dice, CoachQuestion::PASS_REROLL, events, roll, passTarget, passMods,
                    /*teamAllowedForEngine=*/true);
    }

    if (safeThrowKeeps(roll)) {
        // P78: mic zustava hazeci, prihravka se neuskutecni, turnover neni.
        // (Mic uz byl "uvolnen" na zacatku resolvePass -- vraci se do ruky.)
        state.ball = BallState::carried(passer.position, passerId);
        emitEvent(events, {GameEvent::Type::SKILL_USED, passerId, -1, {}, {},
                          static_cast<int>(SkillName::SafeThrow), true});
        return ActionResult::ok();
    }

    if (isFumble(roll)) {
        // Fumble: ball bounces from passer, turnover (l. 1744-1746)
        resolveBounce(state, passer.position, dice, 0, events);
        return ActionResult::turnovr();
    }

    const bool accurate = (roll >= passTarget);
    Position landPos = target;
    // F8, l. 735-737: neprecna prihravka = tri samostatne rozptyly po JEDNOM poli. Do 24.08.2026
    // se sem recyklovala VYKOPOVA sablona (jeden smer D8 x vzdalenost D6).
    // OPRAVENO 08.10.2026 (P89) — po vhozeni byl turnover VŽDY. Pravidla ř. 881-889: turnover
    // nastává, až když míč „finally comes to rest“, a nenastane, když ho chytí hráč týmu na tahu.
    if (!accurate && scatterOrThrowIn(state, target, dice, events, landPos)) {
        return thrownBallTurnover(state, passer.teamSide);
    }
    // P223: dopad (chytání, Diving Catch, odraz) na jednom místě — `resolveLanding`.
    resolveLanding(state, landPos, dice, events, accurate);
    return thrownBallTurnover(state, passer.teamSide);
}

std::vector<int> animosityTargets(const GameState& state, const Player& giver, bool handOff) {
    std::vector<int> ids;
    state.forEachOnPitch(giver.teamSide, [&](const Player& p) {
        if (p.id == giver.id || p.state != PlayerState::STANDING || animosityRollNeeded(giver, p)) return;
        if (handOff ? giver.position.distanceTo(p.position) == 1 : passTargetLegal(state, giver, p.position).legal)
            ids.push_back(p.id);
    });
    return ids;
}

void takeAnimosityCounts(long* out3) {
    for (int i = 0; i < 3; ++i) { out3[i] = g_animosity[i]; g_animosity[i] = 0; }
}

std::vector<int> dumpOffCandidates(const GameState& state, const Player& carrier) {
    std::vector<int> ids;
    state.forEachOnPitch(carrier.teamSide, [&](const Player& p) {
        PassRange band;
        if (p.id != carrier.id && p.state == PlayerState::STANDING &&
            passRangeFromOffset(p.position.x - carrier.position.x, p.position.y - carrier.position.y, band) &&
            band == PassRange::QUICK_PASS)
            ids.push_back(p.id);
    });
    return ids;
}

// „The normal throwing rules apply“ (ř. 8097-8098): Pass Block blokujícího týmu (ř. 8356-8357, ne sám blokující),
// zachycení, hod s modifikátory rychlé přihrávky, přehoz (Pass / Pro; týmový jen tým na tahu = blokující), Safe Throw,
// fumble, nepřesná = trojí rozptyl, dopad. Turnover ani značka přihrávky týmu nevznikají. PHP `PassResolver::resolveDumpOff`.
bool resolveDumpOff(GameState& state, int throwerId, Position target, int blockerId, DiceRollerBase& dice,
                    std::vector<GameEvent>* events) {
    Player& passer = state.getPlayer(throwerId);
    emitEvent(events, {GameEvent::Type::SKILL_USED, throwerId, blockerId, passer.position, target,
                       static_cast<int>(SkillName::DumpOff), true});
    state.ball = BallState::onGround(passer.position);
    const bool passBlockTurnover = resolvePassBlock(state, passer, target, dice, events, blockerId);
    if (checkInterception(state, throwerId, target, dice, events) >= 0) return passBlockTurnover;

    const int passMods = throwRollMods(state, passer, PassRange::QUICK_PASS);
    const int passTarget = agilityRollTarget(passer.stats.agility, passMods);
    int roll = dice.rollD6();
    emitEvent(events, {GameEvent::Type::PASS, throwerId, -1, passer.position, target, passTarget,
                       roll >= passTarget && !isThrowFumble(roll, passMods), roll});
    auto safeThrowKeeps = [&](int r) { return passer.hasSkill(SkillName::SafeThrow) && r != 1 && isThrowFumble(r, passMods); };
    if (!(roll >= passTarget && !isThrowFumble(roll, passMods)) && !safeThrowKeeps(roll)) {
        rerollThrow(state, passer, dice, CoachQuestion::PASS_REROLL, events, roll, passTarget, passMods,
                    /*teamAllowedForEngine=*/true);
    }
    if (safeThrowKeeps(roll)) {
        state.ball = BallState::carried(passer.position, throwerId);
        emitEvent(events, {GameEvent::Type::SKILL_USED, throwerId, -1, {}, {}, static_cast<int>(SkillName::SafeThrow), true});
        return passBlockTurnover;
    }
    if (isThrowFumble(roll, passMods)) {
        resolveBounce(state, passer.position, dice, 0, events);
        return passBlockTurnover;
    }
    const bool accurate = roll >= passTarget;
    Position land = target;
    if (!accurate && scatterOrThrowIn(state, target, dice, events, land)) return passBlockTurnover;
    resolveLanding(state, land, dice, events, accurate);
    return passBlockTurnover;
}

ActionResult resolveHandOff(GameState& state, int giverId, int receiverId,
                            DiceRollerBase& dice, std::vector<GameEvent>* events) {
    Player& giver = state.getPlayer(giverId);
    const Player* rcv = &state.getPlayer(receiverId);

    // Mark the HAND-OFF allowance used, not the pass one (P4/P26, 2026-08-17).
    // CRP gives the hand-off its own once-per-turn declaration.
    state.getTeamState(giver.teamSide).handOffUsedThisTurn = true;
    giver.hasActed = true;

    // Must be adjacent
    if (giver.position.distanceTo(rcv->position) != 1) {
        return ActionResult::fail();
    }

    // Ball must be held by giver
    if (!state.ball.isHeld || state.ball.carrierId != giverId) {
        return ActionResult::turnovr();
    }

    // Animosity (ř. 7796-7811): na 1 míč zůstane (akce propadla, bez turnoveru), nebo kouč přesměruje na sousedního
    // spoluhráče téže rasy.
    receiverId = animosityCheck(state, giver, *rcv, /*handOff=*/true, dice, events);
    if (receiverId < 0) return ActionResult::ok();
    const Player& receiver = state.getPlayer(receiverId);

    // A hand-off left no trace of its own in the log: this function calls
    // resolveCatch and what came out was a bare CATCH, which reads exactly like
    // catching a bounce or a kick-off. So the corpus could not answer "did we
    // hand off at all" -- the check written for the pricing fix counted a
    // HAND_OFF string the engine never emitted and duly reported zero across
    // 3000 games. Declare the action here; the CATCH that follows carries the
    // roll, the same shape as PASS.
    emitEvent(events, {GameEvent::Type::HAND_OFF, giverId, receiverId,
                       giver.position, receiver.position, 0, true});

    // Transfer ball to ground at receiver position
    state.ball = BallState::onGround(receiver.position);

    // Catch with +1 modifier
    if (resolveCatch(state, receiverId, dice, 1, events)) {
        return ActionResult::ok();
    }

    // Failed catch — ball bounces from receiver's position
    if (!state.ball.isHeld) {
        resolveBounce(state, receiver.position, dice, 0, events);
    }

    // If own team caught on bounce, not a turnover
    if (state.ball.isHeld && state.getPlayer(state.ball.carrierId).teamSide == giver.teamSide) {
        return ActionResult::ok();
    }

    return ActionResult::turnovr();
}

} // namespace bb
