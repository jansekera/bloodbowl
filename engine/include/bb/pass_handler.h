#pragma once

#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include <vector>

namespace bb {

ActionResult resolvePass(GameState& state, int passerId, Position target,
                         DiceRollerBase& dice, std::vector<GameEvent>* events);

ActionResult resolveHandOff(GameState& state, int giverId, int receiverId,
                            DiceRollerBase& dice, std::vector<GameEvent>* events);

// Animosity (ř. 7796-7811): na koho smí házeč po hodu 1 přesměrovat přihrávku / předávku — STOJÍCÍ spoluhráči (jako nabídka přihrávky / předávky, rules_engine.cpp), na které
// se Animosity nevztahuje (táž rasa, hvězda), a na které akce jde z místa („no more movement is allowed“): předávka vedle,
// přihrávka legální cíl (`passTargetLegal`). Pořadí = pořadí id. PHP `Animosity::kandidati`.
std::vector<int> animosityTargets(const GameState& state, const Player& giver, bool handOff);
// Čítač (pozitivní kontrola, kumulativní, vynuluje se přečtením): [0] hodů Animosity, [1] z nich 1 (odmítnutí),
// [2] přesměrováno na spoluhráče téže rasy. Řádek výpisu `mcts_cli` „Animosity:“, Python `take_animosity`.
void takeAnimosityCounts(long* out3);

// Dump-Off (ř. 8093-8103; P375 14.12.2026, dřív v C++ chyběl — P311): rychlá přihrávka nosiče, na kterého soupeř hlásí
// blok, „neither team's turn ends as a result of the throw“. Vrací true = hráč týmu na tahu sražen Pass Blockem
// (turnover až po bloku). Stojící spoluhráči v dosahu rychlé přihrávky (ř. 8094) = `dumpOffCandidates`.
bool resolveDumpOff(GameState& state, int throwerId, Position target, int blockerId, DiceRollerBase& dice,
                    std::vector<GameEvent>* events);
std::vector<int> dumpOffCandidates(const GameState& state, const Player& carrier);

// Zachycení hodu (ř. 1761-1785) — sdílí přihrávka a bomba (P264, 9.11.2026).
// Cíl hodu na zachycení pro hráče `p` (7 − AG + 2 a modifikátory, ořez 2..6).
int interceptionTarget(const GameState& state, const Player& p);
// Nejpravděpodobnější způsobilý soupeř házeče v koridoru pravítka (jen jeden smí zkusit); -1 = nikdo.
int pickInterceptor(const GameState& state, const Player& passer, Position target);
// Smí `p` z pole `at` zachytit hod `from` → `to` (ř. 1761-1771)? Stojí, zóna, ruce, blíž k oběma koncům než délka, pás
// pravítka. Jedno místo pro výběr zachycujícího i legální cíl Pass Block (P363; PHP `PassResolver::smiZachytit`).
bool canInterceptAt(const Player& p, Position at, Position from, Position to);
// Pass Block (P363, ř. 8338-8360): pohyby hráčů soupeře házeče s Pass Block (ne `blockerId`); true = hráč srážen ve
// vlastním tahu (turnover po dohrání akce). Volá přihrávka před zachycením.
bool resolvePassBlock(GameState& state, const Player& passer, Position target, DiceRollerBase& dice,
                      std::vector<GameEvent>* events, int blockerId);
// Legální cíle Pass Block hráče `p` (ř. 8347-8350) do 3 kroků, každý s nejbezpečnější cestou (součin šancí úhybů),
// seřazené od nejlepšího pro AI (hodnota × šance − pád; shoda = dřív nalezená cesta), nejvýš 30. AI jde do prvního, jen
// když je lepší než zůstat (`aiMoves`). P385 A4: nabídka otázky PASS_BLOCK_TARGET; PHP `PassBlockResolver::legalniCile`.
struct PassBlockTarget {
    Position at;
    std::vector<Position> path;
    double chance;
    double expected;
};
struct PassBlockTargets {
    std::vector<PassBlockTarget> targets;
    bool aiMoves = false;
};
PassBlockTargets passBlockTargets(const GameState& state, const Player& p, Position from, Position to);
// Hod na zachycení (Catch přehodí neúspěch, Safe Throw házeče může úspěch zrušit). Stav míče nemění.
bool rollInterception(GameState& state, const Player& passer, int interceptorId, DiceRollerBase& dice,
                      std::vector<GameEvent>* events);

} // namespace bb
