#include "bb/kickoff_handler.h"
#include "bb/coach_choice.h"
#include "bb/ball_handler.h"
#include "bb/helpers.h"
#include "bb/injury.h"
#include "bb/turn_handler.h"
#include <algorithm>
#include <cmath>

// SJEDNOCENO 02.10.2026 (F13): do té doby existovaly dvě výkopové cesty — `simpleKickoff`
// (game_simulator.cpp, bez tabulky a bez Kick-Off Return, na ní běžely VŠECHNY hry) a tahle
// (`useFullKickoff`, volaly ji jen testy). Rozdíly a co se s nimi stalo:
// evidence/kickoff_sjednoceni_20261002.md. FAME, roztleskávačky a asistenty engine nemodeluje ⇒ 0.

namespace bb {

// P407 (uživatel 23.12.2026: Kick zdarma opravit) měřidlo výkopů: [0] výkopy, [1] z nich kopající tým měl hráče s Kick
//   na povoleném místě, [2] rozptyl půlen, [3] touchbacky (každé přidělení, i po odrazu). thread_local: počítá i výkopy
//   v simulacích hledání (jako P404) — čisté číslo jen u hráčů bez hledání (greedy) nebo z hry bez MCTS. Čte a nuluje.
static thread_local long g_p407[4] = {};

namespace {

bool inHalfOf(TeamSide side, Position p) {
    return side == TeamSide::HOME ? p.x <= 12 : p.x >= 13;
}

thread_local Position g_manualKickTarget{-1, -1};   // P376

int losXOf(TeamSide side) { return side == TeamSide::HOME ? 12 : 13; }

// D3 = D6 rozpůlená nahoru (1-2 → 1, 3-4 → 2, 5-6 → 3).
int rollD3(DiceRollerBase& dice) { return (dice.rollD6() + 1) / 2; }

// Rovnoměrný náhodný index 0..n-1 (ř. 1250-1257 „select a random player“ — žetony z hrnku).
// Dva D6 = 36 stejně pravděpodobných hodnot, přebytek nad násobkem n se hází znovu.
// OPRAVENO 02.10. — dřív `rollD6() % n`, což pro n = 11 bralo jen prvních šest hráčů.
int randomIndex(DiceRollerBase& dice, int n) {
    if (n <= 1) return 0;
    const int limit = 36 - 36 % n;
    for (;;) {
        const int v = (dice.rollD6() - 1) * 6 + (dice.rollD6() - 1);
        if (v < limit) return v % n;
    }
}

} // anonymous namespace

// Touchback, ř. 281-283: „the receiving coach is awarded a 'touchback' and must give the ball to
// ANY PLAYER IN HIS TEAM“. Kterému, to je volba trenéra: dáváme ho nejhlubšímu stojícímu hráči
// (přednostně se Sure Hands), tedy tomu, kdo je nejdál od LoS a nejméně ohrožený. No Hands míč
// nést nesmí (ř. 8318-8320). Převzato ze `simpleKickoff` — plná cesta dřív dávala míč nejbližšímu
// k místu dopadu, i hráči bez rukou.
std::vector<int> touchbackCandidates(const GameState& state, TeamSide receiving) {
    const int kickLos = losXOf(opponent(receiving));
    std::vector<std::pair<int, int>> scored;   // (klíč AI, id) v pořadí forEachOnPitch
    state.forEachOnPitch(receiving, [&](const Player& p) {
        if (p.state != PlayerState::STANDING || p.hasSkill(SkillName::NoHands)) return;
        scored.emplace_back(std::abs(p.position.x - kickLos) + (p.hasSkill(SkillName::SureHands) ? 100 : 0), p.id);
    });
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<int> ids;
    for (const auto& [score, id] : scored) ids.push_back(id);
    return ids;
}

void awardTouchback(GameState& state, TeamSide receiving, DiceRollerBase& dice,
                    std::vector<GameEvent>* events) {
    ++g_p407[3];   // P407: každý touchback (rozptyl, odraz i Diving Catch — kontrola P407a, nález N3)
    const std::vector<int> cands = touchbackCandidates(state, receiving);
    size_t idx = 0;
    // P385 A4 (uživatel 19.12.2026 „doplň otázky kouči“): dřív volila AI i za kouče-člověka (PHP P372 už ptal).
    if (cands.size() > 1 && coachDecides(receiving)) {
        const int n = static_cast<int>(std::min<size_t>(cands.size(), 30));
        const int a = askCoach(CoachQuestion::TOUCHBACK_PLAYER, -1, -1, n, 1, static_cast<int>((1u << (n + 1)) - 1u));
        if (a > 0) idx = static_cast<size_t>(a - 1);
    }
    Player* pick = cands.empty() ? nullptr : &state.getPlayer(cands[idx]);
    if (pick) {
        state.ball = BallState::carried(pick->position, pick->id);
    } else {
        // Nikdo stojící s rukama: míč na zem doprostřed přijímající poloviny (krajní případ). Leží-li
        // tam hráč, míč se odrazí (ř. 857-858). OPRAVENO 02.10. (review #9) — zůstal ležet pod ním.
        const Position mid{static_cast<int8_t>(receiving == TeamSide::HOME ? 6 : 19), 7};
        state.ball = BallState::onGround(mid);
        if (state.getPlayerAtPosition(mid)) resolveBounce(state, mid, dice, 0, events);
    }
}

namespace {

// Dopad, ř. 274-283: dopad mimo hřiště nebo do kopající poloviny = touchback; na prázdné pole ⇒
// odraz o jedno pole; na hráče ⇒ ten musí chytat (kterýkoli tým; ležící chytat nesmí, ř. 857-858
// ⇒ odraz); i odraz ven nebo do kopající poloviny je touchback (táž věta „scatters or bounces“).
// OPRAVENO 02.10. — plná cesta neměla odraz na prázdné pole a výkop mimo hřiště ořízla na okraj
// (P123); zjednodušená po odrazu ven nejdřív vhazovala z davu. Míč, který dopadl na kopajícího
// nebo ležícího, zůstal v obou cestách ležet pod ním.
void landBall(GameState& state, TeamSide receiving, Position at, DiceRollerBase& dice,
              std::vector<GameEvent>* events) {
    bool bounced = false;
    for (int guard = 0; guard < 200; ++guard) {   // jen pojistka proti nekonečnému řetězu
        if (!at.isOnPitch() || !inHalfOf(receiving, at)) {
            awardTouchback(state, receiving, dice, events);
            return;
        }
        Player* p = state.getPlayerAtPosition(at);
        // P223: Diving Catch i u výkopu (ř. 8065-8066). Hráč chytá "as if it had landed in his own
        // square" (ř. 8068) ⇒ míč „dopadne“ na jeho pole: v kopající polovině (kopající na lajně) je
        // to touchback, jinak tam chytá a neúspěch odskočí z jeho pole. Odraz (`bounced`) se nechytá.
        if (!p && !bounced) {
            // OPRAVENO 20.10.2026 (uživatel: „proč by automaticky volil použití diving catch, ať je
            //   touchback — tyto skilly nejsou povinné“): Diving Catch je volba („can attempt“, ř. 8065).
            //   Kopající hráč v kopající polovině by skokem dal soupeři touchback ⇒ AI sama neskočí, míč dopadne
            //   normálně (do P239 neskočila nikdy). Přijímající v kopající polovině (Quick Snap) skočí.
            // Uživatel 30.10.2026: v živé partii se ptá kouče hráče, i kopajícího; víc kandidátů (ř. 8069-8071)
            // a pořadí stran řeší `divingCatchAttempt` (na tahu je tu přijímající).
            // P239a (uživatel 2.11.2026): kopající AI na lajně skočí, PRÁVĚ KDYŽ už skáče přijímající — dva
            //   pokusy ⇒ nechytá nikdo (ř. 8069-8071), touchback nevznikne, soupeř přijde o jisté chytání.
            const int diver = divingCatchAttempt(state, at, [&](const Player& d, bool othersAttempting) {
                return d.teamSide == receiving || inHalfOf(receiving, d.position) || othersAttempting;
            });
            if (diver >= 0) {
                const Position from = state.getPlayer(diver).position;
                emitEvent(events, {GameEvent::Type::SKILL_USED, diver, -1, at, from,
                                  static_cast<int>(SkillName::DivingCatch), true});
                at = from;
                continue;
            }
        }
        // Míč na zem DŘÍV, než ho kdo chytá — resolveCatch při neúspěchu míčem nehýbe (11.08.).
        state.ball = BallState::onGround(at);
        if (!p && bounced) return;                  // po odrazu na prázdné pole zůstane ležet
        if (p && p->state == PlayerState::STANDING && resolveCatch(state, p->id, dice, 0, events)) return;
        const int d8 = dice.rollD8();
        const Position off = scatterDirection(d8);
        const Position next{static_cast<int8_t>(at.x + off.x), static_cast<int8_t>(at.y + off.y)};
        emitEvent(events, {GameEvent::Type::BALL_BOUNCE, -1, -1, at, next, d8, true});
        at = next;
        bounced = true;
    }
}

// Kick-Off Return, BB2016 ř. 8249-8256. OPRAVENO 01.10.2026 (P122): pohyb byl až PO výkopové tabulce
// a bez kontroly lajny a tacklezón. Pravidlo: hráč přijímajícího týmu, který NENÍ na lajně (LoS) ani
// v soupeřově tacklezóně, se po rozptylu míče a PŘED hodem na tabulku posune až o 3 pole; jen jeden
// hráč na výkop; ne při touchbacku; nesmí přejít do soupeřovy poloviny. AI: použije ho hráč nejblíž míči.
void resolveKickOffReturn(GameState& state, TeamSide receiving, Position ballPos,
                          std::vector<GameEvent>* events) {
    const std::vector<int> cand = kickoffReturnCandidates(state, receiving, ballPos);
    if (cand.empty()) return;

    auto move = [&](int id, Position to) {
        Player& p = state.getPlayer(id);
        const Position from = p.position;
        p.position = to;
        if (to != from) {
            emitEvent(events, {GameEvent::Type::SKILL_USED, id, -1, from, to,
                               static_cast<int>(SkillName::KickOffReturn), true});
        }
    };

    // Review 16.10.: odpovědi 0..n jako bity masky. Dřív `(1 << (n + 1)) - 1` v int — při stropu
    // n = 30 je 1 << 31 přetečení (nedefinované chování); bez znaménka vyjde 0x7FFFFFFF.
    auto answerMask = [](int n) { return static_cast<int>((1u << (n + 1)) - 1u); };
    // P200 (1), 14.10.2026: v živé partii volí kouč přijímajících -- KDO (při víc oprávněných;
    // uživatel 14.10.) a KAM; jen jeden hráč za výkop.
    if (coachDecides(receiving)) {
        const int code = ballPos.x * 100 + ballPos.y;
        int id = cand.front();
        if (cand.size() > 1) {
            const int n = static_cast<int>(cand.size());
            const int a = askCoach(CoachQuestion::KICKOFF_RETURN_PLAYER, -1, -1, n, code, answerMask(n));
            if (a == 0) return;
            id = cand[a - 1];
        }
        const std::vector<Position> sq = kickoffReturnSquares(state, id, ballPos);
        const int n = static_cast<int>(sq.size());
        const int a = askCoach(CoachQuestion::KICKOFF_RETURN, id, -1, n, code, answerMask(n));
        if (a > 0) move(id, sq[a - 1]);
        return;
    }

    // AI: nejbližší kandidát, nejlepší pole, jen když je lepší než stát.
    const int id = cand.front();
    const Player& p = state.getPlayer(id);
    const std::vector<Position> sq = kickoffReturnSquares(state, id, ballPos);
    auto key = [&](Position q) { return q.distanceTo(ballPos) * 2 + (countTacklezones(state, q, receiving) > 0 ? 1 : 0); };
    if (key(sq.front()) < key(p.position)) move(id, sq.front());
}

// Riot, ř. 1284-1296. OPRAVENO 02.10. (Ž3) — dřív se hýbala jen značka přijímajícího, bez D6.
// `turnNumber` přijímajícího je po výkopu číslo kola, které právě začíná ⇒ jeho značka (odehraná
// kola) je o jedna menší. Kopající má v `turnNumber` odehraná kola.
void resolveRiot(GameState& state, TeamSide receiving, DiceRollerBase& dice) {
    TeamState& recv = state.getTeamState(receiving);
    TeamState& kick = state.getTeamState(opponent(receiving));
    const int recvMarker = recv.turnNumber - 1;
    int shift;
    if (recvMarker == 7) shift = -1;            // „on turn 7 … both teams move their turn marker back“
    else if (recvMarker == 0) shift = +1;       // „not yet taken a turn … moved forward one space“
    else shift = (dice.rollD6() <= 3) ? +1 : -1; // „On a 1-3 … forward … On a 4-6 … back“
    recv.turnNumber += shift;
    kick.turnNumber = std::max(0, kick.turnNumber + shift);
}

// Cheering Fans (ř. 1309-1314) a Brilliant Coaching (ř. 1321-1326): D3 + FAME + roztleskávačky /
// asistenti (vše 0), vyšší dostane přehoz, při remíze OBA. OPRAVENO 02.10. (Ž4, P90) — dřív D6 a
// při remíze nikdo.
// FAME (ř. 1228-1236): fanoušky engine nevede ⇒ základ 0. P321 — Fan Favourite (ř. 8107-8112): „for each player with
// Fan Favourite on the pitch your team receives an additional +1 FAME modifier for any Kick-Off table results, but not
// for the Winnings roll“. Vzor PHP KickoffResolver::fame.
int fame(const GameState& state, TeamSide side) {
    int f = 0;
    state.forEachOnPitch(side, [&](const Player& p) { if (p.hasSkill(SkillName::FanFavourite)) ++f; });
    return f;
}

void resolveRerollContest(GameState& state, DiceRollerBase& dice, bool brilliantCoaching) {
    // P287: vyhozený hlavní trenér −1 na Brilliant Coaching (ř. 1097-1099); P321: + FAME
    const int home = rollD3(dice) + fame(state, TeamSide::HOME) -
                     (brilliantCoaching && state.homeTeam.headCoachEjected ? 1 : 0);
    const int away = rollD3(dice) + fame(state, TeamSide::AWAY) -
                     (brilliantCoaching && state.awayTeam.headCoachEjected ? 1 : 0);
    if (home >= away) state.homeTeam.rerolls++;
    if (away >= home) state.awayTeam.rerolls++;
}

// High Kick, ř. 1302-1308: „Any one player on the receiving team who is not in an opposing player's
// tackle zone may be moved into the square where the ball will land … as long as the square is
// unoccupied.“ OPRAVENO 02.10. (Ž5) — dřív nejbližší stojící bez ohledu na tacklezóny.
// Volba AI: nejlepší chytač (Catch, pak AG), pak nejbližší; No Hands ne.
void resolveHighKick(GameState& state, TeamSide receiving, Position landing) {
    if (!landing.isOnPitch() || !inHalfOf(receiving, landing) || state.getPlayerAtPosition(landing)) return;
    int bestId = -1;
    int bestScore = -1;
    state.forEachOnPitch(receiving, [&](const Player& p) {
        if (p.state != PlayerState::STANDING || p.hasSkill(SkillName::NoHands)) return;
        if (countTacklezones(state, p.position, receiving) > 0) return;
        const int score = (p.hasSkill(SkillName::Catch) ? 1000 : 0) + p.stats.agility * 100 +
                          (99 - p.position.distanceTo(landing));
        if (score > bestScore) { bestScore = score; bestId = p.id; }
    });
    if (bestId >= 0) state.getPlayer(bestId).position = landing;
}

// Quick Snap!, ř. 1327-1333: „All of the players on the receiving team are allowed to move one
// square. This is a free move and may be made into any adjacent empty square, ignoring tackle zones.
// It may be used to enter the opposing half of the pitch.“ OPRAVENO 02.10. (Ž6) — dřív se všichni
// šoupli ke středu VLASTNÍ lajny. Volba AI: hráči mimo LoS udělají krok k místu dopadu (nejbližší
// napřed, ať si nepřekážejí); lajna drží.
void resolveQuickSnap(GameState& state, TeamSide receiving, Position landing) {
    const int losX = losXOf(receiving);
    std::vector<int> ids;
    state.forEachOnPitch(receiving, [&](const Player& p) {
        if (p.state == PlayerState::STANDING && p.position.x != losX) ids.push_back(p.id);
    });
    std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) {
        return state.getPlayer(a).position.distanceTo(landing) < state.getPlayer(b).position.distanceTo(landing);
    });
    for (int id : ids) {
        Player& p = state.getPlayer(id);
        Position best = p.position;
        int bestD = p.position.distanceTo(landing);
        for (const Position& q : p.position.getAdjacent()) {
            if (!q.isOnPitch() || state.getPlayerAtPosition(q)) continue;
            const int d = q.distanceTo(landing);
            if (d < bestD) { bestD = d; best = q; }
        }
        p.position = best;
    }
}

