#include "bb/macro_actions.h"
#include "bb/game_simulator.h"
#include "bb/block_handler.h"
#include <array>
#include <set>
#include "bb/cage_advance.h"
#include "bb/action_resolver.h"
#include "bb/ball_handler.h"
#include "bb/kickoff_handler.h"
#include "bb/helpers.h"
#include "bb/turn_handler.h"
#include <algorithm>
#include <vector>

namespace bb {

namespace {

// Standard formation positions relative to LOS
// Home: facing right (scores at x=25), LOS at x=12
// Away: facing left (scores at x=0), LOS at x=13

struct FormationPos { int8_t dx; int8_t y; };

// 4 on LOS, 4 in second row, 3 in backfield = 11 players
constexpr FormationPos HOME_FORMATION[11] = {
    // LOS (4 players at x=12)
    {0, 5}, {0, 6}, {0, 7}, {0, 8},
    // Second row (4 players at x=11)
    {-1, 4}, {-1, 6}, {-1, 8}, {-1, 10},
    // Backfield (3 players at x=9)
    {-3, 3}, {-3, 7}, {-3, 11},
};

constexpr FormationPos AWAY_FORMATION[11] = {
    // LOS (4 players at x=13)
    {0, 5}, {0, 6}, {0, 7}, {0, 8},
    // Second row (4 players at x=14)
    {1, 4}, {1, 6}, {1, 8}, {1, 10},
    // Backfield (3 players at x=16)
    {3, 3}, {3, 7}, {3, 11},
};

// Defensive formation for kicking team: 2-deep columns (P..P..P pattern)
// 3 columns at y=4,7,10 — each 3 deep (LOS + 2 behind) — 2 sq gaps between
// 2 deep safeties covering the gaps
constexpr FormationPos HOME_DEFENSIVE_FORMATION[11] = {
    // 3 on LOS (x=12, wide spread)
    {0, 4}, {0, 7}, {0, 10},
    // 3 column fronts (x=11, behind LOS)
    {-1, 4}, {-1, 7}, {-1, 10},
    // 3 column backs (x=10, behind fronts)
    {-2, 4}, {-2, 7}, {-2, 10},
    // 2 deep safeties (x=7, covering gaps)
    {-5, 5}, {-5, 9},
};

constexpr FormationPos AWAY_DEFENSIVE_FORMATION[11] = {
    // 3 on LOS (x=13, wide spread)
    {0, 4}, {0, 7}, {0, 10},
    // 3 column fronts (x=14, behind LOS)
    {1, 4}, {1, 7}, {1, 10},
    // 3 column backs (x=15, behind fronts)
    {2, 4}, {2, 7}, {2, 10},
    // 2 deep safeties (x=18, covering gaps)
    {5, 5}, {5, 9},
};

// Pressure formation vs fast teams: compact, more players near LOS
// 3 LOS + 4 contain line (dx=-1/+1) + 3 second row (dx=-2/+2) + 1 sweeper (dx=-4/+4)
constexpr FormationPos HOME_PRESSURE_FORMATION[11] = {
    // 3 on LOS (x=12)
    {0, 4}, {0, 7}, {0, 10},
    // 4 contain line (x=11, filling gaps)
    {-1, 3}, {-1, 6}, {-1, 8}, {-1, 11},
    // 3 second row (x=10)
    {-2, 5}, {-2, 7}, {-2, 9},
    // 1 sweeper — P407b: kopáč s Kick ze soupisky, je-li (x=8)
    {-4, 7},
};

constexpr FormationPos AWAY_PRESSURE_FORMATION[11] = {
    // 3 on LOS (x=13)
    {0, 4}, {0, 7}, {0, 10},
    // 4 contain line (x=14)
    {1, 3}, {1, 6}, {1, 8}, {1, 11},
    // 3 second row (x=15)
    {2, 5}, {2, 7}, {2, 9},
    // 1 sweeper — P407b: kopáč s Kick ze soupisky, je-li (x=17)
    {4, 7},
};

// Deep receiver formation for receiving team: better ball pickup
// 4 LOS + 4 second row + 2 mid backfield + 1 deep receiver (specialist in slot 10)
constexpr FormationPos HOME_DEEP_RECEIVER_FORMATION[11] = {
    // 4 on LOS (x=12)
    {0, 5}, {0, 6}, {0, 7}, {0, 8},
    // 4 second row (x=11)
    {-1, 4}, {-1, 6}, {-1, 8}, {-1, 10},
    // 2 mid backfield (x=9)
    {-3, 5}, {-3, 9},
    // 1 deep receiver (x=7, slot 10 = specialist)
    {-5, 7},
};

constexpr FormationPos AWAY_DEEP_RECEIVER_FORMATION[11] = {
    // 4 on LOS (x=13)
    {0, 5}, {0, 6}, {0, 7}, {0, 8},
    // 4 second row (x=14)
    {1, 4}, {1, 6}, {1, 8}, {1, 10},
    // 2 mid backfield (x=16)
    {3, 5}, {3, 9},
    // 1 deep receiver (x=18, slot 10 = specialist)
    {5, 7},
};

// Build a squad: assign identity to every slot, then put the eleven
// available starters on the pitch. Package G, layer 2 (2026-08-10): slots
// 0..10 keep exactly the identities they had before substitutes existed, so
// the starting eleven is unchanged; the remaining SQUAD_SIZE-11 slots are the
// BENCH, drawn as linemen, and they take the formation places vacated by
// anyone KO'd or hurt. That keeps the shape intact instead of leaving a hole,
// which is what layer 1 alone did.
//
// resetHalfState: true at true half boundaries (game start, half-time) -- resets the
// turn clock and reroll allowance. false for a post-touchdown drive restart, which
// only re-places players/ball and must NOT grant a fresh 8-turn clock or reroll pool.
void buildTeam(GameState& state, TeamSide side, const TeamRoster& roster,
               const FormationPos formation[11], bool resetHalfState, bool kicking) {
    const int baseLOS = (side == TeamSide::HOME) ? 12 : 13;
    constexpr int SQUAD = GameState::SQUAD_SIZE;
    constexpr int STARTERS = GameState::STARTERS;

    // --- 1. Which template does each slot get? -------------------------
    // Specialists fill the back of the starting eleven (backfield/second
    // row), exactly as before; everything else, bench included, is a lineman.
    int templateOf[SQUAD];
    for (int i = 0; i < SQUAD; ++i) templateOf[i] = 0;
    {
        // P407d (uživatel 23.12.2026: „doom divera na lavičku“): řádek s `bench` jedenáctku nezačíná, sedí na lavičce
        //   místo řádku 0. Ostatní řádky beze změny (přebytek nad jedenáctku se dál zahazuje — kontrola P407d, M1).
        int specSlot = STARTERS - 1;   // start filling from the backfield
        int benchSlot = STARTERS;
        for (int t = 1; t < roster.positionalCount; ++t) {
            const PlayerTemplate& tpl = roster.positionals[t];
            int qty = std::min((int)tpl.quantity, STARTERS);
            for (int q = 0; q < qty; ++q) {
                if (tpl.bench) {
                    if (benchSlot < SQUAD) templateOf[benchSlot++] = t;
                } else if (specSlot >= 0) {
                    templateOf[specSlot--] = t;
                }
            }
        }
    }

    // --- 1b. Kick-Off Return for ONE player (user 02.10.2026, rules l. 8249-8256):
    // the thrower; a roster without one (Dwarf) gives it to its Sure Hands Runner.
    int korSlot = -1;
    for (SkillName key : {SkillName::Pass, SkillName::SureHands}) {
        for (int i = 0; i < SQUAD && korSlot < 0; ++i)
            if (roster.positionals[templateOf[i]].skills.has(key)) korSlot = i;
        if (korSlot >= 0) break;
    }

    // --- 2. Identity for every squad member, starters and bench alike ---
    for (int i = 0; i < SQUAD; ++i) {
        Player& p = state.getPlayer(GameState::squadId(side, i));
        const PlayerTemplate& tpl = roster.positionals[templateOf[i]];
        p.id = GameState::squadId(side, i);
        p.teamSide = side;
        p.stats = tpl.stats;
        p.skills = tpl.skills;
        if (i == korSlot) p.skills.add(SkillName::KickOffReturn);
        p.positionName = tpl.name;
        p.cost = tpl.cost;
        p.race = tpl.race;
        p.movementRemaining = p.stats.movement;
        p.hasMoved = false;
        p.hasActed = false;
        p.usedBlitz = false;
        p.blitzBlockThrown = false;
        p.lostTacklezones = false;
        p.bigGuyStupefied = false;      // M3: "or the drive ends" 
        p.bloodlustHungry = false;      // P71: hlad konci s drivem
        p.proUsedThisTurn = false;
    }

    // --- 3. Who is actually available -----------------------------------
    // Available = in Reserves AND not held out by Sweltering Heat. The heat
    // flag is consumed here, so a collapsed player misses exactly one set-up.
    auto takeAvailability = [](Player& p) {
        bool ok = (p.state == PlayerState::OFF_PITCH) && !p.outNextSetup;
        p.outNextSetup = false;
        return ok;
    };
    int available[SQUAD];
    int nAvail = 0;
    for (int i = 0; i < SQUAD; ++i) {
        Player& p = state.getPlayer(GameState::squadId(side, i));
        bool ok = takeAvailability(p);          // called once for everyone:
        if (ok && nAvail < STARTERS) {          // it clears the heat flag
            available[nAvail++] = i;
        }
    }

    // --- 4. Which formation slot does each of them stand in? -------------
    // Slots carry ROLES; who fills them must not be decided by where a
    // positional happens to sit in the roster list. Until 2026-08-11 a
    // starter simply stood in the slot with his own squad index, and for the
    // dwarves that inverted the two placements that matter most: the deepest
    // slot -- the one nearest where a deep kick lands -- went to a Longbeard
    // (MA4, AG2, no Sure Hands) while both Runners ended up on or beside the
    // line of scrimmage. Measured on the 07-30 corpus: median Runner-to-ball
    // distance at turn 1 was 7.5 squares and 14 of 40 Runners could not reach
    // the ball at all, so the pickup fell to whoever was standing deep -- and
    // a Longbeard carrying advances 1.50 squares a turn against a Runner's
    // 3.41 (project_bloodbowl_setup_slot_rootcause_20260811).
    //
    // Two rules, both read off the slot's depth rather than off any race
    // label: the deepest slot takes the best ball handler, and the line of
    // scrimmage never takes one.
    //
    // Assignment runs over whoever is AVAILABLE, substitutes included, not
    // over the nominal starting eleven. Package G gave casualties persistence
    // and the squad a bench on 2026-08-10, so a KO'd Runner is now a normal
    // occurrence -- and slotting a bench lineman into the hole he left would
    // put a Longbeard back in the deep slot, reintroducing the very defect
    // the role rules exist to prevent. Identity (templateOf) is deliberately
    // untouched: it must stay stable across drives, or a KO'd player would
    // come back as somebody else.
    int formSlotOf[SQUAD];
    for (int i = 0; i < SQUAD; ++i) formSlotOf[i] = -1;
    {
        auto handlerScore = [&](int k) {
            const PlayerTemplate& t = roster.positionals[templateOf[available[k]]];
            return (t.skills.has(SkillName::SureHands) ? 100 : 0)
                 + t.stats.agility * 10 + t.stats.movement;
        };
        // P407b (23.12.2026): kopající tým staví hráče s Kick do nejhlubšího slotu — Kick platí jen mimo lajnu a křídlo
        //   (ř. 8207-8209); nejhlubší sloty kopajících formací jsou y 5/7/9, tedy uprostřed. Na lajnu ho nedává ani P368.
        auto kicker = [&](int k) {
            return kicking && roster.positionals[templateOf[available[k]]].skills.has(SkillName::Kick);
        };
        // Bodies on the line. OPRAVENO 14.10.2026 (doktrína uživatele 24.09., schváleno 14.10.):
        // dřív jen „brnění, pak Block“ bez ohledu na roli -- trpaslíci tak dali na linii
        // Blitzery, lidé Ogra, skaveni Rat Ogra i gutter runnera, elfové Treemana, orkové
        // i v obraně Black Orky. Teď: LINEMANI napřed; kopající (obrana) nikdy ST 4, když
        // je jiná možnost („síla 4 je vzácná, radši blitzera“); přijímající (útok) ST 4
        // před linemany („když útočí ork, patří na linii síla 4“); big guy (Loner) na
        // linii ne -- jeho pravidlo (tři kostky / soupeř si netroufne) potřebuje vidět
        // soupeře, odloženo. Uvnitř skupin dál brnění a Block; nosič míče dál ven.
        const PlayerStats& linemanStats = roster.positionals[0].stats;
        auto lineScore = [&](int k) {
            const PlayerTemplate& t = roster.positionals[templateOf[available[k]]];
            const bool lineman = t.stats.movement == linemanStats.movement &&
                t.stats.strength == linemanStats.strength && t.stats.agility == linemanStats.agility &&
                t.stats.armour == linemanStats.armour &&
                !t.skills.has(SkillName::SureHands) && !t.skills.has(SkillName::Pass);   // thrower má staty linemana
            const bool bigGuy = t.skills.has(SkillName::Loner);
            const bool strong = t.stats.strength >= 4 && !bigGuy;
            int role = 0;
            if (bigGuy) role = -10000;
            else if (strong) role = kicking ? -500 : 2000;
            else if (lineman) role = 1000;
            return role + t.stats.armour * 10 + (t.skills.has(SkillName::Block) ? 5 : 0)
                 - (t.skills.has(SkillName::SureHands) ? 100 : 0) - (kicker(k) ? 100000 : 0);
        };

        int maxDepth = 0;
        for (int s2 = 0; s2 < STARTERS; ++s2) {
            maxDepth = std::max(maxDepth, std::abs(static_cast<int>(formation[s2].dx)));
        }

        bool slotTaken[STARTERS] = {};
        std::vector<bool> manTaken(nAvail, false);

        auto claim = [&](int k, int slot) {
            formSlotOf[available[k]] = slot;
            manTaken[k] = true;
            slotTaken[slot] = true;
        };
        auto bestMan = [&](auto score) {
            int best = -1;
            for (int k = 0; k < nAvail; ++k) {
                if (manTaken[k]) continue;
                if (best < 0 || score(k) > score(best)) best = k;
            }
            return best;
        };

        // P368 (12.12.2026, audit parity): napřed aspoň min(3, k dispozici) na čáru — ř. 318-319 „at least three
        // players on the line of scrimmage“, ř. 257-259 „as many as they have“. Dřív napřed nejhlubší sloty: kopající se
        // 4 hráči dal 2 hluboko a 2 na čáru. PHP to má správně (R6). Jen při nedostatku hráčů — s plnou jedenáctkou se
        // obsadí všechny sloty a pořadí by jen přeházelo, kdo kde stojí.
        for (int s2 = 0, naCare = 0; nAvail < STARTERS && s2 < STARTERS && naCare < std::min(3, nAvail); ++s2) {
            if (formation[s2].dx != 0) continue;
            const int k = bestMan(lineScore);
            if (k >= 0) { claim(k, s2); ++naCare; }
        }
        for (int s2 = 0; s2 < STARTERS; ++s2) {   // deepest slots first
            if (slotTaken[s2] || std::abs(static_cast<int>(formation[s2].dx)) != maxDepth) continue;
            int k = bestMan([&](int m) { return (kicker(m) ? 100000 : 0) + handlerScore(m); });
            if (k >= 0) claim(k, s2);
        }
        for (int s2 = 0; s2 < STARTERS; ++s2) {   // then the line of scrimmage
            if (slotTaken[s2] || formation[s2].dx != 0) continue;
            int k = bestMan(lineScore);
            if (k >= 0) claim(k, s2);
        }
        for (int s2 = 0; s2 < STARTERS; ++s2) {   // everyone else keeps order
            if (slotTaken[s2]) continue;
            int k = bestMan([](int) { return 0; });
            if (k >= 0) claim(k, s2);
        }
    }

    // --- 5. Put them on the pitch ---------------------------------------
    for (int k = 0; k < nAvail; ++k) {
        Player& p = state.getPlayer(GameState::squadId(side, available[k]));
        int slot = formSlotOf[available[k]];
        if (slot < 0) continue;
        p.state = PlayerState::STANDING;
        p.position = {static_cast<int8_t>(baseLOS + formation[slot].dx),
                      formation[slot].y};
        p.playedThisDrive = true;
    }

    // Set team state
    TeamState& ts = state.getTeamState(side);
    ts.side = side;
    ts.score = ts.score;  // preserve score across halves/drives
    ts.hasApothecary = roster.hasApothecary;
    ts.stakesTarget = isStakesTarget(roster);   // P374
    if (resetHalfState) {
        ts.rerolls = roster.rerolls;   // P287: ze soupisky (dřív napevno 3)
        // P287: úplatky a vyhozený trenér platí celý zápas ⇒ nastavují se jen na začátku 1. poločasu
        if (state.half <= 1) {
            ts.bribes = roster.bribes;
            ts.headCoachEjected = false;
        }
        ts.turnNumber = 0;
        ts.apothecaryUsed = false;
    }
    ts.resetForNewTurn();
}

} // anonymous namespace

namespace {

// Shared by setupHalf (true half boundaries) and setupDrive (post-touchdown
// restart): places both teams in formation and resets the ball/kickoff state.
// isNewHalf additionally resets each team's turn clock and reroll pool --
// must be false for setupDrive, or every touchdown grants both teams a fresh
// 8-turn half (see project_bloodbowl_audit_findings_20260703 finding 2).
static thread_local long g_p404[3] = {};   // P404: viz konec setupHalfOrDrive
} // anonymous namespace

static thread_local long g_p418a[4] = {};  // P418a: viz placeTtmPairForLastTurn

// Leader (25.12.2026): [strana][poločasů s Leader přehozem, z nich přehoz využit]; viz applyLeaderReroll a executeMeasured.
static thread_local long g_leader[2][2] = {};

namespace {

// Leader (ř. 8259-8262): „A team with one or more players with the Leader skill may take a single Leader Re-roll counter
//   and add it to their team re-rolls at the start of the game and at half time after any Master Chef rolls.“ Jeden
//   přehoz na tým i s více Leadery, vedený zvlášť (`TeamState::leaderRerolls`): použít ho smí tým jen s Leaderem na
//   hřišti (ř. 8264-8266, `canUseTeamReroll`). Volá se po buildTeam a AŽ PO kuchaři ⇒ kuchař ho nesebere; o poločase se
//   nastavuje znovu (nevyužitý z 1. poločasu nepřibývá — „a single … counter“). Jako PHP GameFlowResolver::
//   applyLeaderBonus se nedává za Leadera zraněného nebo vyloučeného (do zápasu se nevrátí, použít by ho nešlo); tak ani
//   za mrtvého (PHP 27d4154ad ho také nepočítá). KO Leader přehoz dá — použít půjde, až se vrátí na hřiště.
void applyLeaderReroll(GameState& state) {
    for (TeamSide side : {TeamSide::HOME, TeamSide::AWAY}) {
        bool has = false;
        state.forEachPlayer(side, [&](const Player& p) {
            if (p.hasSkill(SkillName::Leader) && p.state != PlayerState::INJURED && p.state != PlayerState::DEAD &&
                p.state != PlayerState::EJECTED)
                has = true;
        });
        state.getTeamState(side).leaderRerolls = has ? 1 : 0;
        if (has) ++g_leader[static_cast<int>(side)][0];
    }
}

} // anonymous namespace

// ⭐ P418a (uživatel 24.12.2026: „oponent dal TD v posledním kole jeho — my se stavíme na naše poslední kolo — správně
//   tak, ať můžeme hodit hráčem“; situace A14b v evidence/celotah_situace.md). Přijímajícímu zbývá po výkopu JEDINÝ tah
//   ⇒ řetěz E (sběrač zvedne míč → předávka hráči s Right Stuff → hod spoluhráčem → přistání → doběh) musí být
//   připravený rozestavením: v tahu už se k sobě nesejdou. Vrhač (Throw Team-Mate) jde na lajnu na pole bez sousedního
//   soupeře (dosah hodu se měří od vrhače, ř. 8606-8609 jen quick/short), hráč s Right Stuff hned za něj. Nejhlubší řada
//   (sběrač) se nehýbe; kdo stál na cílovém poli, vymění si místo s přesouvaným; lajna a křídla hlídá legalWings.
//   Měřidlo g_p418a: [0] rozestavení přijímajících s 1 zbývajícím tahem, [1] z toho s dvojicí k dispozici (TTM + RS),
//   [2] z toho dvojice postavená, [3] z toho vrhač na lajně bez sousedního soupeře.
void placeTtmPairForLastTurn(GameState& state, TeamSide side) {
    if (state.getTeamState(side).turnNumber != 7) return;   // po výkopu ++ ⇒ 8 = poslední tah poločasu
    ++g_p418a[0];
    const int los = (side == TeamSide::HOME) ? 12 : 13;
    const int fwd = (side == TeamSide::HOME) ? 1 : -1;
    int deepest = 0;
    state.forEachOnPitch(side, [&](const Player& p) { deepest = std::max(deepest, std::abs(p.position.x - los)); });
    // hráč s Right Stuff z kterékoli řady kromě nejhlubší (sběrač); z lajny jen když tam zůstanou ≥ 3 (legalWings) —
    //   kontrola P418a, nález 3
    auto movable = [&](const Player& p) {
        return p.state == PlayerState::STANDING && std::abs(p.position.x - los) != deepest;
    };
    int thrower = -1, mate = -1;
    // vrhač z kterékoli řady — míč nesbírá (PHP staví podle pořadí, troll stojí i na lajně nebo vzadu). Napřed ten bez
    //   Always Hungry (hod na 1 může spoluhráče sníst, ř. 8417+; kontrola P418a, nález 2), jinak první.
    //   Jediného hráče nejhlubší řady nebere — vzadu musí někdo zůstat na míč (opakovaná kontrola P418a, nález 1).
    int atDeepest = 0;
    state.forEachOnPitch(side, [&](const Player& p) { atDeepest += std::abs(p.position.x - los) == deepest; });
    for (const bool hungryOk : {false, true})
        state.forEachOnPitch(side, [&](const Player& p) {
            if (thrower < 0 && p.state == PlayerState::STANDING && p.hasSkill(SkillName::ThrowTeamMate)
                && !(atDeepest == 1 && std::abs(p.position.x - los) == deepest)
                && (hungryOk || !p.hasSkill(SkillName::AlwaysHungry))) thrower = p.id;
        });
    if (thrower < 0) return;
    // kandidáti s Right Stuff: napřed mimo lajnu (odchod z lajny ji může nechat pod 3), pak větší doběh po přistání
    //   (MA + Sprint), pak id; zkoušejí se postupně, dokud dvojice nejde postavit podle pravidel
    std::vector<std::pair<std::array<int, 3>, int>> mates;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id == thrower || !movable(p) || !p.hasSkill(SkillName::RightStuff)) return;
        const int ma = p.stats.movement + (p.hasSkill(SkillName::Sprint) ? 1 : 0);
        mates.push_back({{p.position.x == los ? 1 : 0, -ma, p.id}, p.id});
    });
    if (mates.empty()) return;
    std::sort(mates.begin(), mates.end());
    ++g_p418a[1];
    // Uživatel 24.12.2026: „Vrhač se staví do první řady tak ať nemá soupeře souseda“ — kopající stojí první (ř. 305-307),
    //   takže volné pole na lajně bez soupeře v sousedství je známé; hráč s Right Stuff hned za vrhačem (mimo zóny lajny
    //   soupeře). Pole od středu ke křídlům; křídlo jen když v něm po přesunu stojí nejvýš 2 (ř. 315-317) — proti
    //   kopající lajně y 4/7/10 bývá volné JEN křídlo. Žádné takové ⇒ druhá řada uprostřed.
    int losBefore = 0;
    state.forEachOnPitch(side, [&](const Player& p) { losBefore += p.position.x == los; });
    auto putAt = [](GameState& st, int id, Position sq) {
        Player& p = st.getPlayer(id);
        if (p.position == sq) return;
        for (auto& o : st.players)
            if (o.id != id && o.isOnPitch() && o.position == sq) { o.position = p.position; break; }
        p.position = sq;
    };
    auto legalWings = [&](const GameState& st) {   // křídla ≤ 2 (ř. 315-317) a na lajně dál ≥ 3 nebo kolik bylo (ř. 318-319)
        int top = 0, bottom = 0, onLos = 0;
        st.forEachOnPitch(side, [&](const Player& p) {
            top += p.position.y <= 3; bottom += p.position.y >= 11; onLos += p.position.x == los;
        });
        // a v nejhlubší řadě dál někdo stojí — dvojice nesmí sběrače vytlačit (3. kontrola P418a, N1: jen dvě řady)
        int deep = 0;
        st.forEachOnPitch(side, [&](const Player& p) {
            deep += std::abs(p.position.x - los) == deepest && p.id != thrower && p.id != mate;
        });
        return top <= 2 && bottom <= 2 && onLos >= std::min(3, losBefore) && deep >= 1;
    };
    // Lajna klesla pod min(3, kolik bylo) (RS odešel z lajny na prázdné pole) ⇒ doplní ji nejbližší další hráč mimo
    //   dvojici a nejhlubší řadu, na volné pole lajny od středu (opakovaná kontrola P418a, nález 2).
    auto refillLos = [&](GameState& st) {
        for (;;) {
            int onLos = 0;
            st.forEachOnPitch(side, [&](const Player& p) { onLos += p.position.x == los; });
            if (onLos >= std::min(3, losBefore)) return;
            int best = -1, bestDepth = 99;
            st.forEachOnPitch(side, [&](const Player& p) {
                const int d = std::abs(p.position.x - los);
                if (p.id == thrower || p.id == mate || p.state != PlayerState::STANDING || d == 0 || d == deepest) return;
                if (d < bestDepth) { bestDepth = d; best = p.id; }
            });
            if (best < 0) return;
            bool moved = false;
            for (const int y : {7, 6, 8, 5, 9, 4, 10, 3, 11, 2, 12, 1, 13}) {
                const Position sq{static_cast<int8_t>(los), static_cast<int8_t>(y)};
                if (st.getPlayerAtPosition(sq)) continue;
                st.getPlayer(best).position = sq;
                moved = true;
                break;
            }
            if (!moved) return;
        }
    };
    auto tryPair = [&](Position tSq, Position mSq) {
        GameState trial = state;
        putAt(trial, thrower, tSq);
        putAt(trial, mate, mSq);
        refillLos(trial);
        if (!legalWings(trial)) return false;
        state = trial;
        return true;
    };
    bool placed = false;
    // vrhač už na lajně ⇒ jeho pole napřed (kontrola P418a, nález 1: dřív se zbytečně přesouval)
    const Position tPos = state.getPlayer(thrower).position;
    std::vector<int> ys;
    if (tPos.x == los) ys.push_back(tPos.y);
    for (const int y : {7, 6, 8, 5, 9, 4, 10, 3, 11, 2, 12, 1, 13}) if (!(tPos.x == los && y == tPos.y)) ys.push_back(y);
    for (size_t k = 0; k < mates.size() && !placed; ++k) {
        mate = mates[k].second;
        for (const int y : ys) {
            const Position sq{static_cast<int8_t>(los), static_cast<int8_t>(y)};
            const Player* there = state.getPlayerAtPosition(sq);
            if (there && there->id != thrower) continue;
            bool enemyNext = false;
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy) {
                    const Player* o = state.getPlayerAtPosition({static_cast<int8_t>(los + dx), static_cast<int8_t>(y + dy)});
                    if (o && o->teamSide != side) enemyNext = true;
                }
            if (enemyNext) continue;
            if (tryPair(sq, Position{static_cast<int8_t>(los - fwd), static_cast<int8_t>(y)})) {
                ++g_p418a[3];
                placed = true;
                break;
            }
        }
    }
    for (size_t k = 0; k < mates.size() && !placed; ++k) {
        mate = mates[k].second;
        placed = tryPair(Position{static_cast<int8_t>(los - fwd), 7}, Position{static_cast<int8_t>(los - fwd), 6});
    }
    if (!placed) return;
    ++g_p418a[2];
}

