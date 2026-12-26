#pragma once

#include "bb/position.h"
#include <cstdint>

namespace bb {

struct GameEvent {
    enum class Type : uint8_t {
        PLAYER_MOVE, DODGE, GFI, BLOCK, PUSH, INJURY,
        TOUCHDOWN, TURNOVER, BALL_BOUNCE, PASS, CATCH,
        PICKUP, FOUL, KICKOFF, WEATHER_CHANGE, SKILL_USED,
        KNOCKED_DOWN, ARMOR_BREAK, CASUALTY, REGENERATION,
        EJECTED, // 2026-07-21: fouler sent off on doubles -- previously
                 // reused INJURY, ambiguous in raw event logs (see
                 // evidence/foul_success_field_bug_20260721.md)
        HAND_OFF, // 2026-08-14: a hand-off used to leave no trace of its own --
                 // resolveHandOff calls resolveCatch and the log showed a bare
                 // CATCH, indistinguishable from catching a bounce or a kick.
                 // The verification run for the hand-off pricing fix therefore
                 // reported zero hand-offs in 3000 games while the carrier
                 // distribution had visibly moved, i.e. the instrument was
                 // measuring a string the engine never emits.
                 // positionally mapped in bb_module.cpp -- APPEND ONLY, or
                 // every event in already-collected corpora gets renamed.
        STAND_UP // 2026-08-21: standing up left NO trace at all -- resolveStandUp
                 // emitted nothing and action_resolver returned before
                 // resolveMoveStep, so a stand-up was invisible in the logs.
                 // The corpus therefore could not distinguish "nobody stands
                 // up" from "standing up is not logged"; it turned out to be
                 // the former (0.4 % of 280 719 prone player-turns), but only
                 // an added event can keep that honest.
                 // positionally mapped in bb_module.cpp -- APPEND ONLY.
                 ,
        LEAP // 2026-08-26 (T5.31): resolveLeap emitoval DODGE, takze skok se
             // v korpusu NEDAL odlisit od dodge -- nesel spocitat ani
             // "kolikrat se skocilo". Pritom to nejsou tytez veci: dodge ma
             // modifikatory a tackle zony, leap je holy Agility hod bez
             // modifikatoru (krome Very Long Legs). Merit rameno na skok,
             // ktery v logu vypada jako dodge, nema cenu -- proto je tohle
             // PREREKVIZITA A/B, ne kosmetika.
             ,
        FOLLOW_UP, // 2026-08-28 (M1/N10 dočtení): follow-up nastavoval
             // `att.position = defOldPos` a NEEMITOVAL NIC, takže se v korpusu
             // nedalo odlišit "nikdo nenásleduje" od "následování se neloguje"
             // -- táž třída jako STAND_UP před 21.08. Předregistrace noci
             // 27.->28.08. se na počet ODMÍTNUTÝCH follow-upů ptala a odpovědět
             // nešlo.
             // ⭐ EMITUJE SE I KDYŽ SE FOLLOW-UP NEVEZME (`success=false`).
             // Bez toho by v logu chyběl JMENOVATEL a "odmítnuto" by se
             // nedalo odlišit od "nebylo co odmítnout" -- přesně ta past,
             // do které první čtení 28.08. spadlo (dělilo všemi bloky,
             // ačkoli obránce uvolní pole jen v 80 % blitzů).
             // `from` = kde útočník stál, `to` = uvolněné pole obránce.
        BLOODLUST_FEED // P71 (30.09.2026): hladovy upir se krmi na konci akce.
             // bb_module.cpp maps this enum to names positionally, so
             // append only.
             // `playerId` = upir, `targetId` = kousnuty Thrall (-1 = zadny),
             // `success` = nakrmil se (false = rezervy + turnover). Bez teto
             // udalosti krmeni v logu nebylo videt vubec.
             ,
        REROLL // P130 (12.10.2026): tymovy prehoz / Pro nemely vlastni radek --
             // v partii 02.10. padlo 8 tymovych rerollu a ani jeden nebyl videt.
             // Emituje se JEN v zive partii (coachModeOn), aby se proudy
             // udalosti z mereni a korpusu nezmenily.
             // `roll` = druh: 0 tymovy prehoz hodu, 1 hod na Pro, 2 tymovy
             // prehoz hodu na Pro, 3 Loner neprosel (reroll propadl);
             // druh 0 a 2: `die1` = PUVODNI hod, `die2` = novy hod, `success`
             // = novy hod uspel; druh 1 a 3: `die1` = hod na Pro / Loner,
             // `success` = 4+.
             // U bloku jsou die1/die2 kostky po 3 bitech jako v BLOCK.
             ,
        APOTHECARY // P145 (13.10.2026): lekarnik se posilal jako SKILL_USED
             // s `roll` = vysledek zraneni, takze se ve vypisu partie 02.10.
             // tiskl jako skill s timtez cislem ("SKILL Block").
             // `roll` = PLATNY vysledek (CasualtyResult), `die1` / `die2` =
             // prvni / druhy vysledek + 1 (aby 0 znamenala "neuvedeno").
             ,
        CROWD_SURF // P145 (13.10.2026): vytlaceni do davu se znacilo udalosti
             // INJURY s hodem 0 ("INJURY hrac N: 0"), nerozlisitelnou od hodu
             // na zraneni. `from` = pole, ze ktereho sel hrac do davu; hod na
             // zraneni v davu nasleduje jako bezna INJURY / CASUALTY.
             // Nove typy pridavat ZA tenhle (bb_module.cpp mapuje poradim).
             ,
        KICKOFF_TABLE, // P200 (14.10.2026): hod na vykopovou tabulku nemel ve
             // vypisu nic. `roll` = 2D6, `targetId` = KickoffEvent.
        KO_RECOVERY, // P201 (13), 14.10.2026: navrat z KO pred vykopem
             // (r. 1007-1012). `playerId`, `roll` = D6, `success` = 4+ (vraci se).
        BRIBE,       // P287 (10.11.2026): úplatek (ř. 2871-2879). `playerId`, `roll` = D6, `success` = 2+.
        ARGUE_CALL,  // P287: Argue the call (ř. 1091-1102). `roll` = D6, `success` = 6 (do rezerv);
             // na 1 je trenér vyhozen.
        MASTER_CHEF  // Halfling Master Chef (ř. 2883-2891), 25.12.2026: `targetId` = strana kuchaře (0 HOME, 1 AWAY),
             // `roll` = počet 4+ (= získané přehozy), `die1` = soupeři skutečně odebráno, `die2` = hody jako
             // trojmístné číslo v pořadí hodu (např. 416).
             // Nove typy pridavat ZA tenhle (bb_module.cpp mapuje poradim).
    };

    Type type;
    int playerId = -1;
    int targetId = -1;
    Position from{};
    Position to{};
    int roll = 0;
    bool success = false;
    // 2026-07-24 (item 3.6): individual d6 faces for 2d6-composed rolls
    // (armour/injury) -- `roll` keeps carrying the final modified sum as
    // before (unchanged for all other event types), these are 0 when not
    // applicable (single-die rolls, or non-roll events). Added because
    // forensic replay analysis (e.g. reconstructing a FOUL by hand) could
    // not tell an unmodified 2d6 result apart from an assist/skill-modified
    // one using only the summed `roll` field.
    int die1 = 0;
    int die2 = 0;
};

} // namespace bb
