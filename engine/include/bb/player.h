#pragma once

#include "bb/enums.h"
#include "bb/position.h"
#include "bb/player_stats.h"
#include <bitset>
#include <cstdint>

namespace bb {

class SkillSet {
    std::bitset<128> bits_;
public:
    bool has(SkillName s) const { return bits_.test(static_cast<size_t>(s)); }
    void add(SkillName s) { bits_.set(static_cast<size_t>(s)); }
    void remove(SkillName s) { bits_.reset(static_cast<size_t>(s)); }
    int count() const { return static_cast<int>(bits_.count()); }
    void clear() { bits_.reset(); }
    bool operator==(const SkillSet& o) const { return bits_ == o.bits_; }
};

struct Player {
    int id = 0;                     // 1-22
    TeamSide teamSide = TeamSide::HOME;
    PlayerState state = PlayerState::OFF_PITCH;
    Position position{0, 0};
    PlayerStats stats{};
    SkillSet skills;
    // Static roster-template label (replay logging only, no gameplay effect);
    // points into the static TeamRoster data, cheap to copy with the state.
    const char* positionName = "";
    // P351: hodnota hráče v tisících ze soupisky (PlayerTemplate::cost) — váha zásahu bombou.
    int16_t cost = 0;
    // Animosity (ř. 7796-7811): rasa ze soupisky (PlayerTemplate::race).
    Race race = Race::NONE;
    int8_t movementRemaining = 0;
    bool hasMoved = false;
    // BB2016 l. 703-708: "All face-down players are turned face up at the END
    // of their team's next turn... Note that a player may not turn face up on
    // the turn they are Stunned."  The flip therefore belongs at END of turn,
    // and must skip anyone stunned during that very turn. Cleared for the
    // active team in resetPlayersForNewTurn, so a player stunned during the
    // OPPONENT's turn has it clear by the start of his own turn and flips at
    // that turn's end -- while one stunned during his own team's turn keeps
    // the flag through it and flips a turn later.
    bool stunnedThisTurn = false;
    bool hasActed = false;
    bool usedBlitz = false;
    // BB2016 ř. 347-350: v blitzu „one block during the move“. Po bloku zůstává aktivace otevřená
    // (M1/N10, smí dál běžet), takže `usedBlitz` sám neříká, zda už blokoval (15.10.2026: engine
    // nabízel druhý BLOCK). Nastavuje resolveBlock u bloku v blitzu, nuluje se s `usedBlitz`.
    bool blitzBlockThrown = false;
    bool lostTacklezones = false;
    // M3/N12 (29.08.2026): `lostTacklezones` nese DVE ruzne delky trvani a na
    // tu delsi byl kratky. Hypnotic Gaze (r. 8185-8188) konci "until the START
    // OF HIS NEXT ACTION or the drive ends", takze reset na zacatku kola je
    // spravne. Bone-head (r. 7983-7986) a Really Stupid (r. 8402-8405) ale
    // trvaji "until he manages to ROLL A 2 OR BETTER at the start of a future
    // Action or the drive ends" -- ty zacatek kola NEKONCI.
    // `lostTacklezones` zustava ucinnym priznakem (cte ho patnact mist),
    // `bigGuyStupefied` drzi tu delsi dobu a rika resetu, at ho nechá být.
    bool bigGuyStupefied = false;
    bool proUsedThisTurn = false;
    // BB2016 l. 8573 a spol.: "Immediately after declaring an ACTION with this
    // player, roll a D6" -- JEDNOU za akci, ne za každé pole. Náš vícepolový
    // pohyb je N akcí MOVE, takže se hod dělal N-krát. Dokud ležící big guy
    // nikdy nejednal, nevadilo to; P45 to probudilo (oprava 21.08.).
    bool bigGuyCheckedThisTurn = false;
    // BB2016 l. 8089-8090 (Dodge): "the player may only re-roll ONE failed
    // Dodge roll PER TURN"; l. 8541-8542 (Sure Feet): "may only use the Sure
    // Feet skill once per turn". attemptRoll dosud žádný stav za kolo nemělo,
    // takže se rerollovalo neomezeně -- a nadržovalo to dodge týmům
    // (skaven, wood-elf) proti nám (oprava 21.08.).
    // BB2016 l. 8573-8579 (Take Root): na 1 "his MA is considered 0 UNTIL A
    // DRIVE ENDS, or he is Knocked Down or Placed Prone". Do 24.08.2026 tenhle
    // stav v enginu NEEXISTOVAL -- zakorenění platilo jen na tu jednu akci a
    // priste Treeman zase normalne chodil. Zaroven zakorenený hráč "may not Go
    // For It, be pushed back for any reason, or use any skill that would allow
    // him to move out of his current square", a smi blokovat sousedy BEZ
    // follow-upu (l. 8580-8582).
    bool rooted = false;
    // Q3 krok B (31.08.2026): "vstal v tomhle kole VEDLE stojiciho soupere".
    // Meridla do dneska pocitala jen NABIDKU a PROVEDENI vstani, tedy nas
    // vlastni tah. Doktrina uzivatele (20.08.) ale tvrdi neco o SOUPEROVE
    // ODPOVEDI -- ze takovy hrac uz nestoji blitz, ale da se srazit BLOKEM
    // ZDARMA, a blok je NEOMEZENY zdroj. To se z nabidky precist neda.
    // Priznak proto prezije do souperova kola a smaze se az na zacatku
    // naseho dalsiho, takze blok v mezicase se da zaucotvat spravne vetvi.
    bool stoodUpNextToEnemy = false;
    // Leap, BB2016 l. 8283: "A player may only use the Leap skill ONCE PER TURN."
    bool leapUsedThisTurn = false;
    bool dodgeRerollUsedThisTurn = false;
    // Break Tackle, r. 7987-7991: "may only be used ONCE PER TURN" (P77,
    // 30.09.2026, vzor PHP 6a6537ef). Nastavi se pri prvnim uhybu, ve kterem
    // se Sila opravdu pouzila misto Obratnosti.
    bool breakTackleUsedThisTurn = false;
    // P71 (30.09.2026), Blood Lust r. 7922-7947, vzor PHP 9e980cac: na 1 je
    // upir HLADOVY -- akci dokonci a nakrmi se az na jejim KONCI (pred
    // prihravkou, predanim a TD). Krmeni resi `feedBloodlust`, volane z
    // `executeAction` na konci aktivace.
    bool bloodlustHungry = false;
    bool sureFeetRerollUsedThisTurn = false;
    // Sweltering Heat (package G, 2026-08-10): "Roll a D6 for each player on
    // the pitch at the end of a drive. On a roll of 1 the player collapses and
    // may not be set up for the next kick-off." One drive out, then back --
    // unlike a KO there is no recovery roll, so it needs its own flag rather
    // than a PlayerState.
    bool outNextSetup = false;
    // Was he actually placed on the pitch for the drive currently being
    // played? Secret Weapon ejection needs this as a fact rather than an
    // inference: a player can sit in the KO box across a drive boundary --
    // a bribe at the end of one drive leaves him in the game but off the
    // field for the next -- and inferring "he must have played" from a KO
    // state would send off a man who never took the field (user, 2026-08-11).
    bool playedThisDrive = false;

