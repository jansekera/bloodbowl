<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use App\ValueObject\Position;

/**
 * Rozestavení hráčů na výkop — jedno místo pro engine (SetupHandler) i AI kouče.
 * OPRAVENO 8. 12. 2026 (R37, duplicity) — AI kouči měli vlastní tři kopie a stavěli i hráče zkolabované v Sweltering
 * Heat; pravidla ř. 1477-1481: „On a roll of 1 the player collapses and may not be set up for the next kick-off.“
 */
final class Formation
{
    /**
     * Hráči strany, kteří se smí postavit: mimo hřiště a nezkolabovaní.
     *
     * @return list<MatchPlayerDTO>
     */
    public static function eligible(GameState $state, TeamSide $side): array
    {
        $out = [];
        foreach ($state->getTeamPlayers($side) as $player) {
            if ($player->getState() === PlayerState::OFF_PITCH && $player->isOutNextSetup() === false) {
                $out[] = $player;
            }
        }

        return $out;
    }

    /**
     * Postaví způsobilé hráče na pole v daném pořadí (lidí méně než polí ⇒ zbytek polí prázdný).
     *
     * @param list<Position> $positions
     */
    public static function place(GameState $state, TeamSide $side, array $positions): GameState
    {
        $players = self::eligible($state, $side);
        $count = min(count($players), count($positions));
        for ($i = 0; $i < $count; $i++) {
            $state = $state->withPlayer($players[$i]->withPosition($positions[$i])->withState(PlayerState::STANDING));
        }

        return $state;
    }

    /**
     * Základní rozestavení 3 na čáře, 4 uprostřed, 4 vzadu (kouči Greedy a Random).
     *
     * @return list<Position>
     */
    public static function basic(TeamSide $side): array
    {
        $home = $side === TeamSide::HOME;
        $los = $home ? 12 : 13;
        $mid = $home ? 8 : 17;
        $back = $home ? 4 : 21;

        return [
            new Position($los, 6), new Position($los, 7), new Position($los, 8),
            new Position($mid, 4), new Position($mid, 6), new Position($mid, 8), new Position($mid, 10),
            new Position($back, 3), new Position($back, 5), new Position($back, 9), new Position($back, 11),
        ];
    }
}
