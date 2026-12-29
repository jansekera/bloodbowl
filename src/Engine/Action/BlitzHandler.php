<?php

declare(strict_types=1);

namespace App\Engine\Action;

use App\DTO\ActionResult;
use App\ValueObject\Raw;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\ValueObject\Position;
use App\Engine\Pathfinder;

final class BlitzHandler implements ActionHandlerInterface
{
    public function __construct(
        private readonly MoveHandler $moveHandler,
        private readonly BlockHandler $blockHandler,
        private readonly Pathfinder $pathfinder,
    ) {}

    /**
     * @param array<string, mixed> $params
     */
    public function resolve(GameState $state, array $params): ActionResult
    {
        $attackerId = Raw::int($params, 'playerId');

        $zakoreneny = $this->vstatZakorenenyBezRany($state, $attackerId);
        if ($zakoreneny !== null) {
            return $zakoreneny;
        }

        // P210 (16.10.2026): OHLASENI blitzu bez cile. `rules_bb2016.txt` r. 346-349: „The player may
        //   move … He may make one block during the move. The block may be made at any point during the
        //   move“ -- cil se pri ohlaseni nerika, hrac pak chodi kamkoli (MOVE) a ranu da, kdy chce
        //   (BLITZ s cilem). Kontrola pred akci (Wild Animal s +2) uz probehla v `ActionResolver`.
        if (isset($params['targetId']) === false) {
            $side = $state->actionPlayer($attackerId)->getTeamSide();
            $state = $state->withTeamState($side, $state->getTeamState($side)->withBlitzUsed())
                ->withDeclaredBlitzer($attackerId);

            return ActionResult::success($state, []);
        }
        $targetId = Raw::int($params, 'targetId');

        $attacker = $state->actionPlayer($attackerId);
        $defender = $state->actionPlayer($targetId);

        $attackerPos = $attacker->getPosition();
        $defenderPos = $defender->getPosition();

        // Mark blitz used for this turn (u ohlaseneho blitzu uz je; rana ohlaseni uzavre -- P210)
        $teamState = $state->getTeamState($attacker->getTeamSide());
        $state = $state->withTeamState($attacker->getTeamSide(), $teamState->withBlitzUsed())
            ->withDeclaredBlitzer(null);

        // ⛔⛔ OPRAVA 14.09.2026 (PHP29): CIL UZ NA HRISTI BYT NEMUSI.
        //   Tataz trida jako uzavreny PHP17 u hand-offu: nabidka vybira cile
        //   NA HRISTI, ale mezi nabidkou a provedenim bezi KONTROLA PRED AKCI
        //   (`ActionResolver:130`), ktera hrace z hriste sundat muze --
        //   napr. Bloodlust kousne Thralla a `InjuryResolver` mu nastavi
        //   `position = null`. Handler ho pak nenajde a hazel
        //   'Players must be on pitch'.
        //   ZMERENO: 1 vyskyt ze 7 582 rozhodnuti -- vzacne, ale v zive hre
        //   to `AITurnService` nechyta (`try/catch` tam neni).
        //
        // ⭐ CO SE MA STAT: blitz je POHYB + BLOK. Kdyz cil zmizel, neni koho
        //   blokovat -- ale hrac akci UZ DEKLAROVAL. Proto se oznaci za
        //   'jednal' a vraci se uspech BEZ bloku. ⛔ TURNOVER TO NENI:
        //   turnover je vyjmenovany vysledek (pad, ztrata mice), ne
        //   "nebylo co udelat".
        // ⚠️ JEDINY MISTO, KDE JSEM ROZHODOVAL: `withBlitzUsed()` je nove
        //   PRED touhle strazi, takze blitz se POCITA ZA SPOTREBOVANY.
        //   Duvod: hrac blitz DEKLAROVAL, a pravidla davaji jeden na kolo za
        //   deklaraci, ne za uspech. Kdyby se mel vracet, patri sem opacne
        //   poradi -- je to jednorádková zmena.
        if ($attackerPos === null || $defenderPos === null) {
            $state = $state->withPlayer($attacker->withHasActed(true)->withHasMoved(true));

            return ActionResult::success($state, []);
        }

        $events = [];

        // P86 (19.11.2026): ležící vstane na začátku akce (`rules_bb2016.txt` ř. 670-672, 690-695; Jump Up zdarma
        //   ř. 8197-8199) -- týmž `MoveHandler` jako MOVE (vstání na místě; `partial` nechá pohyb otevřený pro
        //   doběh k cíli). Nevstal-li (pod 3 MA hod 4+), akce končí bez rány; turnover to není (ř. 694-695).
        if ($attacker->getState() === PlayerState::PRONE) {
            // Rozhodnutí uživatele 20.11. (P86, otázka 9): na cíl, kam ani po vstání nedojde (dosah včetně GFI, rána
            //   za pole), AI neúspěšné vstání nepřehazuje; člověka se zeptá vždy (`MoveHandler::resolveStandUp`).
            $moves = null;
            $naDosah = self::poleRany($this->pathfinder, $state, $attacker, $defenderPos, $moves) !== null;
            $vstani = $this->moveHandler->resolve($state, [
                'playerId' => $attackerId,
                'x' => $attackerPos->getX(),
                'y' => $attackerPos->getY(),
                'partial' => true,
                'aiNeprehazujeVstani' => $naDosah === false,
            ]);
            $state = $vstani->getNewState();
            $events = $vstani->getEvents();
            $attacker = $state->requirePlayer($attackerId);
            if ($attacker->getState() !== PlayerState::STANDING) {
                return ActionResult::success($state, $events);
            }
        }

        // If not adjacent, move to adjacent square first
        if ($attackerPos->distanceTo($defenderPos) > 1) {
            // Find best adjacent square to move to
            // ⭐ Pathfinder se pousti JEDNOU. Drive `findClosestApproach`
            //   volala `findValidMoves` znovu nad tymz stavem a hracem --
            //   podle mereni v tomhle souboru slo o 3,58 % rozhodnuti, takze
            //   to nebylo teoreticke.
            $validMoves = $this->pathfinder->findValidMoves($state, $attacker);
            $moveTarget = self::poleDopadu($state, $validMoves, $attacker, $defenderPos);

            // ⛔⛔⛔ OPRAVA 11.09.2026: TADY SE HÁZELA VÝJIMKA
            //   `throw new \InvalidArgumentException('Cannot reach target for blitz')`
            //   -- a byla to VADA, ne obrana. Naměřeno 19 z 531 rozhodnutí
            //   (3,58 %) u kouče, proti kterému hraje člověk.
            //
            // ⭐ PROČ JE DEKLARACE BLITZU MIMO DOSAH LEGITIMNÍ (uživatel 11.09.):
            //   Wild Animal (`rules_bb2016.txt` r. 8666-8669) hází D6 **+2 za
            //   Block nebo Blitz**, padá na 1-3. Vyhlásit blitz je tedy JEDINÝ
            //   způsob, jak Rat Ogra / Minotaura rozhýbat na přirozenou **2+**
            //   místo 4+. Hráč přitom vůbec nemusí na cíl dosáhnout -- smysl
            //   má sama DEKLARACE. Kontrola běží PŘED tímhle handlerem
            //   (`ActionResolver.php:130`), takže výjimka tu deklaraci zabila
            //   až POTOM, co svou práci odvedla.
            //
            // ⛔ A živá hra ji NECHYTALA: `AITurnService::playTurn` nemá
            //   `try/catch` ani jednou (`GameOrchestrator.php:122`). Spolkl ji
            //   jen simulátor (`simulateMatch` v `cli/simulate.php`, `catch` kolem `resolve`) -- proto v korpusu
            //   nebyla vidět. Uživatel 11.09.: „vadu opravit, ne schovat."
            //   ⇒ Záplata do `AITurnService` se schválně NEDĚLÁ.
            //
            // ⇒ Když na sousední pole cíle nedosáhneme, blitz se NERUŠÍ:
            //   hráč se posune, jak nejblíž k cíli umí, a blok se prostě
            //   nekoná (BB2016: Blitz = pohyb + NEJVÝŠ jeden blok během něj).
            $blockPossible = true;
            if ($moveTarget === null) {
                // P82: rana nebude, takze GFI by bylo ciste riziko -- priblizit
                //   se jen normalnim pohybem.
                $noGfi = array_filter($validMoves, fn($p) => $p->getGfiCount() === 0);
                $moveTarget = $this->findClosestApproach($noGfi, $attackerPos, $defenderPos);
                $blockPossible = false;
                if ($moveTarget === null) {
                    // Nemá kam šlápnout vůbec. Deklarace platí (blitz je
                    // odečtený výš), akce se vyčerpala, blok se nekoná.
                    return ActionResult::success($state, $events);
                }
            }

            // Resolve movement to adjacent square
            $moveResult = $this->moveHandler->resolve($state, [
                'playerId' => $attackerId,
                'x' => $moveTarget->getX(),
                'y' => $moveTarget->getY(),
            ]);

            // P86: před pohybem mohlo proběhnout vstání -- jeho události se při turnoveru pohybu nesmí ztratit.
            if ($moveResult->isTurnover() === true) {
                return ActionResult::turnover($moveResult->getNewState(), array_merge($events, $moveResult->getEvents()));
            }

            // Pending reroll from dodge/GFI during blitz movement
            if ($moveResult->getNewState()->getPendingReroll() !== null) {
                $events = array_merge($events, $moveResult->getEvents());
                return ActionResult::success($moveResult->getNewState(), $events);
            }

            $state = $moveResult->getNewState();
            $events = array_merge($events, $moveResult->getEvents());

            // Na cíl se nedosáhlo -- přiblížili jsme se a končíme. Hráč si
            // NEČISTÍ `hasMoved`/`hasActed`: žádný blok už nepřijde.
            if ($blockPossible === false) {
                return ActionResult::success($state, $events);
            }

            // ⛔⛔ OPRAVA 11.09.2026, TŘETÍ VÝSKYT TÉHOŽ PRINCIPU V TOMHLE
            //   SOUBORU: tady se věřilo, že přesun DOŠEL tam, kam měl.
            //   `MoveHandler` ale umí vrátit `success` s hráčem NA PŮVODNÍM
            //   POLI -- `MoveHandler:185-190`, **Tentacles**: „Movement ends,
            //   NOT a turnover". Blok se pak počítal ze staré pozice a
            //   `BlockHandler:73` hodil `Players must be adjacent to block`.
            //   ZMĚŘENO: 2 z 12 135 rozhodnutí (0,02 %) -- vzácné, ale
            //   v živé hře to nikdo nechytá (`AITurnService` `try/catch` nemá).
            //
            // ⭐ NENÍ TO ZÁPLATA, JE TO PRAVIDLO: Blitz je pohyb + NEJVÝŠ
            //   jeden blok BĚHEM NĚJ. Když nás chapadla zastavila dřív, než
            //   jsme k cíli došli, blok se prostě nekoná -- stejně jako když
            //   se na cíl nedosáhne (větev výš).
            $afterMove = $state->getPlayer($attackerId);
            $afterPos = $afterMove?->getPosition();
            $freshDefenderPos = $state->getPlayer($targetId)?->getPosition();
            if ($afterPos === null || $freshDefenderPos === null
                || $afterPos->distanceTo($freshDefenderPos) !== 1) {
                return ActionResult::success($state, $events);
            }

            // Reset hasMoved so block can still mark it
            $movedAttacker = $state->getPlayer($attackerId);
            if ($movedAttacker !== null) {
                $state = $state->withPlayer($movedAttacker->withHasMoved(false)->withHasActed(false));
            }
        }

        // Now resolve the block (with Horns bonus if applicable)
        $blockParams = [
            'playerId' => $attackerId,
            'targetId' => $targetId,
            'isBlitz' => true,
        ];
        $freshAttacker = $state->getPlayer($attackerId);
        if ($freshAttacker !== null && $freshAttacker->hasSkill(SkillName::Horns)) {
            $blockParams['hornsBonus'] = true;
        }
        $blockResult = $this->blockHandler->resolve($state, $blockParams);

        $events = array_merge($events, $blockResult->getEvents());

        if ($blockResult->isTurnover() === true) {
            return ActionResult::turnover($blockResult->getNewState(), $events);
        }

        return ActionResult::success($blockResult->getNewState(), $events);
    }