// Halfling Master Chef (25.12.2026): [strana][poločasů s kuchařem, získáno, soupeři odebráno, propadlo]; histogram
//   poločasů s 0/1/2/3 úspěchy. Viz resolveMasterChef.
static thread_local long g_chef[2][4] = {};
static thread_local long g_chefHist[4] = {};

namespace {

// Halfling Master Chef (ř. 2883-2891): „Roll 3D6 at the start of each half … For each dice that rolls 4 or more, the team
//   … gain[s] a Team Re-roll, and in addition the opposing team … lose[s] a Team Re-roll (but only if they have any left
//   to lose).“ Volá se až po návratu přehozů na stav soupisky (buildTeam, ř. 937-943 „restored to their starting
//   level“) ⇒ zisky z 1. poločasu propadly a odebrané se vrátily. Leader (ř. 8259-8262 „after any Master Chef rolls“)
//   by šel až po kuchaři — v C++ Leader zatím není.
// Rozhodnutí uživatele 25.12.2026 (oba týmy s kuchařem): napřed hází VYKOPÁVAJÍCÍ tým daného poločasu, pak přijímající
//   (pořadí kostek jednoznačné); výpočet současně: nový = start + vlastní úspěchy − min(soupeřovy úspěchy, start), kde
//   start = přehozy před kuchaři ⇒ kuchař nebere přehozy, které soupeři v téže chvíli navařil jeho kuchař.
// Tým bez kuchaře nehází nic (proud kostek her bez kuchaře se nemění).
void resolveMasterChef(GameState& state, const TeamRoster& home, const TeamRoster& away, TeamSide kickingTeam,
                       DiceRollerBase& dice, std::vector<GameEvent>* events) {
    int successes[2] = {0, 0};
    int faces[2] = {0, 0};
    bool hasChef[2] = {home.masterChef, away.masterChef};
    for (TeamSide side : {kickingTeam, opponent(kickingTeam)}) {
        const int s = static_cast<int>(side);
        if (!hasChef[s]) continue;
        for (int k = 0; k < 3; ++k) {
            const int d = dice.rollD6();
            faces[s] = faces[s] * 10 + d;
            if (d >= 4) ++successes[s];
        }
    }
    const int start[2] = {state.homeTeam.rerolls, state.awayTeam.rerolls};
    int removed[2] = {0, 0};   // removed[s] = kolik kuchař strany s soupeři skutečně vzal
    for (int s = 0; s < 2; ++s)
        if (hasChef[s]) removed[s] = std::min(successes[s], start[1 - s]);
    state.homeTeam.rerolls = start[0] + successes[0] - removed[1];
    state.awayTeam.rerolls = start[1] + successes[1] - removed[0];
    for (TeamSide side : {kickingTeam, opponent(kickingTeam)}) {
        const int s = static_cast<int>(side);
        if (!hasChef[s]) continue;
        ++g_chef[s][0];
        g_chef[s][1] += successes[s];
        g_chef[s][2] += removed[s];
        g_chef[s][3] += successes[s] - removed[s];
        ++g_chefHist[successes[s]];
        GameEvent e{GameEvent::Type::MASTER_CHEF, -1, s, {}, {}, successes[s], false};
        e.die1 = removed[s];
        e.die2 = faces[s];
        emitEvent(events, e);
    }
}

void setupHalfOrDrive(GameState& state, const TeamRoster& home, const TeamRoster& away,
                      TeamSide kickingTeam, bool isNewHalf, DiceRollerBase* dice,
                      std::vector<GameEvent>* events) {
    // P163 (19.11.2026): kdo se rozestaví jako kopající, ten kope (ř. 305-307) — `resolveKickoff` bere přijímající
    // jako opponent(state.kickingTeam). OPRAVENO 19.11. — dřív pole nastavoval každý volající zvlášť (tři vazby
    // v bb_module.cpp); setup_half to do 12.10. (P195) nedělal a výkop letěl na tým rozestavený jako kopající.
    state.kickingTeam = kickingTeam;
    // Package G, layer 1 (2026-08-10): casualties must SURVIVE the end of a
    // drive. This loop used to reset EVERY player to OFF_PITCH with no branch
    // for KO/INJURED/DEAD, and buildTeam then stood them all up again -- so
    // each drive began with eleven healthy players a side and the dead came
    // back. Measured consequence: DEAD/game 0.00 across 3200 games, and an
    // attrition exchange of 11:1 in the dwarves' favour that showed up as a
    // 0.2-player difference at the final whistle.
    //
    // CRP injury table: 8-9 KO'd -- "At the next kick-off, before you set up
    // any players, roll for each of your players that have been KO'd. On a
    // roll of 1-3 he must remain in the KO'd box (...). On a roll of 4-6 you
    // must return the player to the Reserves box." 10-12 Casualty -- "The
    // player must miss the rest of the match."
    // Sweltering Heat is resolved at the END of the drive that just finished,
    // so it looks at who was still on the pitch. A collapsed player misses the
    // NEXT set-up only -- no recovery roll, unlike a KO.
    // The drive that just ended is over, so a secret weapon that was ON THE
    // PITCH for it is sent off now -- CRP: "Once a drive ends that this player
    // has played in at any point."
    //
    // The drive that just ended is over, so a secret weapon who took the field
    // for it is sent off -- CRP: "Once a drive ends that this player has
    // played in at any point."
    //
    // Read from a recorded fact, not inferred from his current state. The
    // tempting inference is that a KO'd secret weapon must have played,
    // because playing an earlier drive would already have sent him off -- but
    // a bribe breaks exactly that chain: it cancels the ejection and leaves
    // him in the game, so he can sit out the NEXT drive in the KO box and be
    // sent off for a drive he never took the field in (user, 2026-08-11).
    // Bribes are not implemented yet; the flag costs nothing and does not
    // depend on that staying true.
    for (auto& p : state.players) {
        // OPRAVENO 10.11.2026 (P285) — přepisovalo i zraněné a mrtvé na EJECTED (PHP je nechává); zranění platí dál.
        // Review 10.11.2026: ani hráče už vyloučeného (faul) — jinak znovu protest a úplatek naprázdno; PHP ho vynechává.
        if (p.hasSkill(SkillName::SecretWeapon) && p.playedThisDrive
            && p.state != PlayerState::INJURED && p.state != PlayerState::DEAD && p.state != PlayerState::EJECTED) {
            // P287: protest, pak úplatek (refereeSendOff). Zrušený výrok i protest 6 ⇒ hráč zůstává ve hře
            //   (bez kostek — dice == nullptr — jen vyloučení jako dřív).
            const RefOutcome call = dice ? refereeSendOff(state, p.id, RefCall::SECRET_WEAPON, *dice, events)
                                         : RefOutcome::SENT_OFF;
            if (call == RefOutcome::SENT_OFF) {
                p.setState(PlayerState::EJECTED);
                p.position = {-1, -1};
            }
        }
    }
    for (auto& p : state.players) p.playedThisDrive = false;
    // Take Root (l. 8575): "his MA is considered 0 UNTIL A DRIVE ENDS" --
    // tohle je ten konec drivu, at uz po TD nebo o poloćase.
    for (auto& p : state.players) p.rooted = false;

    if (state.weather == Weather::SWELTERING_HEAT && dice) {
        for (auto& p : state.players) {
            if (p.isOnPitch() && dice->rollD6() == 1) p.outNextSetup = true;
        }
    }

    for (auto& p : state.players) {
        // KO recovery happens BEFORE anyone is set up, per the rules above.
        if (p.state == PlayerState::KO && dice) {
            const int roll = dice->rollD6();
            if (roll >= 4) p.setState(PlayerState::OFF_PITCH);
            emitEvent(events, {GameEvent::Type::KO_RECOVERY, p.id, -1, {}, {}, roll, roll >= 4});
        }
        // Out for the rest of the match: casualties, deaths, sendings-off,
        // and any KO that failed its recovery roll. Keep the state, keep them
        // off the pitch -- do NOT hand them back to buildTeam.
        if (p.state == PlayerState::KO || p.state == PlayerState::INJURED ||
            p.state == PlayerState::DEAD || p.state == PlayerState::EJECTED) {
            p.position = {-1, -1};
            p.hasMoved = false;
            p.hasActed = false;
            p.usedBlitz = false;
            p.blitzBlockThrown = false;
            p.lostTacklezones = false;
        p.bigGuyStupefied = false;      // M3: "or the drive ends" 
        p.bloodlustHungry = false;      // P71: hlad konci s drivem
            p.proUsedThisTurn = false;
            continue;
        }
        // NB: outNextSetup (heat) is deliberately NOT cleared here --
        // buildTeam reads it to hold the player out of THIS set-up and
        // clears it there, so he sits out exactly one drive.
        p.setState(PlayerState::OFF_PITCH);   // = in Reserves, available
        p.position = {-1, -1};
        p.hasMoved = false;
        p.hasActed = false;
        p.usedBlitz = false;
        p.blitzBlockThrown = false;
        p.lostTacklezones = false;
        p.bigGuyStupefied = false;      // M3: "or the drive ends" 
        p.bloodlustHungry = false;      // P71: hlad konci s drivem
        p.proUsedThisTurn = false;
    }

    // Classify receiver speed for roster-aware decisions
    const TeamRoster& receivingRoster = (kickingTeam == TeamSide::HOME) ? away : home;
    RosterSpeed recvSpeed = classifyRosterSpeed(receivingRoster);
    state.receiverSpeed = recvSpeed;

    // Kicking team: pressure vs fast, 2-deep columns vs slow/mixed
    const FormationPos* homeKickForm = HOME_DEFENSIVE_FORMATION;
    const FormationPos* awayKickForm = AWAY_DEFENSIVE_FORMATION;
    if (recvSpeed == RosterSpeed::FAST) {
        homeKickForm = HOME_PRESSURE_FORMATION;
        awayKickForm = AWAY_PRESSURE_FORMATION;
    }

    // Receiving team always uses deep receiver formation
    const auto* homeForm = (kickingTeam == TeamSide::HOME)
        ? homeKickForm : HOME_DEEP_RECEIVER_FORMATION;
    const auto* awayForm = (kickingTeam == TeamSide::AWAY)
        ? awayKickForm : AWAY_DEEP_RECEIVER_FORMATION;

    buildTeam(state, TeamSide::HOME, home, homeForm, isNewHalf, kickingTeam == TeamSide::HOME);
    buildTeam(state, TeamSide::AWAY, away, awayForm, isNewHalf, kickingTeam == TeamSide::AWAY);
    // Kuchař na začátku poločasu, po návratu přehozů (buildTeam). Bez kostek (Python setup_half bez `dice`) se nehází — přehozy
    //   zůstanou podle soupisky. Restart drivu po TD (isNewHalf=false) nehází.
    if (isNewHalf && dice) resolveMasterChef(state, home, away, kickingTeam, *dice, events);
    if (!isNewHalf) placeTtmPairForLastTurn(state, opponent(kickingTeam));   // P418a
    // Leader na začátku zápasu a o poločase, až po kuchaři (ř. 8261-8262) — hod kuchaře patří PŘED tento řádek.
    if (isNewHalf) applyLeaderReroll(state);

    // P407a (uživatel 23.12.2026: „kick zdarma … oprav“; plán T5.13c z 24.08.): Kick má jen hráč, který ho má
    //   (ř. 8205-8213). Dřív se tu při každém rozestavení přidával nejhlubšímu hráči kopajících — schopnost, kterou nikdo
    //   nezaplatil (od 24.2.2026, `6abe7f74a`). Hráče s Kick dávají soupisky (P407b).

    // Ball off pitch until kickoff
    state.ball = BallState::offPitch();
    // Nová sestava = žádný míč ve vzduchu z minulého výkopu (Blitz!). OPRAVENO 02.10. (review #5).
    state.kickoffBallInAir = false;
    state.kickoffLanding = {-1, -1};

    // P404 měřidlo: náhradníci z lavičky (sloty STARTERS..SQUAD) na hřišti po rozestavení. MCTS rozestavení nevolá
    //   (jen hra: simulateGame*, Python smyčka), takže čítá skutečné hry. [0] rozestavení celkem (obě strany),
    //   [1] rozestavení, kde aspoň jeden náhradník nastoupil, [2] náhradníků na hřišti celkem.
    for (TeamSide side : {TeamSide::HOME, TeamSide::AWAY}) {
        ++g_p404[0];
        int bench = 0;
        for (int i = GameState::STARTERS; i < GameState::SQUAD_SIZE; ++i)
            if (state.getPlayer(GameState::squadId(side, i)).isOnPitch()) ++bench;
        if (bench > 0) ++g_p404[1];
        g_p404[2] += bench;
    }
}

} // anonymous namespace

