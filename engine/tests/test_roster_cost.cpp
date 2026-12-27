// P351 (8.12.2026): cena hráče v soupisce (uživatel: „cena hráče musí být v soupisce - podle toho je sestaven tým
// s TV“). PlayerTemplate::cost = hodnota hráče v tisících: cena pozice z tabulek týmů v rules_bb2016.txt + dokoupené
// skilly (20 normal, 30 double) + 30 za +MA — týž účet jako komentáře TV v roster.cpp. Hráč v zápase ji nese v
// Player::cost (z buildTeam).
#include <gtest/gtest.h>
#include "bb/game_simulator.h"
#include "bb/game_state.h"
#include "bb/roster.h"
#include "bb/policies.h"
#include "bb/dice.h"
#include <algorithm>
#include <string>
#include <vector>

using namespace bb;

namespace {

const std::vector<std::string> kBase = {
    "human", "orc", "skaven", "dwarf", "woodelf", "chaos", "undead", "lizardmen", "darkelf", "halfling", "norse",
    "highelf", "vampire", "amazon", "necromantic", "bretonnian", "khemri", "goblin", "chaosdwarf", "ogre", "nurgle",
    "proelf", "slann", "underworld", "khorne", "chaospact"};

int cenaPozice(const TeamRoster& r, const char* jmeno) {
    for (int i = 0; i < r.positionalCount; ++i)
        if (std::string(r.positionals[i].name) == jmeno) return r.positionals[i].cost;
    ADD_FAILURE() << "pozice " << jmeno << " v " << r.name << " chybí";
    return -1;
}

// TV jako v komentářích roster.cpp: jedenáctka na hřišti po setupHalf + týmové rerolly + lékárník 50 + úplatky 50.
int hodnotaTymu(const TeamRoster& r) {
    GameState s;
    setupHalf(s, r, r);
    int hraci = 0, naHristi = 0;
    s.forEachOnPitch(TeamSide::HOME, [&](const Player&) { ++naHristi; });
    EXPECT_EQ(naHristi, 11) << r.name;
    // P401 (uživatel 22.12.2026; pravidla ř. 2288-2294): TV = VŠICHNI hráči, kteří za tým nastoupí v příštím zápase,
    //   i náhradníci na lavičce — dřív jen 11 na hřišti. Úplatky zůstávají (uživatel 22.12.: kupují se vždy před zápasem
    //   kvůli vyrovnání TV).
    for (int i = 0; i < GameState::SQUAD_SIZE; ++i) hraci += s.getPlayer(GameState::squadId(TeamSide::HOME, i)).cost;
    // P423 (27.12.2026): + kuchař (ř. 2883-2885: hobiti 100, ostatní 300)
    return hraci + r.rerolls * r.rerollCost + (r.hasApothecary ? 50 : 0) + 50 * r.bribes + masterChefCost(r);
}

}  // namespace

TEST(RosterCost, EveryTemplateOfEveryRosterHasAValue) {
    int sablon = 0;
    auto over = [&](const TeamRoster& r) {
        for (int i = 0; i < r.positionalCount; ++i) {
            EXPECT_GT(r.positionals[i].cost, 0) << r.name << " šablona " << i;
            ++sablon;
        }
    };
    for (const auto& n : kBase) over(*getRosterByName(n));
    for (int tv : {1200, 1500})
        for (const char* n : {"orc", "human", "dwarf", "skaven", "woodelf", "goblin", "chaos", "dwarf-nw", "woodelf-agile", "orc-mb"})
            over(*getDevelopedRoster(n, tv));
    // P421: orkové B jen na TV1500 (zkušební tým P418) — pod 1500 nejsou
    ASSERT_NE(getDevelopedRoster("orc-b", 1500), nullptr);
    EXPECT_EQ(getDevelopedRoster("orc-b", 1200), nullptr);
    over(*getDevelopedRoster("orc-b", 1500));
    // P421c: lidé B jen na TV1500
    ASSERT_NE(getDevelopedRoster("human-b", 1500), nullptr);
    EXPECT_EQ(getDevelopedRoster("human-b", 1200), nullptr);
    over(*getDevelopedRoster("human-b", 1500));
    // P421b: hobiti B jen na TV1500; „halfling“ na TV1500 zůstává základní soupiska (beze změny)
    ASSERT_NE(getDevelopedRoster("halfling-b", 1500), nullptr);
    EXPECT_EQ(getDevelopedRoster("halfling-b", 1200), nullptr);
    over(*getDevelopedRoster("halfling-b", 1500));
    EXPECT_EQ(getDevelopedRoster("halfling", 1500), getRosterByName("halfling"));
    EXPECT_GT(sablon, 150) << "pozitivní kontrola: prošly se všechny soupisky";
}