    bool hasSkill(SkillName s) const { return skills.has(s); }
    // Smí dovednost POUŽÍT? P365 (12.12.2026): ř. 7832-7834 „A Ball & Chain player may never use the Diving Tackle,
    // Frenzy, Kick-Off Return, Leap, Pass Block or Shadowing skills“ — dřív se nekontrolovalo. PHP `smiPouzit`.
    // Review 12.12.2026 (M2): zakořeněný (ř. 8578-8579 „move out of his current square or be Placed Prone“) a po Bone
    // Head / Hypnotic Gaze („may not … voluntarily move“, ř. 7984-7986, 8186-8187) nepoužije pohybové dovednosti.
    bool canUseSkill(SkillName s) const {
        if (!hasSkill(s)) return false;
        const bool moveOrProne = s == SkillName::DivingTackle || s == SkillName::KickOffReturn || s == SkillName::Leap ||
                                 s == SkillName::PassBlock || s == SkillName::Shadowing;
        if (moveOrProne && (rooted || lostTacklezones)) return false;
        return !hasSkill(SkillName::BallAndChain) || (!moveOrProne && s != SkillName::Frenzy);
    }

    // P68 (30.09.2026), vzor PHP `MatchPlayerDTO::withState`: kazda zmena
    // stavu jde tudy. Zakorenení konci, "when he is Knocked Down or Placed
    // Prone" (r. 8574-8576) -- tedy PRECHODEM do nestojiciho stavu, hned.
    // ⛔ Ne podle toho, ze hrac nestoji: lezici se muze zakorenit sam
    // (ohlasi akci, hodi 1) a to zakorenení trva, dokud ho nikdo nesrazi.
    void setState(PlayerState s) {
        state = s;
        if (s != PlayerState::STANDING) rooted = false;
    }