void takeLeaderRerolls(long* out4) {
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i < 2; ++i) { out4[s * 2 + i] = g_leader[s][i]; g_leader[s][i] = 0; }
}
void takeP418a(long* out4) { for (int i = 0; i < 4; ++i) { out4[i] = g_p418a[i]; g_p418a[i] = 0; } }
void takeP404BenchSubs(long* out3) { for (int i = 0; i < 3; ++i) { out3[i] = g_p404[i]; g_p404[i] = 0; } }
void takeMasterChef(long* out12) {
    for (int s = 0; s < 2; ++s)
        for (int i = 0; i < 4; ++i) { out12[s * 4 + i] = g_chef[s][i]; g_chef[s][i] = 0; }
    for (int i = 0; i < 4; ++i) { out12[8 + i] = g_chefHist[i]; g_chefHist[i] = 0; }
}

void setupHalf(GameState& state, const TeamRoster& home, const TeamRoster& away,
               TeamSide kickingTeam, DiceRollerBase* dice, std::vector<GameEvent>* events) {
    setupHalfOrDrive(state, home, away, kickingTeam, /*isNewHalf=*/true, dice, events);
}

void setupDrive(GameState& state, const TeamRoster& home, const TeamRoster& away,
                TeamSide kickingTeam, DiceRollerBase* dice, std::vector<GameEvent>* events) {
    setupHalfOrDrive(state, home, away, kickingTeam, /*isNewHalf=*/false, dice, events);
}