TEST(RosterCost, BasePositionsCostWhatTheRulesSay) {
    // tabulky týmů: Human ř. 8878-8883, Goblin ř. 8818-8832, Skaven ř. 9039
    const TeamRoster& h = getHumanRoster();
    EXPECT_EQ(h.positionals[0].cost, 50);   // Linemen 50'000
    EXPECT_EQ(h.positionals[1].cost, 60);   // Catchers 60'000 (P321: dřív se počítalo 70)
    EXPECT_EQ(h.positionals[2].cost, 70);   // Throwers 70'000
    EXPECT_EQ(h.positionals[3].cost, 90);   // Blitzers 90'000
    EXPECT_EQ(h.positionals[4].cost, 140);  // Ogre 140'000
    const TeamRoster& g = getGoblinRoster();
    for (int i = 0; i < g.positionalCount; ++i) {
        if (g.positionals[i].stats.strength == 5) {
            EXPECT_EQ(g.positionals[i].cost, 110) << "Troll 110'000";
        }
        if (g.positionals[i].skills.has(SkillName::BallAndChain)) {
            EXPECT_EQ(g.positionals[i].cost, 70) << "Fanatic 70'000";
        }
    }
    const TeamRoster& sk = getSkavenRoster();
    for (int i = 0; i < sk.positionalCount; ++i) {
        if (sk.positionals[i].stats.movement == 9) {
            EXPECT_EQ(sk.positionals[i].cost, 80) << "Gutter Runner 80'000";
        }
    }
}

TEST(RosterCost, BoughtSkillsAddTwentyNormalAndThirtyDouble) {
    // Orc Blitzer 80, normal GS (ř. 9072): Block startovní, +Guard (Strength) 20 ⇒ 100
    const TeamRoster& o = *getDevelopedRoster("orc", 1200);
    EXPECT_EQ(cenaPozice(o, "Blitzer +Guard"), 100);
    EXPECT_EQ(cenaPozice(o, "Blitzer ball-hunter"), 120);        // +Strip Ball +Tackle (General, normal) 2×20
    EXPECT_EQ(cenaPozice(o, "Black Orc +Guard+Block"), 120);     // Black Orc 80, normal GS (ř. 9071): Guard i Block 20
    // Goblin Troll 110, normal S: Block (General) double 30, Guard a Piling On (Strength, ř. 8158, 8361) normal 20
    const TeamRoster& g = *getDevelopedRoster("goblin", 1500);
    EXPECT_EQ(cenaPozice(g, "Troll +Block+Guard"), 160);
    EXPECT_EQ(cenaPozice(g, "Pogoer +Sure Feet+Side Step"), 110);   // Sure Feet je Agility (ř. 8539), ne General
    EXPECT_EQ(cenaPozice(g, "Ripper Bolgrot (star)"), 270);          // star player ř. 8836-8838
}