// Blitz!, ř. 1334-1341: „The kicking team receives a free 'bonus' turn: however, players that are in
// an enemy tackle zone at the beginning of this free turn may not perform an Action. The kicking team
// may use team re-rolls during a Blitz. If any player suffers a turnover then the bonus turn ends.“
// OPRAVENO 02.10. (Ž1) — dřív se kopající jen šoupli o pole k LoS. Kolo hraje politika jako každé
// jiné; tady se jen otevře. Konec kola: `resolveEndTurn` → `executeAction` → `resolveKickoffLanding`.
void openBlitzTurn(GameState& state, TeamSide kicking, Position landing) {
    state.kickoffBallInAir = true;
    state.kickoffLanding = landing;
    state.ball = BallState::offPitch();
    state.activeTeam = kicking;
    state.getTeamState(kicking).resetForNewTurn();
    state.resetPlayersForNewTurn(kicking);
    state.forEachOnPitch(kicking, [&](const Player& p) {
        if (countTacklezones(state, p.position, kicking) > 0) state.getPlayer(p.id).hasActed = true;
    });
}

// Throw a Rock, ř. 1342-1350: D6 + FAME každý; fanoušci vyššího hodí na SOUPEŘE, remíza ⇒ na oba;
// náhodný hráč na hřišti; hod na zranění bez brnění. OPRAVENO 02.10. (Ž2) — dřív stun náhodného
// stojícího v KAŽDÉM týmu, bez souboje a bez hodu na zranění.
void resolveThrowARock(GameState& state, DiceRollerBase& dice, std::vector<GameEvent>* events) {
    const int home = dice.rollD6() + fame(state, TeamSide::HOME);   // P321: + FAME
    const int away = dice.rollD6() + fame(state, TeamSide::AWAY);
    std::vector<TeamSide> hit;
    if (home >= away) hit.push_back(TeamSide::AWAY);   // domácí fanoušci házeli na hosty
    if (away >= home) hit.push_back(TeamSide::HOME);
    for (TeamSide side : hit) {
        std::vector<int> onPitch;
        state.forEachOnPitch(side, [&](const Player& p) { onPitch.push_back(p.id); });
        if (onPitch.empty()) continue;
        const int victim = onPitch[randomIndex(dice, static_cast<int>(onPitch.size()))];
        resolveInjuryRoll(state, victim, dice, InjuryContext{}, events);
    }
}