    /**
     * P86 (19.11.2026): ležící, který v tomhle blitzu propadl Take Root (`BigGuyCheckResolver` ho pustil dál), smí jen
     * vstát -- `rules_bb2016.txt` ř. 8582-8584: „he may not block that turn (he can still roll to stand up if he is
     * Prone)“; MA je 0, takže vstává hodem 4+ a dál se nehne (ř. 8577-8580). Ležící a zakořeněný současně je jen tenhle
     * případ: zakořenění končí, když hráč nestojí (`MatchPlayerDTO::withState`). Blitz se spotřebuje (ohlášený je),
     * akce končí -- i ohlášená bez cíle, aby se rána nedala dát později. null = netýká se.
     */
    private function vstatZakorenenyBezRany(GameState $state, int $attackerId): ?ActionResult
    {
        $hrac = $state->getPlayer($attackerId);
        $pole = $hrac?->getPosition();
        if ($hrac === null || $pole === null || $hrac->getState() !== PlayerState::PRONE || $hrac->isRooted() === false) {
            return null;
        }
        $side = $hrac->getTeamSide();
        $state = $state->withTeamState($side, $state->getTeamState($side)->withBlitzUsed())->withDeclaredBlitzer(null);
        $vstani = $this->moveHandler->resolve($state, ['playerId' => $attackerId, 'x' => $pole->getX(), 'y' => $pole->getY()]);
        $state = $vstani->getNewState();
        $po = $state->getPlayer($attackerId);
        if ($po !== null && $state->getPendingReroll() === null) {
            $state = $state->withPlayer($po->withHasActed(true)->withHasMoved(true));
        }

        return ActionResult::success($state, $vstani->getEvents());
    }

