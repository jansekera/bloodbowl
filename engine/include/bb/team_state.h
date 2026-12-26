#pragma once

#include "bb/enums.h"
#include <cstdint>

namespace bb {

struct TeamState {
    TeamSide side = TeamSide::HOME;
    int score = 0;
    int rerolls = 0;
    // Leader (ř. 8259-8268, 25.12.2026): Leader přehoz (0/1) MIMO `rerolls` — smí se použít jen s hráčem s Leader na
    //   hřišti (`canUseTeamReroll`, helpers.h); kuchař ho nebere (dává se až po kuchaři), o poločase se dává znovu.
    int leaderRerolls = 0;
    bool rerollUsedThisTurn = false;
    int turnNumber = 0;
    bool blitzUsedThisTurn = false;
    bool passUsedThisTurn = false;
    // 2026-08-17 (P4/P26): hand-off has its OWN per-turn allowance. CRP,
    // HANDING-OFF: "The Hand-Off Action is added to the list of Actions like
    // Move, Block, Blitz and Pass. A coach may only declare one Hand-Off Action
    // per turn." Until now both shared passUsedThisTurn, so a pass blocked the
    // hand-off and a hand-off blocked the pass -- and CHAIN_SCORE, which is a
    // pass followed by a hand-off, was offered 270 times over 3000 games and
    // could never once complete.
    bool handOffUsedThisTurn = false;
    bool foulUsedThisTurn = false;
    bool hasApothecary = false;
    bool apothecaryUsed = false;
    // P287 (10.11.2026): úplatky (ř. 2871-2879, Get the Ref ř. 1270-1282) — každý jednou za zápas;
    // vyhozený hlavní trenér (Argue the call na 1, ř. 1091-1102) už neprotestuje a má −1 na Brilliant Coaching.
    int bribes = 0;
    bool headCoachEjected = false;
    // P374 (15.12.2026): tým hraje za Khemri, Necromantic, Undead nebo Vampire — proti němu Stakes +1 k brnění při
    //   Stab (ř. 8504-8508). Nastavuje buildTeam ze jména soupisky.
    bool stakesTarget = false;

    void resetForNewTurn() {
        rerollUsedThisTurn = false;
        blitzUsedThisTurn = false;
        passUsedThisTurn = false;
        handOffUsedThisTurn = false;
        foulUsedThisTurn = false;
    }
};

} // namespace bb