TEST(RosterCost, PlayersInTheMatchCarryTheirValueAndAddUpToTheTeamValue) {
    // komentáře TV v roster.cpp počítají 11 na hřišti + rerolly + lékárník + úplatky (bez lavičky); test od P401 i lavičku; lidé
    // 1270/1490 (P400: +Sure Feet) a goblini 1470
    // po P321 (Catcher 60k, Doom Diver a 'Ooligan v jedenáctce), ne starší 1290/1490/1490
    struct Ocek { const char* rasa; int tv; int hodnota; };
    for (const Ocek& o : std::vector<Ocek>{
             // P401 (22.12.2026): + 2 náhradníci na lavičce (řádek 0 soupisky); bez lavičky (11 na hřišti) bylo
             //   1330/1340/1200/1360/1270 a TV1500 1560/1530/1540/1530/1490/1470/1540
             {"dwarf", 1200, 1470}, {"woodelf", 1200, 1480}, {"skaven", 1200, 1300}, {"orc", 1200, 1460},
             // P400 (22.12.2026): + Sure Feet ⇒ dwarf +30, woodelf +20, orc +30, human +20, chaos +30;
             // P400b: orc +MB +Tackle (+40), human +Accurate +Diving Catch (+40), goblin 3. přehoz (+60)
             // P407b (23.12.2026): + Kick jednomu hráči (+20) všem TV1500 kromě goblinů (čeká na kouče)
             // P433 (uživatel 27.12.2026, pásmo 1700–1720 lavičkou): woodelf −20 (náhradník bez Blocku), orc, orc-b, human +20,
             //   chaos +20 (náhradník se skillem navíc)
             {"human", 1200, 1370}, {"dwarf", 1500, 1720}, {"woodelf", 1500, 1710}, {"skaven", 1500, 1700},
             // P407d (23.12.2026): goblini Goblin +SS+SF+Kick 110 v jedenáctce místo Doom Divera (60), ten na lavičce místo
             //   goblina +SS+SF (80) ⇒ 1690 + 50 − 20 = 1720
             {"orc", 1500, 1710}, {"human", 1500, 1710}, {"goblin", 1500, 1720}, {"chaos", 1500, 1700},
             // P421 (23.12.2026): orkové B (zkušební P418) − Lineman +Wrestle+Tackle 90 − Blitzer +Guard 100 + Troll 110
             //   + Goblin +SF+Sprint 80 ⇒ stejně jako orkové 1690; P433 + náhradník +Block ⇒ 1710
             {"orc-b", 1500, 1710},
             // P421c (24.12.2026): lidé B − Ogre +Block 170 + Lineman +Block 70 − 2× Wrestle 20 (jedenáctka 1210), lavička
             //   2× Lineman +Block 140, 0 přehozů, lékárník 50 ⇒ 1400; P423 (27.12.2026) + kuchař 300 ⇒ 1700
             {"human-b", 1500, 1700},
             // P421b (uživatel 23.12.2026): hobiti B — jedenáctka 1250 (2× Treeman 170, Deeproot 300, Puggy 140, 60, 2× 70, 60,
             //   3× 70), lavička 2× Halfling 30 = 60, 4 přehozy 240, lékárník 50 ⇒ 1600; P423 + kuchař 100 ⇒ 1700
             {"halfling-b", 1500, 1700},
             // P421i (kouč 27.12.2026: „U2 – mutace“, „C4 Minotaur a Ogre, 20 guard“): 13 hráčů + 3 přehozy po 70 + lékárník
             //   50. Ceny z tabulek ř. 9137-9146 a 9175-9189 (normal +20, double +30), vlastní součet hráčů:
             //   podsvětí 180+150+160+130+140+90+90+100+80+4×80 = 1440 ⇒ 1700; Chaos Pact 180+170+180+90+130+80+110+90+110
             //   +100+3×70 = 1450 ⇒ 1710
             {"underworld", 1500, 1700}, {"chaospact", 1500, 1710}})
        EXPECT_EQ(hodnotaTymu(*getDevelopedRoster(o.rasa, o.tv)), o.hodnota) << o.rasa << " TV" << o.tv;
}