// Pitch Invasion, ř. 1351-1356: D6 + FAME za každého soupeřova hráče NA HŘIŠTI; 6+ ⇒ Stunned,
// Ball & Chain ⇒ KO; 1 nikdy. OPRAVENO 02.10. (Ž7) — dřív jen za stojící a Ball & Chain jako ostatní.
void resolvePitchInvasion(GameState& state, DiceRollerBase& dice, std::vector<GameEvent>* events) {
    // P321: hází kouč SOUPEŘE hráče a přičte svou FAME; „a roll of 1 before adding FAME will always have no effect“
    const int fameOf[2] = {fame(state, TeamSide::HOME), fame(state, TeamSide::AWAY)};
    for (auto& p : state.players) {
        if (!p.isOnPitch()) continue;
        const int roll = dice.rollD6();
        const int f = fameOf[p.teamSide == TeamSide::HOME ? 1 : 0];
        if (roll == 1 || roll + f < 6) continue;
        emitEvent(events, {GameEvent::Type::KNOCKED_DOWN, p.id, -1, p.position, {}, roll, false});
        if (p.hasSkill(SkillName::BallAndChain)) {
            p.setState(PlayerState::KO);
            p.position = {-1, -1};
        } else {
            p.setState(PlayerState::STUNNED);
            p.stunnedThisTurn = true;   // jako injury.cpp (ř. 707); review #8 — dřív chyběl
        }
    }
}

} // anonymous namespace