// BB2016 l. 304-307: los pred zapasem. Do 24.08.2026 se nehazel VUBEC --
// `openingKickingTeam` byla konstanta AWAY, takze domaci zahajovali 1. pulku
// a hoste 2. pulku v 18 000 z 18 000 her kriz. korpusu. Merenim vyslo, ze to
// neni kosmetika: v zrcadlovych utkanich (stejna rasa na obou stranach, tedy
// rozdil ma byt sum) vyhravali hoste o +4,87σ (human), +4,68σ (orc), +2,84σ
// (skaven), +2,61σ (wood-elf). Jediny trpaslik byl imunni (-0,40σ) -- na TD
// potrebuje ~7 kol, takze posledni drive pulky neumi promenit.
TossElection defaultTossElection(const TeamRoster& roster) {
    // Krehke a rychle soupisky volí UTOK, vsechny ostatni OBRANU -- zduvodneni
    // je v hlavicce. Rychlost soupisky uz umime klasifikovat (⌀ MA jedenactky).
    return (classifyRosterSpeed(roster) == RosterSpeed::FAST)
               ? TossElection::RECEIVE : TossElection::KICK;
}

TeamSide rollOpeningKickingTeam(DiceRollerBase& dice, TossElection winnerElects) {
    // (1) los: D6, 1-3 vyhrava HOME, 4-6 AWAY
    const TeamSide tossWinner = (dice.rollD6() <= 3) ? TeamSide::HOME : TeamSide::AWAY;
    // (2) vitéz losu volí; kdo NEkope, ten prijima
    return (winnerElects == TossElection::RECEIVE) ? opponent(tossWinner) : tossWinner;
}

