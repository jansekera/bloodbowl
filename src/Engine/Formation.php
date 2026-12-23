<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\PlayerState;
use App\Enum\SkillName;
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
        $players = self::kopacDozadu($state, $side, $players, $positions, $count);
        for ($i = 0; $i < $count; $i++) {
            $state = $state->withPlayer($players[$i]->withPosition($positions[$i])->withState(PlayerState::STANDING));
        }

        return $state;
    }

    /**
     * P407b (23.12.2026, parita s C++ buildTeam): kopající tým postaví hráče s Kick na nejhlubší obsazené pole mimo
     * lajnu a křídlo — Kick platí jen odtud (ř. 8207-8209). Ostatní hráči drží pořadí; kopáč si s hráčem z toho pole
     * jen vymění místo. Bez kopáče, mimo výkop nebo bez vhodného pole se pořadí nemění.
     *
     * @param list<MatchPlayerDTO> $players
     * @param list<Position> $positions
     * @return list<MatchPlayerDTO>
     */
    private static function kopacDozadu(GameState $state, TeamSide $side, array $players, array $positions, int $count): array
    {
        if ($state->getKickingTeam() !== $side) {
            return $players;
        }
        $kopac = null;
        for ($i = 0; $i < $count; $i++) {
            if ($players[$i]->hasSkill(SkillName::Kick) === true) {
                $kopac = $i;
                break;
            }
        }
        if ($kopac === null) {
            for ($i = $count; $i < count($players); $i++) {   // kopáč za počtem polí (lavička) ⇒ vystřídá posledního
                if ($players[$i]->hasSkill(SkillName::Kick) === true) {
                    [$players[$count - 1], $players[$i]] = [$players[$i], $players[$count - 1]];
                    $kopac = $count - 1;
                    break;
                }
            }
        }
        if ($kopac === null || $count === 0) {
            return array_values($players);
        }
        $cil = null;
        $hloubka = -1;
        for ($i = 0; $i < $count; $i++) {
            $pole = $positions[$i];
            if ($pole->isInWideZone() === true || $pole->getX() === $side->lajna()) {
                continue;
            }
            $h = abs($pole->getX() - $side->lajna());
            if ($h > $hloubka) {
                $hloubka = $h;
                $cil = $i;
            }
        }
        if ($cil !== null && $cil !== $kopac) {
            [$players[$cil], $players[$kopac]] = [$players[$kopac], $players[$cil]];
        }

        return array_values($players);
    }

    /**
     * Základní rozestavení 3 na čáře, 4 uprostřed, 4 vzadu (kouči Greedy a Random).
     *
     * @return list<Position>
     */
    public static function basic(TeamSide $side): array
    {
        $home = $side === TeamSide::HOME;
        $los = $side->lajna();
        $mid = $home ? 8 : 17;
        $back = $home ? 4 : 21;

        return [
            new Position($los, 6), new Position($los, 7), new Position($los, 8),
            new Position($mid, 4), new Position($mid, 6), new Position($mid, 8), new Position($mid, 10),
            new Position($back, 3), new Position($back, 5), new Position($back, 9), new Position($back, 11),
        ];
    }
}