    bool isOnPitch() const { return bb::isOnPitch(state); }

    // P93 (30.09.2026): "smi zacit akci" -- BEZ ohledu na ztracene zony.
    // Gaze, Bone-head i Really Stupid trvaji "until the START of his next /
    // a future ACTION" (r. 8185-8188, 7983-7986, 8402-8405), takze akci
    // ohlasit smi; zony mu vrati `regainTacklezonesAtActionStart` a kontrola
    // pred akci je pripadne vezme znovu. Vzor PHP (`ActionResolver.php:202`).
    // Zda hrac MA zony, se pta primo na `lostTacklezones`.
    bool canAct() const {
        return bb::canAct(state) && !hasActed;
    }

    // M13 (31.08.2026) -- BB2016 r. 669-676: "While Prone, the player ... may
    // do nothing before standing up at a cost of three squares of his movement
    // WHEN HE NEXT TAKES AN ACTION. ... The player may take any Action other
    // than a Block Action."
    // ⇒ LEZICI HRAC SMI DEKLAROVAT AKCI. `canAct()` to zakazovalo vsem, protoze
    // v nem splyvaji DVE ruzne otazky: "smi tenhle hrac zacit akci?" a "stoji
    // (ma tacklezonu, jde chytit, jde asistovat, jde ho blokovat)?" -- na tu
    // druhou se `canAct` pta na desitkach mist (pass_handler, gaze_handler,
    // move_handler, block_handler asistence), a tam PRONE patri dal ven.
    // Proto novy predikat misto zmeny stareho; rules_engine.cpp:70 si na to
    // splynuti stezoval uz driv.
    // ⛔ STUNNED ne: r. 690 pousti vstani jen z Prone.
    bool canDeclareAction() const {
        return (state == PlayerState::STANDING || state == PlayerState::PRONE)
               && !hasActed;   // P93: ztracene zony akci nebrani (viz canAct)
    }

    // P79/P93 (30.09.2026): zacatek AKCE vraci ztracene zony -- gaze konci
    // "until the start of his next Action" (r. 8185-8188), Bone-head a Really
    // Stupid se hazi znovu "at the start of a future Action" a pri neuspechu
    // je vezmou zpet. Plati jen pro cerstvou aktivaci (hrac jeste nic
    // neudelal), ne pro dalsi krok vicepoloveho pohybu.
    void regainTacklezonesAtActionStart() {
        if (!hasMoved && !hasActed) lostTacklezones = false;
    }

    bool canMove() const {
        return bb::canAct(state) && !lostTacklezones && movementRemaining > 0;
    }
};

} // namespace bb