TeamSide rollOpeningKickingTeam(DiceRollerBase& dice,
                                const TeamRoster& home, const TeamRoster& away) {
    const TeamSide tossWinner = (dice.rollD6() <= 3) ? TeamSide::HOME : TeamSide::AWAY;
    const TossElection e =
        defaultTossElection(tossWinner == TeamSide::HOME ? home : away);
    return (e == TossElection::RECEIVE) ? opponent(tossWinner) : tossWinner;
}

// BB2016 l. 2547-2573, Pre-Match Sequence 1: "One coach rolls on the Weather
// table to see what the weather will be like for the match." Mění ho pak jen
// výsledek Changing Weather na tabulce výkopu (l. 1316-1320).
void rollMatchWeather(GameState& state, DiceRollerBase& dice) {
    state.weather = weatherFromRoll(dice.roll2D6());
}

// P381 měřidlo (uživatel 16.12.2026: „nezapomeň i na druhou stranu na obranu před surfem“): po stranách [domácí, hosté]
//   — tahy ukončené ve hře, hráči na kraji na konci tahu, z nich v dosahu soupeřova blitzu do davu, nosič na kraji,
//   nosič v dosahu, surfy dostané (přímo blokovaný v davu, jen skutečná hra — rozdíl kolem executeAction).
thread_local long g_p381[2][kP381PerSide] = {};
void takeP381(long out[2 * kP381PerSide]) {
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < kP381PerSide; ++i) { out[kP381PerSide * k + i] = g_p381[k][i]; g_p381[k][i] = 0; }
}
static void executeMeasured(GameState& state, const Action& a, DiceRollerBase& dice) {
    const TeamSide before = state.activeTeam;
    const bool inPlay = state.phase == GamePhase::PLAY;
    const long s0[2] = {crowdSurfsTotalOf(TeamSide::HOME), crowdSurfsTotalOf(TeamSide::AWAY)};
    const int lr0[2] = {state.homeTeam.leaderRerolls, state.awayTeam.leaderRerolls};
    executeAction(state, a, dice, nullptr);
    g_leader[0][1] += lr0[0] - state.homeTeam.leaderRerolls;   // Leader: využité Leader přehozy
    g_leader[1][1] += lr0[1] - state.awayTeam.leaderRerolls;
    g_p381[0][5] += crowdSurfsTotalOf(TeamSide::HOME) - s0[0];
    g_p381[1][5] += crowdSurfsTotalOf(TeamSide::AWAY) - s0[1];
    if (!inPlay || state.phase != GamePhase::PLAY || state.activeTeam == before) return;
    const EdgeExposure e = edgeSurfExposure(state, before);
    long* c = g_p381[before == TeamSide::HOME ? 0 : 1];
    c[0] += 1;
    c[1] += e.onEdge;
    c[2] += e.exposed;
    c[3] += e.carrierOnEdge ? 1 : 0;
    c[4] += e.carrierExposed ? 1 : 0;
    c[6] += e.exposedMoved;
    c[7] += e.exposedActedStill;
    c[8] += e.exposedIdleMarked;
    c[9] += e.exposedIdleFree;
    if (a.type != ActionType::END_TURN) c[10] += e.exposed;   // tah skončil jinou akcí než END_TURN = turnover
}