    /**
     * Nejbližší DOSAŽITELNÉ pole k cíli, když na sousední pole nedosáhneme.
     *
     * ⭐ Používá se jen pro blitz, který se nedá dokončit (viz `resolve`).
     *   Kritérium je totéž jako u `findBlitzMoveTarget` -- nejdřív vzdálenost
     *   k cíli, pak nejméně dodgů a GFI -- aby se „přiblížení" nechovalo jinak
     *   než „doběhnutí" a nevznikly dvě neslučitelné definice téhož.
     *
     * @param array<string, \App\DTO\MovePath> $validMoves
     */
    private function findClosestApproach(array $validMoves, Position $from, Position $defenderPos): ?Position
    {
        $bestTarget = null;
        $bestKey = null;
        $startDist = $from->distanceTo($defenderPos);

        foreach ($validMoves as $path) {
            $dest = $path->getDestination();
            $dist = $dest->distanceTo($defenderPos);
            // Přiblížení musí být PŘIBLÍŽENÍ -- couvnout od cíle není blitz.
            if ($dist >= $startDist) {
                continue;
            }
            $key = [$dist, $path->getDodgeCount(), $path->getGfiCount(), $path->getTotalCost()];
            if ($bestKey === null || $key < $bestKey) {
                $bestKey = $key;
                $bestTarget = $dest;
            }
        }

        return $bestTarget;
    }

