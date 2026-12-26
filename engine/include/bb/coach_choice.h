#pragma once

#include "bb/enums.h"
#include "bb/position.h"
#include <exception>
#include <vector>

namespace bb {

// P130 (12.10.2026): rozhodnutí, která v živé partii dělá KOUČ, ne engine --
// přehoz (týmový / Pro) a volitelné použití skillu (BB2016 l. 985, 1820
// "Skill use is not mandatory"; l. 987 i v tahu soupeře).
//
// Engine se uprostřed akce neumí zastavit a počkat, proto: volající předá
// frontu odpovědí; když akce narazí na otázku a fronta je prázdná, vyhodí
// CoachChoicePending. Volající vrátí stav i kostky do stavu před akcí,
// zeptá se, odpověď přidá na konec fronty a akci spustí znovu -- se stejnými
// kostkami dojde na totéž místo a pokračuje. Výsledek přehozu tak předem
// nevidí nikdo.
//
// Režim platí jen uvnitř CoachChoiceScope (jedna akce živé partie). Mimo něj
// se engine chová jako dosud ⇒ AI, měření i `tahai` beze změny.
enum class CoachQuestion : int {
    REROLL = 0,          // neúspěšný hod: nechat / tým / Pro
    PRO_GATE_REROLL = 1, // hod na Pro 1-3: nechat / tým (l. 8385-8389)
    BLOCK_REROLL = 2,    // kostky bloku, po KAŽDÉM hodu: nechat / tým / Pro
    PASS_REROLL = 3,     // nepřesná přihrávka nebo fumble: nechat / tým / Pro
    USE_DODGE = 4,       // Defender Stumbles: použít Dodge?
    // 5 neobsazeno: Block při Both Down zůstává automatický (uživatel 12.10.:
    // odmítnout ho nic nepřináší -- s Blockem spadne jen útočník).
    USE_WRESTLE = 6,     // Both Down: použít Wrestle?
    USE_STAND_FIRM = 7,  // odtlačení: zůstat stát?
    USE_SIDE_STEP = 8,   // odtlačení: vybrat pole sám?
    BLOCK_FACE = 9,      // kterou z hozených kostek vzít; odpověď = index BlockDiceFace
    // P201 (14.10.2026):
    USE_FOLLOW_UP = 10,  // po odtlačení: následovat? (l. 606-611 "coach must decide")
    USE_APOTHECARY = 11, // použít lékárníka? roll = CasualtyResult, nebo -1 u KO (l. 1200-1210)
    APOTHECARY_PICK = 12, // který výsledek platí: 0 = první (roll), 1 = druhý (target)
    // P200 (1), 14.10.2026: Kick-Off Return (ř. 8249-8256 "may use"). playerId = hráč, roll = počet
    // nabízených polí, target = dopad míče x*100+y; odpověď 0 = nepoužít, i = i-té pole
    // z kickoffReturnSquares (seřazená od nejlepšího pro AI).
    KICKOFF_RETURN = 13,
    // Uživatel 14.10.: víc oprávněných nositelů KOR ⇒ napřed KDO. playerId = -1, roll = počet,
    // target = dopad x*100+y; odpověď 0 = nikdo, i = i-tý z kickoffReturnCandidates.
    KICKOFF_RETURN_PLAYER = 14,
    // P222 (20.10.2026): útočník s Grabem při odtlačení (ř. 8149 "may choose"); playerId =
    // útočník, otherId = odtlačený. Ptá se jen, když Grab platit může (Block Action / blok B&C,
    // volné pole vedle soupeře, bez Side Step obránce). Pole pak volí příkaz `push`.
    USE_GRAB = 15,
    // Uživatel 30.10.2026: hráč s Diving Catch, když míč z přihrávky, výkopu nebo vhazování (ne odraz)
    // dopadá na prázdné pole v jeho tackle zóně (ř. 8065-8071 "can attempt"). playerId = hráč, target =
    // pole dopadu x*100+y, roll = počet DALŠÍCH kandidátů, otherId = hráč, který už se pokouší (-1 = nikdo).
    // Ptá se kouče hráče, i v tahu soupeře; víc kandidátů = otázka na každého (varianta B, divingCatchAttempt).
    USE_DIVING_CATCH = 16,
    // P251b (uživatel 7.11.2026: „přehoz bomby se má člověka ptát“): fumble bomby (Bombardier). playerId = házeč,
    // roll = kostka, target = cíl hodu. Odpověď: nechat / tým / Pro (jako PASS_REROLL). Nepřesná bomba se neptá.
    BOMB_REROLL = 17,
    // P272 (uživatel 9.11.2026: „player must try to catch and if success throw — na ptaní mi z toho vyplývá — kam hodit
    // po chycení“): hráč kouče chytil / zachytil bombu a musí ji hned hodit dál (ř. 7961-7963). playerId = držitel,
    // roll = počet nabízených polí (bombRethrowCandidates), target = jeho pole x*100+y. Odpověď 0 = jako AI (= pole 1),
    // i = i-té pole nabídky. Chytání samo je povinné ⇒ na to se neptá.
    BOMB_RETHROW_TARGET = 18,
    // P291 (uživatel 10.11.2026: „udělej ať se zeptá — člověk může některého hráče preferovat, ať zůstane“): rozhodčí
    // vylučuje hráče kouče (faul ř. 1878-1884, tajná zbraň na konci drive) — úplatek (ř. 2871-2879) / Argue the call
    // (ř. 1091-1102)? playerId = hráč, otherId = 1 faul / 0 tajná zbraň, roll = úplatků v zásobě, target = 1 trenér smí
    // protestovat. Odpověď = bitová volba: 0 nic, 1 úplatek, 2 protest, 3 obojí (pořadí určuje druh výroku).
    REFEREE_CALL = 19,
    // P309 (uživatel 20.11.2026): útočník s Juggernautem v blitzu hodil Both Down (ř. 8191-8195 "may choose to treat
    // a 'Both Down' result as if a 'Pushed' result has been rolled instead"). playerId = útočník, otherId = obránce.
    // Odpověď 1 = brát jako Pushed, 0 = nechat Both Down.
    USE_JUGGERNAUT = 20,
    // P310 (uživatel 24.11.2026): Piling On (ř. 8361-8371 "may use", za týmový přehoz). playerId = útočník,
    // otherId = sražený, roll = 1 brnění vydrželo (přehodit brnění) / 2 zranění Stunned (přehodit zranění).
    // Odpověď 1 = použít, 0 = ne.
    USE_PILING_ON = 21,
    // 14.12.2026 (review 12. 12. L8, uživatel „3 přidej dotaz taky“): Diving Tackle (ř. 8072-8085 „may use … after an
    // opposing player attempts to dodge“) — jen hod, který skok obrátí. playerId = skokan, otherId = úhybající,
    // roll = kostka, target = cíl bez skoku. Víc skokanů ⇒ otázka na každého, dokud jeden neskočí. 1 = skočit, 0 = ne.
    USE_DIVING_TACKLE = 22,
    // P366a (14.12.2026, uživatel „2 a ano“): Ball & Chain po krocích MA — jít GFI? (ř. 7817-7819 „You may then GFI …
    // if you wish“). playerId = B&C. 1 = jít, 0 = konec pohybu.
    USE_BNC_GFI = 23,
    // 14.12.2026 (uživatel „bb nachystej všech 5 bodů … jako volitelné“): Shadowing (ř. 8455-8469). Víc stínujících ⇒
    // „only one … may attempt“: otázka na každého (seřazeni podle MA), dokud jeden nezkusí — playerId = stínující,
    // otherId = utíkající, 1 = zkusit, 0 = ne. Jediný stínující zkouší bez otázky (pokus nic nestojí).
    SHADOWING_ATTEMPT = 24,
    // Po úspěšném hodu („may move into the square vacated“): playerId = stínující, otherId = utíkající, target = pole
    // x*100+y; 1 = vstoupit, 0 = zůstat.
    USE_SHADOWING = 25,
    // 14.12.2026: Break Tackle (ř. 7987-7991 „may use his Strength instead of his Agility … once per turn“) — před hodem
    // úhybu — od 15.12.2026 PO hodu (P378), jen když hod se Silou projde a s Obratností ne. playerId = úhybající,
    // roll = hod, target = cíl bez Break Tackle. 1 = použít, 0 = šetřit.
    USE_BREAK_TACKLE = 26,
    // 14.12.2026: Kick (ř. 8211-8213 „you may choose to halve the number of squares that the ball scatters“) — po hodu
    // rozptylu. roll = D6, target = dopad s půlením x*100+y, otherId = dopad bez půlení x*100+y. 1 = půlit, 0 = celý.
    USE_KICK = 27,
    // 14.12.2026 (P375): Dump-Off (ř. 8093-8095 „allows the player to make a Quick Pass“) — komu nosič před blokem hodí.
    // playerId = nosič, otherId = útočník, roll = počet kandidátů (dumpOffCandidates), target = doporučení AI (0 = nic,
    // i = i-tý). Odpověď 0 = nehodit, i = i-tý kandidát.
    DUMP_OFF_TARGET = 28,
    // 15.12.2026 (P376): pole výkopu (ř. 261-264 „the coach of the kicking team places the ball in any square in the
    // opponent's half“). Pole se zadá předem `setManualKickTarget` (příkaz partie); bez něj otázka: target = pole, které
    // by zvolil engine (x*100+y). Odpověď 0 = vzít pole enginu.
    KICK_TARGET = 29,
    // P385 A4 (uživatel 19.12.2026 „doplň otázky kouči“) — tři volby, které PHP web už má (P372, P367):
    // Touchback (ř. 280-282 „the receiving coach … must give the ball to any player in his team“). playerId = -1,
    // roll = počet kandidátů (touchbackCandidates, seřazení od volby AI), target = 1 (doporučení AI = první).
    // Odpověď 0 = volba AI, i = i-tý kandidát. Jediný kandidát ⇒ bez otázky. Odmítnout nejde.
    TOUCHBACK_PLAYER = 30,
    // Pass Block (ř. 8338-8342 „is allowed to move up to three squares“) — kam hráč půjde. playerId = hráč s Pass
    // Block, otherId = házeč, roll = počet cílů (passBlockTargets, od nejlepšího pro AI, nejvýš 30; pole v
    // CoachChoicePending::squares), target = doporučení AI (1 = první cíl, 0 = zůstat). Odpověď 0 = zůstat, i = i-tý cíl
    // nejbezpečnější cestou. Bez legálního cíle bez otázky.
    PASS_BLOCK_TARGET = 31,
    // Natočení šablony Ball & Chain (ř. 7810-7812 „the coach … places the throw-in template“) před každým krokem.
    // playerId = B&C, target = směr AI (1..4 = ballAndChainDirections), roll = 4. Odpověď 0 = směr AI, i = i-tý směr.
    BNC_ORIENTATION = 32,
    // Animosity (ř. 7796-7811, uživatel 25.12.2026): na 1 hráč odmítne dát míč spoluhráči jiné rasy; „the coach may
    // choose to change the target of the pass/hand-off to another team-mate of the same race“. playerId = házeč,
    // otherId = původní příjemce, roll = počet kandidátů (animosityTargets; pole v CoachChoicePending::squares),
    // target = doporučení AI (0 = míč si nechat). Odpověď 0 = nechat si míč (bez turnoveru), i = i-tý kandidát.
    ANIMOSITY_TARGET = 33
};

namespace CoachAnswer {
constexpr int NONE = 0;   // přehoz: nechat · skill: nepoužít
constexpr int TEAM = 1;   // přehoz: týmový reroll · skill: použít
constexpr int PRO = 2;    // přehoz: Pro
}

struct CoachChoicePending : std::exception {
    CoachQuestion question;
    int playerId;
    int otherId;
    int roll;      // co padlo (u bloku kostky po 3 bitech jako v události BLOCK)
    int target;    // potřeba (u bloku počet kostek)
    int options;   // bitová maska povolených odpovědí: 1 << CoachAnswer
    std::vector<Position> squares;   // nabízená pole, když je otázka nese (PASS_BLOCK_TARGET); jinak prázdné
    CoachChoicePending(CoachQuestion q, int p, int o, int r, int t, int opts, std::vector<Position> sq = {})
        : question(q), playerId(p), otherId(o), roll(r), target(t), options(opts), squares(std::move(sq)) {}
    const char* what() const noexcept override { return "coach choice pending"; }
};

// Rozhoduje za tuto stranu kouč?
bool coachDecides(TeamSide side);
// Běží akce živé partie (kterákoli strana)? Pak se přehozy zapisují do událostí.
bool coachModeOn();
// Vrátí další odpověď z fronty; je-li prázdná, vyhodí CoachChoicePending.
// Odpověď mimo `options` = std::invalid_argument.
int askCoach(CoachQuestion q, int playerId, int otherId, int roll, int target, int options,
             std::vector<Position> squares = {});

class CoachChoiceScope {
public:
    // P201 (6), 14.10.2026: `bothSides` = kouč rozhoduje za OBĚ strany (živá partie, kde druhou
    // stranu hraje ručně Claude); `side` pak určuje jen výchozí stranu pro výpis.
    CoachChoiceScope(TeamSide side, std::vector<int> answers, bool bothSides = false);
    ~CoachChoiceScope();
    CoachChoiceScope(const CoachChoiceScope&) = delete;
    CoachChoiceScope& operator=(const CoachChoiceScope&) = delete;
};

} // namespace bb