GameResult simulateGame(const TeamRoster& home, const TeamRoster& away,
                        ActionSelector homePolicy, ActionSelector awayPolicy,
                        DiceRollerBase& dice) {
    GameState state;
    GameResult result;

    constexpr int MAX_ACTIONS = 5000;

    auto doKickoff = [&]() { resolveKickoff(state, dice, nullptr); };

    // First half
    // BB2016 l. 304-307: los rozhoduje, kdo kope jako prvni. Pojmenovane, aby
    // si vetev half-time nize odvodila kopajiciho v H2 z OTVIRACIHO losu, ne
    // z toho, kdo nahodou kopal posledni drive H1 (l. 1016-1017).
    rollMatchWeather(state, dice);   // l. 2551: 1. krok předzápasové sekvence
    const TeamSide openingKickingTeam = rollOpeningKickingTeam(dice, home, away);
    state.half = 1;
    state.kickingTeam = openingKickingTeam;
    setupHalf(state, home, away, state.kickingTeam, &dice);
    doKickoff();

    std::vector<Action> actions;
    int totalActions = 0;

    while (state.phase != GamePhase::GAME_OVER && totalActions < MAX_ACTIONS) {
        // The half can end without anyone taking an action. checkHalfOver was
        // only ever consulted at the end of executeAction, but the kickoff
        // advances the receiving team's turn number by itself
        // (kickoff_handler.cpp) -- so a touchdown scored on turn 8 was
        // followed by a kickoff that bumped the receiver to turn 9, and the
        // ninth turn was played out before anything asked whether the half
        // was over. Measured on the 08-11 corpus: 9 such turns across 120
        // games. Riot can do the same by pushing the marker forward.
        //
        // This matters more than its frequency: every schedule in the dwarf
        // drill is arithmetic over exactly eight turns.
        if (state.phase == GamePhase::PLAY && checkHalfOver(state)) {
            state.phase = (state.half >= 2) ? GamePhase::GAME_OVER
                                            : GamePhase::HALF_TIME;
            continue;
        }

        // Handle touchdown → setup + kickoff
        if (state.phase == GamePhase::TOUCHDOWN) {
            // The scoring team kicks off next, not simply "whoever didn't kick last".
            state.kickingTeam = state.getPlayer(state.ball.carrierId).teamSide;
            // Přijímajícímu nezbylo kolo ⇒ výkop se nekoná a poločas končí BEZ nové sestavy: návrat
            // z KO a Sweltering Heat se hází jen před výkopem, který se koná (ř. 1007-1012), tedy až
            // v setupHalf. OPRAVENO 02.10. (#6) — dřív setupDrive házel návrat z KO, výkop pak nebyl
            // a setupHalf házel znovu ⇒ KO hráč měl mezi poločasy dva hody.
            if (!receivingTeamHasATurnLeft(state)) {
                state.phase = (state.half >= 2) ? GamePhase::GAME_OVER : GamePhase::HALF_TIME;
                continue;
            }
            setupDrive(state, home, away, state.kickingTeam, &dice);
            doKickoff();
            continue;
        }

        // Handle half time
        if (state.phase == GamePhase::HALF_TIME) {
            state.half = 2;
            // The second half reverses the OPENING kickoff roles: the H1
            // receiver kicks. Deriving this from the current kickingTeam
            // (i.e. from the last H1 drive) handed the H2 ball back to
            // whichever team scored last in H1.
            state.kickingTeam = opponent(openingKickingTeam);
            setupHalf(state, home, away, state.kickingTeam, &dice);
            doKickoff();
            continue;
        }

        // Get available actions
        actions.clear();
        getAvailableActions(state, actions);

        if (actions.empty()) {
            // No actions available — force end turn
            Action endTurn;
            endTurn.type = ActionType::END_TURN;
            executeMeasured(state, endTurn, dice);
            totalActions++;
            continue;
        }

        // Select action using appropriate policy
        ActionSelector& policy = (state.activeTeam == TeamSide::HOME)
                                    ? homePolicy : awayPolicy;
        Action chosen = policy(state);

        // Execute
        executeMeasured(state, chosen, dice);
        totalActions++;
    }

    result.homeScore = state.homeTeam.score;
    result.awayScore = state.awayTeam.score;
    result.totalActions = totalActions;

    return result;
}