    /**
     * Odkud hráč v blitzu dá ránu cíli na `$to`: jeho pole, sousedí-li, jinak `poleDopadu`; null = nedosáhne. JEDINÉ
     * místo dosahu -- `RulesEngine::blitzLandingSquares` (AI) i rozhodnutí o přehozu vstání. Ležícímu počítá vstání
     * (`Pathfinder::pohybPoVstani`). `$moves` = cesty pathfinderu, spočítají se nejvýš jednou (sdílí se mezi cíli).
     *
     * @param array<string, \App\DTO\MovePath>|null $moves
     */
    public static function poleRany(Pathfinder $pathfinder, GameState $state, MatchPlayerDTO $attacker, Position $to, ?array &$moves): ?Position
    {
        $from = $attacker->getPosition();
        if ($from === null) {
            return null;
        }
        if ($from->distanceTo($to) === 1) {
            return $from;
        }
        $moves ??= $pathfinder->findValidMoves($state, $attacker);

        return self::poleDopadu($state, $moves, $attacker, $to);
    }

    /**
     * Pole, na ktere blitz dobehne pred ranou (null = na sousedni pole cile nedosahne). JEDINE misto
     * vyberu -- vola ho `resolve` i AI pres `RulesEngine::blitzLandingSquares` (P227: kostky blitzu se
     * pocitaji z pole, odkud hra opravdu blokuje, ne odkud hrac vychazi).
     *
     * @param array<string, \App\DTO\MovePath> $validMoves `Pathfinder::findValidMoves` pro utocnika
     */
    public static function poleDopadu(GameState $state, array $validMoves, MatchPlayerDTO $attacker, Position $defenderPos): ?Position
    {
        // P82 (30.09.2026): rana stoji pole (`BlockHandler::payBlitzBlock`),
        //   takze cil blitzu je jen pole, odkud na ni jeste zbyde -- normalni
        //   pohyb, nebo aspon jedno GFI.
        // P86: ležící platí vstání -- cesty pathfinderu začínají až po něm (`Pathfinder::pohybPoVstani`).
        $maxCost = Pathfinder::pohybPoVstani($attacker) + Pathfinder::maxGfi($attacker) - 1;
        $payable = array_filter($validMoves, fn($p) => $p->getTotalCost() <= $maxCost);

        return self::findBlitzMoveTarget($state, $attacker, $payable, $defenderPos);
    }

