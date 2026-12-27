#pragma once

#include "bb/player_stats.h"
#include "bb/player.h"
#include <cstdint>
#include <string>

namespace bb {

struct PlayerTemplate {
    PlayerStats stats;
    SkillSet skills;
    int8_t quantity;  // max count on roster
    // P351 (8.12.2026): hodnota hráče v tisících — cena pozice z tabulek týmů (rules_bb2016.txt) + dokoupené skilly
    // (20 normal, 30 double) + 30 za +MA; týž účet jako TV soupisek. Uživatel: „cena hráče musí být v soupisce“.
    int16_t cost = 0;
    // Positional label for replay logs (e.g. "Blitzer +Guard"). Last field
    // with a default so the many name-less base-roster initializers stay
    // valid; currently only the TV1200 training rosters are labeled.
    const char* name = "";
    // P407d (uživatel 23.12.2026: „doomdivera na lavičku“): řádek výslovně na lavičku — jeho hráči jedenáctku nezačínají,
    //   sedí na místech lavičky místo řádku 0 (nastoupí jako náhradníci). Jen výslovně: soupisky s víc než 11 specialisty
    //   (základní orkové, nemrtví) dál přebytek zahazují (kontrola P407d, nález M1).
    bool bench = false;
    // Animosity (ř. 7796-7811): rasa pozice — vyplněná u soupisek s Animosity (podsvětí, Chaos Pact) a u hvězd (STAR).
    Race race = Race::NONE;
};

struct TeamRoster {
    const char* name;
    PlayerTemplate positionals[14];  // max 14 řádků (07.10.2026: lidé TV1500 jich mají 9; P407d 23.12.: goblini 13)
    int positionalCount;
    int rerollCost;  // in thousands
    bool hasApothecary;
    // P287 (10.11.2026): počet týmových přehozů a úplatků (ř. 2871-2879) ze soupisky; dřív všem napevno 3 přehozy.
    int rerolls = 3;
    int bribes = 0;
    // Halfling Master Chef (ř. 2883-2891): na začátku každého poločasu 3D6, každá 4+ ⇒ +1 týmový přehoz a soupeři −1
    //   („only if they have any left to lose“). Krok 1 (25.12.2026): mechanika; P423 (27.12.2026):
    //   zapnutý u Human B a Halfling B (TV1500).
    bool masterChef = false;
};

const TeamRoster& getHumanRoster();
const TeamRoster& getOrcRoster();
const TeamRoster& getSkavenRoster();
const TeamRoster& getDwarfRoster();
const TeamRoster& getWoodElfRoster();
const TeamRoster& getChaosRoster();
const TeamRoster& getChaosRoster1500();   // uživatel 2.12.2026 (TV 1510)
const TeamRoster& getUndeadRoster();
const TeamRoster& getLizardmenRoster();
const TeamRoster& getDarkElfRoster();
const TeamRoster& getHalflingRoster();
const TeamRoster& getNorseRoster();
const TeamRoster& getHighElfRoster();
const TeamRoster& getVampireRoster();
const TeamRoster& getAmazonRoster();
const TeamRoster& getNecromanticRoster();
const TeamRoster& getBretonianRoster();
const TeamRoster& getKhemriRoster();
const TeamRoster& getGoblinRoster();
const TeamRoster& getChaosDwarfRoster();
const TeamRoster& getOgreRoster();
const TeamRoster& getNurgleRoster();
const TeamRoster& getProElfRoster();
const TeamRoster& getSlannRoster();
const TeamRoster& getUnderworldRoster();
const TeamRoster& getKhorneRoster();
const TeamRoster& getChaosPactRoster();

// Lookup roster by name (case-insensitive)
const TeamRoster* getRosterByName(const std::string& name);

// Lookup developed (skilled) roster for a given team value.
// tv >= 1200 returns a TV~1200 developed variant for supported races
// (orc, human, dwarf, skaven); otherwise falls back to the base roster.
const TeamRoster* getDevelopedRoster(const std::string& name, int tv);
// P374 (15.12.2026): hraje tým za Khemri, Necromantic, Undead nebo Vampire? Stakes ř. 8506-8508 „against any player
//   playing for a Khemri, Necromantic, Undead or Vampire team“ — jméno soupisky začíná rasou.
bool isStakesTarget(const TeamRoster& roster);
// Halfling Master Chef (ř. 2883-2885): hobiti 100, ostatní 300 (v tisících); bez kuchaře 0. Hobiti = jméno soupisky
//   začíná „Halfling“ (jako isStakesTarget).
int masterChefCost(const TeamRoster& roster);

// Classify roster speed based on average MA of an 11-player team
RosterSpeed classifyRosterSpeed(const TeamRoster& roster);

} // namespace bb