// P400 (uživatel 22.12.2026: „v ostatních týmech taky někdo ať má sure feet“): každá jedenáctka TV1500 má aspoň jednoho
//   hráče se Sure Feet (skaven Gutter Runner, goblini Pogoer a Scrappa; od P400 i Runner, Catcher, Thrower, Beastman).
TEST(RosterCost, EveryTv1500ElevenHasASureFeetPlayer) {
    for (const char* race : {"dwarf", "woodelf", "skaven", "orc", "human", "goblin", "chaos"}) {
        const TeamRoster* r = getDevelopedRoster(race, 1500);
        ASSERT_NE(r, nullptr) << race;
        GameState state;
        setupHalf(state, *r, *r);
        int sureFeet = 0;
        state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { sureFeet += p.hasSkill(SkillName::SureFeet); });
        EXPECT_GE(sureFeet, 1) << race;
    }
}

// P407d (uživatel 23.12.2026: „doomdivera na lavičku místo něj“): goblini TV1500 — v jedenáctce Goblin +SS+SF+Kick, ne
//   Doom Diver; ten sedí na lavičce (první místo), druhé místo lavičky dál řádek 0. Řádek `bench` je výslovný: soupisky
//   s víc než 11 specialisty (základní orkové, nemrtví) lavičku nemění (kontrola P407d, nález M1) — hlídá druhá část.
TEST(RosterCost, P407dGoblinKickerPlaysAndDoomDiverSitsOnTheBench) {
    const TeamRoster* r = getDevelopedRoster("goblin", 1500);
    ASSERT_NE(r, nullptr);
    GameState s;
    setupHalf(s, *r, *r);
    int kickOnPitch = 0, diverOnPitch = 0;
    s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        kickOnPitch += p.hasSkill(SkillName::Kick);
        diverOnPitch += p.hasSkill(SkillName::Swoop);
    });
    EXPECT_EQ(kickOnPitch, 1) << "kopáč hraje";
    EXPECT_EQ(diverOnPitch, 0) << "Doom Diver nezačíná";
    std::vector<std::string> bench;
    for (int i = GameState::STARTERS; i < GameState::SQUAD_SIZE; ++i)
        bench.push_back(s.getPlayer(GameState::squadId(TeamSide::HOME, i)).positionName);
    ASSERT_EQ(bench.size(), 2u);
    EXPECT_EQ(bench[0], "Doom Diver");
    EXPECT_EQ(bench[1], "Goblin +Side Step+Sure Feet");
    // ostatní soupisky lavičku nemění: tam sedí jen řádek 0 — všechny TV, i základní soupisky s víc než 11 specialisty
    int checked = 0;
    for (int tv : {0, 1000, 1200, 1500})
        for (const char* race : {"dwarf", "woodelf", "skaven", "orc", "human", "chaos", "undead", "goblin", "halfling",
                                 "lizardmen", "darkelf", "norse", "highelf", "amazon", "necromantic", "ogre", "nurgle"}) {
            const TeamRoster* o = tv ? getDevelopedRoster(race, tv) : getRosterByName(race);
            if (!o || (tv == 1500 && std::string(race) == "goblin")) continue;
            GameState t;
            setupHalf(t, *o, *o);
            // P433 (27.12.2026): u TV1500 woodelf, orc, human, chaos (a orc-b, tady neprochází) je první náhradník řádek
            //   `bench` — hlídá P433AllTv1500TeamsWithinTwentyAndOnlyTheBenchChanged; tady jen druhé místo
            const std::string rs(race);
            const bool p433 = tv == 1500 && (rs == "woodelf" || rs == "orc" || rs == "human" || rs == "chaos");
            for (int i = GameState::STARTERS + (p433 ? 1 : 0); i < GameState::SQUAD_SIZE; ++i) {
                const Player& p = t.getPlayer(GameState::squadId(TeamSide::HOME, i));
                EXPECT_EQ(p.cost, o->positionals[0].cost) << race << " TV" << tv;
                EXPECT_EQ(p.stats.movement, o->positionals[0].stats.movement) << race << " TV" << tv;
                ++checked;
            }
        }
    EXPECT_GT(checked, 60) << "pozitivní kontrola: prošly se soupisky";
}