// Výkopová tabulka, ř. 1265-1356. `landing` je místo, kam míč dopadne (Changing Weather ho může
// posunout). Vrací true, když padl Blitz! (pak dopad čeká na konec bonusového kola).
// P321: mimo anonymní namespace, aby šel výsledek tabulky testovat přímo (Fan Favourite).
bool resolveKickoffEvent(GameState& state, KickoffEvent event, TeamSide receiving, Position& landing,
                         DiceRollerBase& dice, std::vector<GameEvent>* events) {
    switch (event) {
        case KickoffEvent::GET_THE_REF:
            // ř. 1270-1282: „Each team receives 1 additional Bribe“ (P287, 10.11.2026; dřív bez účinku).
            state.homeTeam.bribes++;
            state.awayTeam.bribes++;
            return false;
        case KickoffEvent::RIOT:
            resolveRiot(state, receiving, dice);
            return false;
        case KickoffEvent::PERFECT_DEFENCE:
            // ř. 1297-1301: kopající „may reorganize“ — volba; AI nepřestavuje (legální).
            return false;
        case KickoffEvent::HIGH_KICK:
            resolveHighKick(state, receiving, landing);
            return false;
        case KickoffEvent::CHEERING:
            resolveRerollContest(state, dice, /*brilliantCoaching=*/false);
            return false;
        case KickoffEvent::BRILLIANT_COACHING:
            resolveRerollContest(state, dice, /*brilliantCoaching=*/true);
            return false;
        case KickoffEvent::CHANGING_WEATHER: {
            const int weatherRoll = dice.roll2D6();
            state.weather = weatherFromRoll(weatherRoll);
            emitEvent(events, {GameEvent::Type::WEATHER_CHANGE, -1, -1, {}, {}, weatherRoll, true});
            // ř. 1318-1320: „Nice“ ⇒ poryv rozptýlí míč před dopadem o jedno pole. OPRAVENO 02.10. (P91).
            // Jen míč, který ještě míří na hřiště do přijímající poloviny: FAQ ř. 9315-9317 „any event
            // that causes the ball to go out of bounds or over the line of scrimmage during a kick-off
            // results in a touchback“. OPRAVENO 02.10. (review #2) — poryv vracel míč zpoza autu/LoS.
            if (state.weather == Weather::NICE && landing.isOnPitch() && inHalfOf(receiving, landing)) {
                const Position off = scatterDirection(dice.rollD8());
                landing = {static_cast<int8_t>(landing.x + off.x), static_cast<int8_t>(landing.y + off.y)};
            }
            return false;
        }
        case KickoffEvent::QUICK_SNAP:
            resolveQuickSnap(state, receiving, landing);
            return false;
        case KickoffEvent::BLITZ:
            openBlitzTurn(state, opponent(receiving), landing);
            return true;
        case KickoffEvent::THROW_A_ROCK:
            resolveThrowARock(state, dice, events);
            return false;
        case KickoffEvent::PITCH_INVASION:
            resolvePitchInvasion(state, dice, events);
            return false;
    }
    return false;
}

