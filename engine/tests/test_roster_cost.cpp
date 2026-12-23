// P351 (8.12.2026): cena hráče v soupisce (uživatel: „cena hráče musí být v soupisce - podle toho je sestaven tým
// s TV“). PlayerTemplate::cost = hodnota hráče v tisících: cena pozice z tabulek týmů v rules_bb2016.txt + dokoupené
// skilly (20 normal, 30 double) + 30 za +MA — týž účet jako komentáře TV v roster.cpp. Hráč v zápase ji nese v
// Player::cost (z buildTeam).
#include <gtest/gtest.h>
#include "bb/game_simulator.h"
#include "bb/game_state.h"
#include "bb/roster.h"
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
    return hraci + r.rerolls * r.rerollCost + (r.hasApothecary ? 50 : 0) + 50 * r.bribes;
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
             {"human", 1200, 1370}, {"dwarf", 1500, 1720}, {"woodelf", 1500, 1730}, {"skaven", 1500, 1700},
             {"orc", 1500, 1690}, {"human", 1500, 1690}, {"goblin", 1500, 1690}, {"chaos", 1500, 1680}})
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