// P421c (kontrola 24.12.2026, nález 3): lidé B mají 0 týmových přehozů — i ve hře po rozestavení poločasu;
//   pozitivní kontrola: lidé A tamtéž 3.
TEST(RosterCost, P421cHumanBHasNoRerollsInPlay) {
    for (const char* name : {"human-b", "human"}) {
        GameState s;
        setupHalf(s, *getDevelopedRoster(name, 1500), *getDevelopedRoster("orc", 1500), TeamSide::AWAY);
        EXPECT_EQ(s.getTeamState(TeamSide::HOME).rerolls, std::string(name) == "human-b" ? 0 : 3) << name;
        EXPECT_EQ(s.getTeamState(TeamSide::AWAY).rerolls, 3) << "orkové beze změny";
    }
}

// P421b: hobiti B mají 4 týmové přehozy i ve hře; pozitivní kontrola: orkové 3. Jedenáctka 1250, hráči 1310 (vlastní součet).
TEST(RosterCost, P421bHalflingBHasFourRerollsInPlayAndTheAgreedEleven) {
    GameState s;
    setupHalf(s, *getDevelopedRoster("halfling-b", 1500), *getDevelopedRoster("orc", 1500), TeamSide::AWAY);
    EXPECT_EQ(s.getTeamState(TeamSide::HOME).rerolls, 4);
    EXPECT_EQ(s.getTeamState(TeamSide::AWAY).rerolls, 3);
    int jedenactka = 0, hraci = 0;
    s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { jedenactka += p.cost; });
    for (int i = 0; i < GameState::SQUAD_SIZE; ++i) hraci += s.getPlayer(GameState::squadId(TeamSide::HOME, i)).cost;
    EXPECT_EQ(jedenactka, 1250);
    EXPECT_EQ(hraci, 1310);
}

// Halfling Master Chef (ř. 2883-2885): hobiti 100, ostatní 300, bez kuchaře 0.
TEST(RosterCost, MasterChefCost) {
    TeamRoster hobiti = getHalflingRoster();
    TeamRoster hobitiB = *getDevelopedRoster("halfling-b", 1500);
    TeamRoster lide = getHumanRoster();
    EXPECT_EQ(masterChefCost(hobiti), 0);
    EXPECT_EQ(masterChefCost(lide), 0);
    hobiti.masterChef = hobitiB.masterChef = lide.masterChef = true;
    EXPECT_EQ(masterChefCost(hobiti), 100);
    EXPECT_EQ(masterChefCost(hobitiB), 100);
    EXPECT_EQ(masterChefCost(lide), 300);
}