    /**
     * Pošle rána blitzujícího z pole `$dopad` cíl do davu (ř. 639, 650-651)? Jen stojícího soupeře, který ránu sám nezastaví
     * (`BlockHandler::davZastavi`). JEDINÉ místo pro výběr pole (`findBlitzMoveTarget`, P379) i cíle u koučů AI (P379b,
     * `GreedyAICoach::scoreBlitz`, `LearningAICoach::buildBlitzAction`); C++ `blitzSurfLanding`.
     */
    public static function blitzPosleDoDavu(GameState $state, MatchPlayerDTO $attacker, MatchPlayerDTO $cil, Position $dopad): bool
    {
        $pole = $cil->getPosition();
        if ($pole === null || $cil->getTeamSide() === $attacker->getTeamSide() || $cil->getState() !== PlayerState::STANDING
            || BlockHandler::davZastavi($attacker, $cil, true)) {
            return false;
        }

        return BlockHandler::ranaPosleDoDavu($state->withPlayer($attacker->withPosition($dopad)), $dopad, $pole);
    }

    /**
     * Find best adjacent square to defender for a blitz move.
     *
     * @param array<string, \App\DTO\MovePath> $validMoves
     */
    private static function findBlitzMoveTarget(GameState $state, MatchPlayerDTO $attacker, array $validMoves, Position $defenderPos): ?Position
    {
        $bestTarget = null;
        $bestScore = PHP_INT_MAX;
        // P379 (uživatel 15. 12. 2026; parita s C++ `surfBlitzSquare`): pole, odkud rána pošle cíl do davu podle skutečných
        //   pravidel odtlačení (ř. 639, 650-651, `BlockHandler::ranaPosleDoDavu`), má přednost před ostatními se stejným
        //   počtem úhybů a GFI (ne riskantnější cesta). Dřív bonus 5 jen podle směru přímého odtlačení — u lajny z úhlopříčky
        //   hlásil dav, kde obránce jde podél lajny na volné pole.
        $cil = $state->getPlayerAtPosition($defenderPos);

        foreach ($validMoves as $path) {
            $dest = $path->getDestination();
            if ($dest->distanceTo($defenderPos) !== 1) {
                continue;
            }

            // Prefer fewest dodges, then fewest GFIs; pak pole rány do davu (P379); pak délka a směr k lajně
            $surf = $cil !== null && self::blitzPosleDoDavu($state, $attacker, $cil, $dest);
            $score = $path->getDodgeCount() * 10000 + $path->getGfiCount() * 1000 + ($surf ? 0 : 100) + $path->getTotalCost();

            // Surfing tiebreaker: prefer approach angle that pushes defender toward sideline
            $dy = $defenderPos->getY() - $dest->getY();
            $ndy = $dy === 0 ? 0 : ($dy > 0 ? 1 : -1);
            $pushY = $defenderPos->getY() + $ndy;

            $surfBonus = 0;
            if ($pushY === 0 || $pushY === 14) {
                $surfBonus = 3; // pushed to edge
            } elseif ($pushY === 1 || $pushY === 13) {
                $surfBonus = 1; // pushed toward edge
            }


            $score -= $surfBonus;

            if ($score < $bestScore) {
                $bestScore = $score;
                $bestTarget = $dest;
            }
        }

        return $bestTarget;
    }
}