// Helper: take a snapshot of the board state for replay
static TurnLog captureTurnSnapshot(const GameState& state) {
    TurnLog turn;
    turn.half = state.half;
    turn.turnNumber = state.getTeamState(state.activeTeam).turnNumber;
    turn.activeTeam = state.activeTeam;
    turn.homeScore = state.homeTeam.score;
    turn.awayScore = state.awayTeam.score;

    // Board (players + ball) — shared with policy-decision logging
    BoardSnapshot board = captureBoardSnapshot(state);
    turn.homePlayers = std::move(board.homePlayers);
    turn.awayPlayers = std::move(board.awayPlayers);
    turn.ballX = board.ballX;
    turn.ballY = board.ballY;
    turn.ballHeld = board.ballHeld;
    turn.ballCarrierId = board.ballCarrierId;
    turn.weather = state.weather;
    turn.kickoffBallInAir = state.kickoffBallInAir;

    // ⭐ 27.08.: jmenovatel k počtu aktivací -- kdo NA ZAČÁTKU kola jednat mohl.
    // Bez něj je „aktivovali jsme tři" nečitelné: tři z jedenácti je jiná věc
    // než tři ze čtyř, co zbyli na hřišti.
    {
        int elig = 0;
        state.forEachOnPitch(state.activeTeam, [&](const Player& p) {
            if (p.canAct()) ++elig;
        });
        turn.eligibleAtStart = static_cast<int8_t>(std::min(elig, 127));
        turn.activatedCount = 0;
        turn.movedCount = 0;
    }

    // K9b (08-18): odpor v koridoru se počítá KAŽDÉ kolo, nezávisle na tom,
    // jestli běžel plánovač klece. Jen pro naše kolo a jen když držíme míč --
    // jinak predikát nedává smysl a zapisuje se -1 (N/A), ne nula.
    if (state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& car = state.getPlayer(state.ball.carrierId);
        if (car.teamSide == state.activeTeam) {
            turn.corridorResistance =
                static_cast<int8_t>(corridorResistance(state, car, state.activeTeam));
            turn.corridorStrength =
                static_cast<int16_t>(corridorStrength(state, car, state.activeTeam));
            // Tempo -- viz cage_advance.h. Razítkuje se KAŽDÉ kolo, protože
            // plánovač, kde to dosud žilo, v produkci neběží.
            TempoSnapshot t = tempoSnapshot(state, car, state.activeTeam);
            turn.requiredPace = t.required;
            turn.achievablePace = t.achievable;
            turn.distToEndzone = t.distToEndzone;
            // T5.34 (27.08.): krytí nosiče se razítkuje ze STEJNÉHO důvodu --
            // měřidlo nesmí viset na tom, jestli se rozhoduje.
            CageSnapshot cg = cageSnapshot(state, car, state.activeTeam);
            turn.cageCorners = cg.corners;
            turn.cageCornersMarked = cg.cornersMarked;
            turn.cageOrthoOccupied = cg.orthoOccupied;
            turn.cageOrthoOurs = cg.orthoOurs;
            turn.cageAheadOccupied = cg.aheadOccupied;
            turn.cageAheadOurs = cg.aheadOurs;
            turn.carrierTz = cg.carrierTz;
            {   // hrozba s maskou AKTIVNÍ strany — jako ji vidí její řadič (A/B s OPP_FEATURES_OFF; review 30.11. nález 3)
                SideFeatureScope scope(state.activeTeam);
                turn.carrierThreat = static_cast<float>(blitzThreat(state, car));
            }
        } else {
            turn.corridorResistance = -1;
            turn.corridorStrength = -1;
            // Nebezpečí klece NA KONCI tahu držitele (uživatel 30.11.2026: „vždy zaznamenej nebezpečí klece — ať je vždy
            //   poznat nejen počet rohů, ale i nebezpečí blitze na nosiče“): soupeř je na tahu ⇒ jeho nejlepší rána na nosiče
            //   teď, s maskou strany NOSIČE (tak ji odhaduje její řadič). Čte se u záznamu následujícího po tahu držitele.
            SideFeatureScope scope(car.teamSide);
            turn.carrierThreatOpp = static_cast<float>(blitzThreat(state, car));
        }
    }

    return turn;
}