// P421i (kouč 27.12.2026): soupisky TV1500 podsvětí U2 a Chaos Pact C4 — všech 13 hráčů (11 + lavička) jsou pozice
//   základní soupisky téže rasy (MA/ST/AG/AV, rasa pro Animosity ř. 7796-7811, startovní skilly) a počty drží limity
//   (podsvětí ř. 9137-9146: Skaven Linemen/Throwers/Blitzers 0-2, Warpstone Troll 0-1, goblini 0-12 podle Teams of Legend;
//   Chaos Pact ř. 9175-9189: Marauder 0-12, renegáti a velcí po 0-1). Hráč se přiřadí k nejbohatší šabloně, jejíž startovní
//   skilly má (Skaven Thrower před Linemanem). Pozitivní kontrola: TV1500 orkové B mají Trolla a Goblina, které základní
//   soupiska podsvětí nezná ⇒ proti ní neprojdou.
namespace {
std::vector<std::string> mimoLimity(const TeamRoster& r, const TeamRoster& zaklad) {
    GameState s;
    setupHalf(s, r, r);
    std::vector<int> pocet(zaklad.positionalCount, 0);
    std::vector<std::string> chyby;
    for (int i = 0; i < GameState::SQUAD_SIZE; ++i) {
        const Player& p = s.getPlayer(GameState::squadId(TeamSide::HOME, i));
        int best = -1;
        for (int t = 0; t < zaklad.positionalCount; ++t) {
            const PlayerTemplate& z = zaklad.positionals[t];
            if (z.stats.movement != p.stats.movement || z.stats.strength != p.stats.strength
                || z.stats.agility != p.stats.agility || z.stats.armour != p.stats.armour || z.race != p.race)
                continue;
            bool podmnozina = true;
            for (int k = 0; k < static_cast<int>(SkillName::SKILL_COUNT); ++k)
                if (z.skills.has(static_cast<SkillName>(k)) && !p.hasSkill(static_cast<SkillName>(k))) podmnozina = false;
            if (podmnozina && (best < 0 || z.skills.count() > zaklad.positionals[best].skills.count())) best = t;
        }
        if (best < 0) chyby.push_back(std::string("bez pozice: ") + p.positionName);
        else ++pocet[best];
    }
    for (int t = 0; t < zaklad.positionalCount; ++t)
        if (pocet[t] > zaklad.positionals[t].quantity)
            chyby.push_back("řádek " + std::to_string(t) + ": " + std::to_string(pocet[t]) + " > " + std::to_string(zaklad.positionals[t].quantity));
    return chyby;
}
}  // namespace

TEST(RosterCost, P421iUnderworldAndChaosPactSquadsArePositionsOfTheBaseRosterWithinLimits) {
    for (const char* rasa : {"underworld", "chaospact"}) {
        const TeamRoster* r = getDevelopedRoster(rasa, 1500);
        ASSERT_NE(r, nullptr) << rasa;
        ASSERT_NE(r, getRosterByName(rasa)) << rasa << ": TV1500 má vlastní soupisku, ne základní";
        EXPECT_EQ(mimoLimity(*r, *getRosterByName(rasa)), std::vector<std::string>{}) << rasa;
        EXPECT_EQ(r->rerolls, 3) << rasa;
        EXPECT_EQ(r->rerollCost, 70) << rasa;   // ř. 9146, 9190
    }
    EXPECT_FALSE(mimoLimity(*getDevelopedRoster("orc-b", 1500), *getRosterByName("underworld")).empty())
        << "pozitivní kontrola: cizí soupiska neprojde";
    // pozitivní kontrola limitu: výplň a lavička (řádek 0) ze Skaven Linemanů ⇒ víc než 0-2
    const TeamRoster* u = getDevelopedRoster("underworld", 1500);
    ASSERT_NE(u, nullptr);
    TeamRoster prekroceno = *u;
    prekroceno.positionals[0] = getRosterByName("underworld")->positionals[1];
    EXPECT_FALSE(mimoLimity(prekroceno, *getRosterByName("underworld")).empty()) << "pozitivní kontrola: 0-2 překročeno";
}

