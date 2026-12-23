#pragma once

#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include <vector>

namespace bb {

// JEDINÁ výkopová funkce enginu (od 02.10.2026; do té doby vedle ní žil `simpleKickoff`, na kterém
// běžely všechny hry, a tahle byla mrtvá cesta — viz evidence/kickoff_sjednoceni_20261002.md).
// Pořadí BB2016 ř. 1242-1248: kop, rozptyl, [Kick-Off Return ř. 8249-8256], výkopová tabulka,
// dopad (odraz / chycení / touchback). Po výsledku Blitz! skončí s kopajícím týmem na tahu a míčem
// ve vzduchu (`GameState::kickoffBallInAir`); dopad pak dodělá `resolveKickoffLanding`.
void resolveKickoff(GameState& state, DiceRollerBase& dice, std::vector<GameEvent>* events);
// P407 měřidlo: (výkopy, s hráčem s Kick, půleno, touchback); čte a nuluje.
void takeP407Kickoffs(long* out4);
// P376 (15.12.2026): pole výkopu, které zvolil kouč kopajících v živé partii (jednorázové; mimo půlku soupeře se
// nepoužije a engine se zeptá KICK_TARGET).
void setManualKickTarget(Position p);
Position manualKickTarget();   // P417: přečte bez spotřebování (ukládání voleb kouče před přehráním)
// Jeden výsledek výkopové tabulky (ř. 1265-1356); true = Blitz!. Veřejné kvůli testům (P321 Fan Favourite).
bool resolveKickoffEvent(GameState& state, KickoffEvent event, TeamSide receiving, Position& landing,
                         DiceRollerBase& dice, std::vector<GameEvent>* events);

// P200 (1): pole, kam smí hráč s Kick-Off Return jít (až 3 kroky, jen vlastní polovina, volná pole,
// z tacklezóny soupeře dál nejde; ř. 8249-8256), seřazená od nejlepšího pro AI (nejblíž míči,
// pak mimo tacklezóny, pak méně kroků), nejvýš 30 nejlepších. Výchozí pole v seznamu není.
std::vector<Position> kickoffReturnSquares(const GameState& state, int playerId, Position ballPos);

// Kdo smí Kick-Off Return použít (ř. 8249-8256): má skill, stojí, není na lajně ani v soupeřově
// zóně a má kam jít; seřazeno od nejbližšího k míči (AI bere prvního), nejvýš 30.
std::vector<int> kickoffReturnCandidates(const GameState& state, TeamSide receiving, Position ballPos);

// Touchback (ř. 280-282): kdo smí dostat míč — stojící hráči přijímajících bez No Hands (ř. 8318-8320), seřazení od
// volby AI (Sure Hands, pak nejdál od lajny kopajících; shoda = pořadí id). Prázdné = nikdo, míč doprostřed poloviny.
std::vector<int> touchbackCandidates(const GameState& state, TeamSide receiving);
// Přidělí míč při touchbacku; v živé partii se kouče přijímajících ptá TOUCHBACK_PLAYER (P385 A4).
void awardTouchback(GameState& state, TeamSide receiving, DiceRollerBase& dice, std::vector<GameEvent>* events);

// Koná se výkop? Ř. 1033-1035: „Play stops when both coaches have had eight turns each“ ⇒ přijímající
// (soupeř `state.kickingTeam`) musí mít ještě kolo. Volat PŘED `setupDrive`: návrat z KO a Sweltering
// Heat se hází jen před výkopem, který se koná (ř. 1007-1012).
bool receivingTeamHasATurnLeft(const GameState& state);

// Dopad míče po bonusovém kole Blitz!. Volá `executeAction`, jakmile kolo skončí (END_TURN nebo
// turnover); předtím `resolveEndTurn` předal tah přijímajícím.
void resolveKickoffLanding(GameState& state, DiceRollerBase& dice, std::vector<GameEvent>* events);

} // namespace bb