LoggedGameResult simulateGameLogged(const TeamRoster& home, const TeamRoster& away,
                                    ActionSelector homePolicy, ActionSelector awayPolicy,
                                    DiceRollerBase& dice) {
    GameState state;
    LoggedGameResult logged;

    constexpr int MAX_ACTIONS = 5000;

    auto doKickoff = [&]() { resolveKickoff(state, dice, nullptr); };

    // First half
    // Los stejne jako v simulateGame(); viz komentar tam.
    rollMatchWeather(state, dice);   // l. 2551: 1. krok předzápasové sekvence
    const TeamSide openingKickingTeam = rollOpeningKickingTeam(dice, home, away);
    state.half = 1;
    state.kickingTeam = openingKickingTeam;
    // Události kuchaře ze setupHalf (jen když nějaký je) se připojí k záznamu kola, které po rozestavení začne.
    std::vector<GameEvent> setupEvents;
    setupHalf(state, home, away, state.kickingTeam, &dice, &setupEvents);
    doKickoff();

    std::vector<Action> actions;
    std::vector<GameEvent> turnEvents;
    int totalActions = 0;
    TeamSide lastActiveTeam = state.activeTeam;
    int lastTurnNumber = state.getTeamState(state.activeTeam).turnNumber;
    bool lastBallInAir = state.kickoffBallInAir;

    // Capture initial state features + first turn snapshot
    {
        StateLog log;
        log.perspective = state.activeTeam;
        extractFeatures(state, log.perspective, log.features);
        logged.states.push_back(log);

        logged.turnLogs.push_back(captureTurnSnapshot(state));
        for (auto& ev : setupEvents)
            if (ev.type == GameEvent::Type::MASTER_CHEF) logged.turnLogs.back().events.push_back(ev);
        setupEvents.clear();
        resetTurnPlanRecord();
    }

    while (state.phase != GamePhase::GAME_OVER && totalActions < MAX_ACTIONS) {
        // The half can end without anyone taking an action. checkHalfOver was
        // only ever consulted at the end of executeAction, but the kickoff
        // advances the receiving team's turn number by itself
        // (kickoff_handler.cpp) -- so a touchdown scored on turn 8 was
        // followed by a kickoff that bumped the receiver to turn 9, and the
        // ninth turn was played out before anything asked whether the half
        // was over. Measured on the 08-11 corpus: 9 such turns across 120
        // games. Riot can do the same by pushing the marker forward.
        //
        // This matters more than its frequency: every schedule in the dwarf
        // drill is arithmetic over exactly eight turns.
        if (state.phase == GamePhase::PLAY && checkHalfOver(state)) {
            state.phase = (state.half >= 2) ? GamePhase::GAME_OVER
                                            : GamePhase::HALF_TIME;
            continue;
        }

        if (state.phase == GamePhase::TOUCHDOWN) {
            // Mark touchdown in current turn log
            if (!logged.turnLogs.empty()) {
                logged.turnLogs.back().touchdown = true;
            }
            // The scoring team kicks off next, not simply "whoever didn't kick last".
            state.kickingTeam = state.getPlayer(state.ball.carrierId).teamSide;
            // Přijímajícímu nezbylo kolo ⇒ výkop se nekoná a poločas končí BEZ nové sestavy: návrat
            // z KO a Sweltering Heat se hází jen před výkopem, který se koná (ř. 1007-1012), tedy až
            // v setupHalf. OPRAVENO 02.10. (#6) — dřív setupDrive házel návrat z KO, výkop pak nebyl
            // a setupHalf házel znovu ⇒ KO hráč měl mezi poločasy dva hody.
            if (!receivingTeamHasATurnLeft(state)) {
                state.phase = (state.half >= 2) ? GamePhase::GAME_OVER : GamePhase::HALF_TIME;
                continue;
            }
            setupDrive(state, home, away, state.kickingTeam, &dice);
            doKickoff();
            continue;
        }

        if (state.phase == GamePhase::HALF_TIME) {
            state.half = 2;
            // H2 reverses the OPENING kickoff roles, not the last H1 drive;
            // see the comment in simulateGame().
            state.kickingTeam = opponent(openingKickingTeam);
            setupHalf(state, home, away, state.kickingTeam, &dice, &setupEvents);
            doKickoff();
            continue;
        }

        // Check if turn changed — log features at turn boundaries
        TeamSide curTeam = state.activeTeam;
        int curTurn = state.getTeamState(curTeam).turnNumber;
        // Bonusové kolo Blitz! (ř. 1334-1341) je nové kolo, i když se tým ani číslo kola nemění:
        // po TD kope skórující tým a výkop jeho `turnNumber` nehýbe. OPRAVENO 02.10. — Blitz! po TD
        // se slil do záznamu kola, ve kterém padl TD.
        const bool blitzStarts = state.kickoffBallInAir && !lastBallInAir;
        lastBallInAir = state.kickoffBallInAir;
        if (curTeam != lastActiveTeam || curTurn != lastTurnNumber || blitzStarts) {
            StateLog log;
            log.perspective = curTeam;
            extractFeatures(state, log.perspective, log.features);
            logged.states.push_back(log);

            // Save previous turn events and start new turn log
            logged.turnLogs.push_back(captureTurnSnapshot(state));
            for (auto& ev : setupEvents)
            if (ev.type == GameEvent::Type::MASTER_CHEF) logged.turnLogs.back().events.push_back(ev);
            setupEvents.clear();
            turnEvents.clear();
            resetTurnPlanRecord();   // the planner writes it during this turn

            lastActiveTeam = curTeam;
            lastTurnNumber = curTurn;
        }

        actions.clear();
        getAvailableActions(state, actions);

        if (actions.empty()) {
            Action endTurn;
            endTurn.type = ActionType::END_TURN;
            executeAction(state, endTurn, dice, nullptr);
            totalActions++;
            continue;
        }

        ActionSelector& policy = (state.activeTeam == TeamSide::HOME)
                                    ? homePolicy : awayPolicy;
        Action chosen = policy(state);

        // Execute with event capture
        turnEvents.clear();
        noteRealDodge4(state, chosen);   // P157d měřidlo (jen skutečně hraná akce)
        executeAction(state, chosen, dice, &turnEvents);

        // Append events to current turn log
        if (!logged.turnLogs.empty()) {
            auto& curLog = logged.turnLogs.back();
            // The planner runs once per team-turn, inside the policy call
            // above; take the record the first time it appears.
            const TurnPlanRecord& rec = currentTurnPlanRecord();
            if (!curLog.plan.written) curLog.plan = rec;
            curLog.cagePhases |= rec.cagePhases;   // fáze se v tahu mění (zvednutí → klec → výběh)
            curLog.decisions.assign(rec.decisions, rec.decisions + rec.decisionCount);
            for (auto& ev : turnEvents) {
                curLog.events.push_back(ev);
                if (ev.type == GameEvent::Type::TURNOVER) curLog.turnover = true;
                if (ev.type == GameEvent::Type::TOUCHDOWN) curLog.touchdown = true;
            }
            // ⭐ 27.08.: kolik našich už v tomhle kole jednalo. Počítá se ZE
            // STAVU, ne z událostí -- aktivace, která neudělala nic viditelného
            // (hráč se postavil a zůstal), je pořád utracená aktivace, a právě
            // ta nás zajímá. Přepočet po každé akci; na konci kola v tom čísle
            // zůstane finální stav, ať kolo skončilo jakkoli.
            if (curLog.eligibleAtStart >= 0) {
                int acted = 0;
                state.forEachOnPitch(curLog.activeTeam, [&](const Player& p) {
                    if (p.hasActed) ++acted;
                });
                curLog.activatedCount = static_cast<int8_t>(std::min(acted, 127));
                // ...a z nich ti, kdo opravdu změnili pole. Aktivace není užitek.
                std::set<int> movers;
                for (auto& ev : curLog.events) {
                    if (ev.type != GameEvent::Type::PLAYER_MOVE &&
                        ev.type != GameEvent::Type::DODGE &&
                        ev.type != GameEvent::Type::GFI &&
                        ev.type != GameEvent::Type::LEAP) continue;
                    if (ev.playerId <= 0) continue;
                    if (state.getPlayer(ev.playerId).teamSide != curLog.activeTeam) continue;
                    movers.insert(ev.playerId);
                }
                curLog.movedCount = static_cast<int8_t>(std::min<size_t>(movers.size(), 127));
            }
        }

        totalActions++;
    }

    logged.result.homeScore = state.homeTeam.score;
    logged.result.awayScore = state.awayTeam.score;
    logged.result.totalActions = totalActions;

    return logged;
}

} // namespace bb