// P423 (uživatel 27.12.2026: „ano kuchaře doplň“): kuchař jen u Human B a Halfling B (TV1500) a v živé hře opravdu hází —
//   čítač takeMasterChef po celé hře: poločasů s kuchařem = 2 na tým s kuchařem. Pozitivní kontrola: lidé a hobiti bez „-b“
//   a orkové kuchaře nemají (0 poločasů s kuchařem).
TEST(RosterCost, P423MasterChefOnlyForTheBTeamsAndRollsInLivePlay) {
    for (const char* rasa : {"human-b", "halfling-b"})
        EXPECT_TRUE(getDevelopedRoster(rasa, 1500)->masterChef) << rasa;
    for (const char* rasa : {"human", "orc", "dwarf", "woodelf", "skaven", "goblin", "chaos", "orc-b", "underworld",
                             "chaospact"})
        EXPECT_FALSE(getDevelopedRoster(rasa, 1500)->masterChef) << rasa;
    EXPECT_FALSE(getHalflingRoster().masterChef);
    EXPECT_FALSE(getHumanRoster().masterChef);

    struct Hra { const char* domaci; const char* hoste; long polocasuD; long polocasuH; };
    for (const Hra& h : std::vector<Hra>{{"halfling-b", "orc", 2, 0}, {"orc", "human-b", 0, 2},
                                         {"human-b", "halfling-b", 2, 2}, {"orc", "human", 0, 0}}) {
        long c[12];
        takeMasterChef(c);   // vynulovat
        DiceRoller dice(7);
        auto pol = [&dice](const GameState& s) { return randomPolicy(s, dice); };
        simulateGame(*getDevelopedRoster(h.domaci, 1500), *getDevelopedRoster(h.hoste, 1500), pol, pol, dice);
        takeMasterChef(c);
        EXPECT_EQ(c[0], h.polocasuD) << h.domaci << " × " << h.hoste;
        EXPECT_EQ(c[4], h.polocasuH) << h.domaci << " × " << h.hoste;
        EXPECT_EQ(c[8] + c[9] + c[10] + c[11], h.polocasuD + h.polocasuH) << "histogram = počet hodů";
    }
}

// P433 (uživatel 27.12.2026: „Dej rozdíl na max 20“, „Ano úprav TV s pomocí úprav lavičky jak píšeš“): všechny týmy TV1500
//   (vč. béček s kuchařem) v pásmu 1700–1720; změna jen na lavičce — první náhradník (squad index 11) má upravený skill,
//   druhý (12) je dál řádek 0. Pozitivní kontrola pásma: bez P433 by woodelf 1730 a chaos 1680 (rozdíl 50).
TEST(RosterCost, P433AllTv1500TeamsWithinTwentyAndOnlyTheBenchChanged) {
    int lo = 100000, hi = 0;
    for (const char* rasa : {"dwarf", "woodelf", "skaven", "orc", "human", "goblin", "chaos", "orc-b", "human-b", "halfling-b",
                             "underworld", "chaospact"}) {
        const int tv = hodnotaTymu(*getDevelopedRoster(rasa, 1500));
        lo = std::min(lo, tv);
        hi = std::max(hi, tv);
    }
    EXPECT_EQ(lo, 1700);
    EXPECT_EQ(hi, 1720);
    // skilly náhradníka: přesně Block / Tackle podle návrhu (cena se v soupisce píše ručně — hlídá i skilly, kontrola P433)
    struct Lav { const char* rasa; const char* nahradnik; int cena; bool block; bool tackle; };
    for (const Lav& l : std::vector<Lav>{{"woodelf", "Lineman", 70, false, false}, {"orc", "Lineman +Block", 70, true, false},
                                         {"orc-b", "Lineman +Block", 70, true, false},
                                         {"human", "Lineman +Block+Tackle", 90, true, true},
                                         {"chaos", "Beastman +Block", 80, true, false}}) {
        GameState s;
        setupHalf(s, *getDevelopedRoster(l.rasa, 1500), *getDevelopedRoster("orc", 1500), TeamSide::AWAY);
        const Player& p = s.getPlayer(GameState::squadId(TeamSide::HOME, GameState::STARTERS));
        EXPECT_FALSE(p.isOnPitch()) << l.rasa;
        EXPECT_EQ(std::string(p.positionName), l.nahradnik) << l.rasa;
        EXPECT_EQ(p.cost, l.cena) << l.rasa;
        EXPECT_EQ(p.hasSkill(SkillName::Block), l.block) << l.rasa;
        EXPECT_EQ(p.hasSkill(SkillName::Tackle), l.tackle) << l.rasa;
        int naHristi = 0;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& q) { naHristi += std::string(q.positionName) == p.positionName; });
        EXPECT_EQ(naHristi, 0) << l.rasa << ": náhradník se do jedenáctky nedostal";
    }
}