void takeP407Kickoffs(long* out4) { for (int i = 0; i < 4; ++i) { out4[i] = g_p407[i]; g_p407[i] = 0; } }

namespace {

// Kick, ř. 8205-8213: hráč nastavený mimo lajnu a křídla smí rozptyl výkopu půlit (dolů).
// OPRAVENO 12.12.2026 (P361, nalezeno při mutačních testech PHP) — podmínku „may not be set up in either
// wide zone or on the line of scrimmage“ (ř. 8207-8209) komentář uváděl, kód ji nekontroloval: Kick
// platil i z lajny a z křídla. PHP to mělo správně.
bool hasKickPlayer(const GameState& state, TeamSide kickingTeam) {
    bool found = false;
    state.forEachOnPitch(kickingTeam, [&](const Player& p) {
        if (p.state == PlayerState::STANDING && p.hasSkill(SkillName::Kick) && !p.position.isInWideZone() &&
            p.position.x != losXOf(kickingTeam))
            found = true;
    });
    return found;
}

// Dopad + začátek kola přijímajících. Reset kola přijímajících až TEĎ, ne před tabulkou: hráč
// omráčený při výkopu (Pitch Invasion, Throw a Rock, Blitz!) je omráčen mimo jejich kolo, takže
// lícem nahoru se otočí na konci jejich PRVNÍHO kola (ř. 703-708). OPRAVENO 02.10. — dřív mu
// `stunnedThisTurn` zůstal a ležel o kolo déle.
void finishKickoff(GameState& state, Position landing, DiceRollerBase& dice,
                   std::vector<GameEvent>* events) {
    const TeamSide receiving = opponent(state.kickingTeam);
    state.activeTeam = receiving;
    landBall(state, receiving, landing, dice, events);
    // Po Blitz! může míč chytit kopající hráč v koncové zóně přijímajících ⇒ TD kopajících mimo
    // jejich kolo: značku posouvají oni (ř. 997-1004, „Scoring in the opponent's turn“) a přijímající
    // své kolo nezačal (resolveKickoff mu ho už připsal) ⇒ vrátit. Skóre a fázi TD řeší `executeAction`.
    // OPRAVENO 02.10. (review #4) — dřív kolo propadlo přijímajícímu a kopající značku neposunul.
    if (checkTouchdown(state) && state.getPlayer(state.ball.carrierId).teamSide == state.kickingTeam) {
        state.getTeamState(state.kickingTeam).turnNumber++;
        state.getTeamState(receiving).turnNumber--;
    }
    state.getTeamState(receiving).resetForNewTurn();
    state.resetPlayersForNewTurn(receiving);
    state.phase = GamePhase::PLAY;
}

} // anonymous namespace

std::vector<int> kickoffReturnCandidates(const GameState& state, TeamSide receiving, Position ballPos) {
    const int losX = losXOf(receiving);
    std::vector<std::pair<int, int>> cand;   // (vzdálenost, id) v pořadí hřiště
    state.forEachOnPitch(receiving, [&](const Player& p) {
        if (p.state != PlayerState::STANDING || !p.canUseSkill(SkillName::KickOffReturn)) return;
        if (p.position.x == losX) return;                                   // na lajně ne
        if (countTacklezones(state, p.position, receiving) > 0) return;     // v soupeřově zóně ne
        if (kickoffReturnSquares(state, p.id, ballPos).empty()) return;     // nemá kam
        cand.push_back({p.position.distanceTo(ballPos), p.id});
    });
    std::stable_sort(cand.begin(), cand.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<int> out;
    for (const auto& c : cand) if (out.size() < 30) out.push_back(c.second);
    return out;
}

std::vector<Position> kickoffReturnSquares(const GameState& state, int playerId, Position ballPos) {
    // Pohyb během výkopu bez uhýbání (uživatel 02.10., review #7): z pole v soupeřově tacklezóně se
    // NEODCHÁZÍ (vstoupit smí, pak stojí). Prohledání do šířky, nejvýš 3 kroky (ř. 8252).
    const Player& p = state.getPlayer(playerId);
    const TeamSide receiving = p.teamSide;
    const Position from = p.position;
    auto inTz = [&](Position q) { return countTacklezones(state, q, receiving) > 0; };
    bool seen[Position::PITCH_WIDTH][Position::PITCH_HEIGHT] = {};
    seen[from.x][from.y] = true;
    std::vector<Position> frontier{from}, found;
    for (int step = 0; step < 3; ++step) {
        std::vector<Position> next;
        for (const Position& at : frontier) {
            if (at != from && inTz(at)) continue;                 // z tacklezóny dál nejde
            for (const Position& q : at.getAdjacent()) {
                if (!q.isOnPitch() || !inHalfOf(receiving, q) || seen[q.x][q.y] ||
                    state.getPlayerAtPosition(q) != nullptr) continue;
                seen[q.x][q.y] = true;
                next.push_back(q);
                found.push_back(q);
            }
        }
        frontier = std::move(next);
    }
    // nejblíž míči, pak mimo tacklezóny; při shodě dřív nalezené (méně kroků)
    auto key = [&](Position q) { return q.distanceTo(ballPos) * 2 + (inTz(q) ? 1 : 0); };
    std::stable_sort(found.begin(), found.end(), [&](Position a, Position b) { return key(a) < key(b); });
    if (found.size() > 30) found.resize(30);   // otázka kouče: odpověď je bit masky (askCoach 0..30)
    return found;
}

bool receivingTeamHasATurnLeft(const GameState& state) {
    return state.getTeamState(opponent(state.kickingTeam)).turnNumber < 8;
}

void resolveKickoff(GameState& state, DiceRollerBase& dice, std::vector<GameEvent>* events) {
    // P407c, kontrola N1: pole zadané předem se spotřebuje HNED — dřív až u volby cíle, takže výkop bez kola přijímajících
    //   (předčasný návrat níž) ho nechal dalšímu výkopu (od P407c i výkopu AI).
    const Position manualTarget = g_manualKickTarget;
    g_manualKickTarget = Position{-1, -1};
    KickoffScope kickoffScope(state);
    const TeamSide receiving = opponent(state.kickingTeam);
    state.activeTeam = receiving;
    state.kickoffBallInAir = false;

    // Advance to the receiving team's NEXT turn (2026-07-10 fix: do not
    // reset turnNumber here -- at a true half boundary setupHalf() already
    // zeroed both teams' turnNumber before doKickoff() runs, so ++ still
    // yields 1; after a post-TD kickoff mid-half, setupDrive() deliberately
    // PRESERVES turnNumber (676bb50), and this function used to stomp that
    // right back to 0/1, silently reviving the "every TD grants a fresh
    // 8-turn clock" bug the 676bb50 fix was meant to close. The kicking
    // team's own turnNumber is left untouched -- it's advanced by the
    // normal turn-end flow, not by kickoff.
    const bool hasATurnLeft = receivingTeamHasATurnLeft(state);
    TeamState& recvTeam = state.getTeamState(receiving);
    recvTeam.turnNumber++;

    // ř. 1033-1035: „Play stops when both coaches have had eight turns each.“ Přijímajícímu nezbylo
    // kolo ⇒ výkop se nekoná, poločas končí (smyčka hry to pozná z checkHalfOver). OPRAVENO 02.10. —
    // dřív se kopalo i házelo na tabulku (Blitz!, kámen, invaze) a teprve pak poločas skončil.
    if (!hasATurnLeft) {
        state.phase = GamePhase::PLAY;
        return;
    }

    // Kick target: short vs fast, deep vs slow/mixed
    int kickX = (state.receiverSpeed == RosterSpeed::FAST)
                    ? ((state.kickingTeam == TeamSide::HOME) ? 18 : 7)
                    : ((state.kickingTeam == TeamSide::HOME) ? 22 : 3);
    int kickY = 7;
    // P407c (T5.13c, uživatel 24.08.: „kopat tak, ať není touchback“): s hráčem s Kick (rozptyl nejvýš 3) cíl aspoň 5 polí
    //   od zadní lajny přijímajících — vyloučí cestu 3 rozptyl + 1 poryv Changing Weather + 1 odraz; dřív hluboký kop 3 pole
    //   od ní a po rozptylu 3 a odrazu ven touchback. Zbývá řetěz odrazů z obsazených polí (kontrola: 9 z 336 000 výkopů
    //   s Kick, ≈ 3·10⁻⁵, všechny u krátkého kopu proti rychlým). Krátký kop (7 / 18) má od poloviny 5 polí i dnes. PHP chooseKickTarget totéž.
    if (hasKickPlayer(state, state.kickingTeam) && state.receiverSpeed != RosterSpeed::FAST)
        kickX = (state.kickingTeam == TeamSide::HOME) ? 20 : 5;
    // P376 (uživatel 15.12.2026 „2 ano“): ř. 261-264 „the coach of the kicking team places the ball in any square in the
    //   opponent's half of the pitch, including the opponent's End Zone“ — dřív pole volil engine i za kouče. V živé
    //   partii pole zadá kouč předem (`setManualKickTarget`); bez něj otázka KICK_TARGET (0 = pole enginu).
    //   P407c: pole zadané předem platí i za AI (ve hře ho za AI nikdo nezadá; testy mechaniky dopadu si jím drží cíl).
    {
        const Position want = manualTarget;
        if (want.isOnPitch() && inHalfOf(receiving, want)) {
            kickX = want.x;
            kickY = want.y;
        } else if (coachDecides(state.kickingTeam)) {
            askCoach(CoachQuestion::KICK_TARGET, -1, -1, 0, kickX * 100 + kickY, 1);
        }
    }

    // Scatter: D6 for distance, D8 for direction
    const int distRoll = dice.rollD6();
    int dist = distRoll;
    const int dirRoll = dice.rollD8();
    const Position scatter = scatterDirection(dirRoll);
    // Kick skill, BB2016 l. 8211-8213: "you may choose to halve the number of
    // squares that the ball scatters on kick-off, ROUNDING ANY FRACTIONS DOWN
    // (i.e., 1 = 0, 2-3 = 1, 4-5 = 2, 6 = 3)". Do 24.08.2026 se zaokrouhlovalo
    // NAHORU, takze u tri hodu ze sesti (1, 3, 5) mic uletel o pole dal, nez ma.
    // OPRAVENO 14.12.2026 (uživatel „bb nachystej všech 5 bodů … jako volitelné“): „may choose“ — dřív vždy. Kouč
    // kopajících volí po hodu rozptylu (USE_KICK, zná obě místa dopadu); AI půlí. PHP `KickoffResolver` totéž.
    ++g_p407[0];
    if (hasKickPlayer(state, state.kickingTeam)) {
        ++g_p407[1];
        const auto at = [&](int d) { return kickX * 100 + scatter.x * d * 100 + kickY + scatter.y * d; };
        const bool halve = !coachDecides(state.kickingTeam) ||
                           askCoach(CoachQuestion::USE_KICK, -1, at(distRoll), distRoll, at(distRoll / 2), 3) ==
                               CoachAnswer::TEAM;
        if (halve) dist = distRoll / 2;
        if (halve) ++g_p407[2];
    }
    // P123 (OPRAVENO 02.10.): žádný `clamp` — míč mimo hřiště je touchback (landBall), ne okraj.
    Position landing{static_cast<int8_t>(kickX + scatter.x * dist), static_cast<int8_t>(kickY + scatter.y * dist)};
    // Míč letí: na zem přijde až při dopadu (ř. 1242-1248).
    state.ball = BallState::offPitch();

    // P200 (14.10.2026): `from` = kam se mířilo, `roll` = rozptyl po Kicku, die1 / die2 = D6 / D8.
    emitEvent(events, {GameEvent::Type::KICKOFF, -1, -1,
                       {static_cast<int8_t>(kickX), static_cast<int8_t>(kickY)}, landing, dist, true,
                       distRoll, dirRoll});

    // Kick-Off Return PŘED výkopovou tabulkou (P122); „may not be used for a touchback kick-off“.
    if (landing.isOnPitch() && inHalfOf(receiving, landing))
        resolveKickOffReturn(state, receiving, landing, events);

    const int kickoffRoll = dice.roll2D6();
    const KickoffEvent koEvent = kickoffEventFromRoll(std::clamp(kickoffRoll, 2, 12));
    emitEvent(events, {GameEvent::Type::KICKOFF_TABLE, -1, static_cast<int>(koEvent), {}, {},
                       kickoffRoll, true});
    if (resolveKickoffEvent(state, koEvent, receiving, landing, dice, events)) {
        state.phase = GamePhase::PLAY;       // Blitz!: na tahu kopající, míč ve vzduchu
        return;
    }

    // Počasí se po výkopu NEHÁZÍ (P66, 29.09.2026): platí počasí zápasu
    // (rollMatchWeather, l. 2571-2573) a mění ho jen CHANGING_WEATHER výš.
    finishKickoff(state, landing, dice, events);
}

void resolveKickoffLanding(GameState& state, DiceRollerBase& dice, std::vector<GameEvent>* events) {
    KickoffScope kickoffScope(state);      // chytání při dopadu bez týmového přehozu (ř. 1261-1263)
    state.kickoffBallInAir = false;
    finishKickoff(state, state.kickoffLanding, dice, events);
}

void setManualKickTarget(Position p) { g_manualKickTarget = p; }
Position manualKickTarget() { return g_manualKickTarget; }

} // namespace bb
