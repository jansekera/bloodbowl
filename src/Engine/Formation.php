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

        return self::ttmDvojiceNaPosledniTah($state, $side);
    }

    /**
     * ⭐ P418a (uživatel 24. 12. 2026: „oponent dal TD v posledním kole jeho — my se stavíme na naše poslední kolo —
     * správně tak, ať můžeme hodit hráčem“ · „Vrhač se staví do první řady tak ať nemá soupeře souseda“), parita s C++
     * `placeTtmPairForLastTurn` (game_simulator.cpp). Přijímajícímu zbývá po výkopu jediný tah (odehráno 7, výkop
     * přičte osmý — SetupHandler, P353) ⇒ vrhač (Throw Team-Mate) na lajnu na pole bez sousedního soupeře (kopající
     * stojí první, ř. 305-307), hráč s Right Stuff hned za něj. Nejhlubší řada (sběrač) se nehýbe; kdo stál na cílovém
     * poli, vymění si místo s přesouvaným. Vrhač napřed bez Always Hungry; vrhač už na lajně bez souseda zůstává.
     * Křídlo jen s nejvýš 2 hráči (ř. 315-317); lajnu pod min(3, kolik bylo) doplní nejbližší další hráč. Žádné vhodné
     * pole ⇒ druhá řada uprostřed (vrhač y 7, hráč s Right Stuff y 6).
     */
    public static function ttmDvojiceNaPosledniTah(GameState $state, TeamSide $side): GameState
    {
        $kopajici = $state->getKickingTeam();
        if ($kopajici === null || $kopajici === $side || $state->getTeamState($side)->getTurnNumber() !== 7) {
            return $state;
        }
        $los = $side->lajna();
        $fwd = $side === TeamSide::HOME ? 1 : -1;
        $nasi = $state->getPlayersOnPitch($side);
        usort($nasi, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int => $a->getId() <=> $b->getId());
        $nejhloub = 0;
        foreach ($nasi as $p) {
            $nejhloub = max($nejhloub, abs(self::x($p) - $los));
        }
        // RS z kterékoli řady kromě nejhlubší; z lajny jen když tam zůstanou ≥ 3 (dvojiceNaPole)
        //   — kontrola P418a, nález 3
        $pohyblivy = static fn(MatchPlayerDTO $p): bool => $p->getState() === PlayerState::STANDING
            && abs(self::x($p) - $los) !== $nejhloub;
        $vrhac = null;
        // vrhač z kterékoli řady — míč nesbírá; napřed bez Always Hungry (kontrola P418a, nález 2), jinak první.
        //   Jediného hráče nejhlubší řady nebere — vzadu musí někdo zůstat na míč (opakovaná kontrola P418a, nález 1).
        $vNejhlubsi = 0;
        foreach ($nasi as $p) {
            $vNejhlubsi += abs(self::x($p) - $los) === $nejhloub ? 1 : 0;
        }
        foreach ([false, true] as $hladovyNevadi) {
            foreach ($nasi as $p) {
                if ($vrhac === null && $p->getState() === PlayerState::STANDING
                    && $p->hasSkill(SkillName::ThrowTeamMate) === true
                    && ($vNejhlubsi !== 1 || abs(self::x($p) - $los) !== $nejhloub)
                    && ($hladovyNevadi === true || $p->hasSkill(SkillName::AlwaysHungry) === false)) {
                    $vrhac = $p->getId();
                }
            }
        }
        if ($vrhac === null) {
            return $state;
        }
        // kandidáti s Right Stuff: napřed mimo lajnu, pak větší doběh (MA + Sprint), pak id; zkoušejí se postupně
        $kandidati = [];
        foreach ($nasi as $p) {
            if ($p->getId() === $vrhac || $pohyblivy($p) === false || $p->hasSkill(SkillName::RightStuff) === false) {
                continue;
            }
            $ma = $p->getStats()->getMovement() + ($p->hasSkill(SkillName::Sprint) === true ? 1 : 0);
            $kandidati[] = [self::x($p) === $los ? 1 : 0, -$ma, $p->getId()];
        }
        if ($kandidati === []) {
            return $state;
        }
        sort($kandidati);
        // vrhač už na lajně ⇒ jeho pole napřed (kontrola P418a, nález 1)
        $vrhacPole = $state->getPlayer($vrhac)?->getPosition();
        $ys = [7, 6, 8, 5, 9, 4, 10, 3, 11, 2, 12, 1, 13];
        if ($vrhacPole !== null && $vrhacPole->getX() === $los) {
            $ys = array_values(array_unique([$vrhacPole->getY(), ...$ys]));
        }
        foreach ($kandidati as $k) {
            foreach ($ys as $y) {
                $pole = new Position($los, $y);
                $tam = $state->getPlayerAtPosition($pole);
                if ($tam !== null && $tam->getId() !== $vrhac) {
                    continue;
                }
                $souperVedle = false;
                for ($dx = -1; $dx <= 1; $dx++) {
                    for ($dy = -1; $dy <= 1; $dy++) {
                        $q = new Position($los + $dx, $y + $dy);
                        if ($q->isOnPitch() === false) {
                            continue;
                        }
                        $o = $state->getPlayerAtPosition($q);
                        if ($o !== null && $o->getTeamSide() !== $side) {
                            $souperVedle = true;
                        }
                    }
                }
                if ($souperVedle === true) {
                    continue;
                }
                $zaVrhacem = new Position($los - $fwd, $y);
                $zkusmo = self::dvojiceNaPole($state, $side, $vrhac, $pole, $k[2], $zaVrhacem, $nejhloub);
                if ($zkusmo !== null) {
                    return $zkusmo;
                }
            }
        }

        foreach ($kandidati as $k) {
            $stred = new Position($los - $fwd, 7);
            $zkusmo = self::dvojiceNaPole($state, $side, $vrhac, $stred, $k[2], new Position($los - $fwd, 6), $nejhloub);
            if ($zkusmo !== null) {
                return $zkusmo;
            }
        }

        return $state;
    }

    /**
     * Přesune vrhače a hráče s Right Stuff (výměnou s tím, kdo na poli stojí); lajnu pod min(3, kolik bylo) doplní
     * nejbližší další hráč mimo dvojici a nejhlubší řadu (opakovaná kontrola P418a, nález 2); null, když by křídlo mělo
     * víc než 2 nebo lajna nešla doplnit.
     */
    private static function dvojiceNaPole(
        GameState $state,
        TeamSide $side,
        int $vrhac,
        Position $poleV,
        int $spoluhrac,
        Position $poleS,
        int $nejhloub,
    ): ?GameState {
        $naLajne = static function (GameState $s) use ($side): int {
            $n = 0;
            foreach ($s->getPlayersOnPitch($side) as $p) {
                $n += $p->getPosition()?->getX() === $side->lajna() ? 1 : 0;
            }

            return $n;
        };
        $predtim = $naLajne($state);
        $state = self::naPole($state, $vrhac, $poleV);
        $state = self::naPole($state, $spoluhrac, $poleS);
        while ($naLajne($state) < min(3, $predtim)) {
            $nejlepsi = null;
            $hloubka = 99;
            $nasi = $state->getPlayersOnPitch($side);
            usort($nasi, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int => $a->getId() <=> $b->getId());
            foreach ($nasi as $p) {
                $d = abs(self::x($p) - $side->lajna());
                if ($p->getId() === $vrhac || $p->getId() === $spoluhrac || $p->getState() !== PlayerState::STANDING
                    || $d === 0 || $d === $nejhloub) {
                    continue;
                }
                if ($d < $hloubka) {
                    $hloubka = $d;
                    $nejlepsi = $p;
                }
            }
            $volne = null;
            foreach ([7, 6, 8, 5, 9, 4, 10, 3, 11, 2, 12, 1, 13] as $y) {
                $pole = new Position($side->lajna(), $y);
                if ($state->getPlayerAtPosition($pole) === null) {
                    $volne = $pole;
                    break;
                }
            }
            if ($nejlepsi === null || $volne === null) {
                break;
            }
            $state = $state->withPlayer($nejlepsi->withPosition($volne));
        }
        $nahore = 0;
        $dole = 0;
        foreach ($state->getPlayersOnPitch($side) as $p) {
            $y = $p->getPosition()?->getY() ?? 7;
            $nahore += $y <= 3 ? 1 : 0;
            $dole += $y >= 11 ? 1 : 0;
        }

        // a v nejhlubší řadě dál někdo mimo dvojici stojí — sběrač se nevytlačí (3. kontrola P418a, N1)
        $vzadu = 0;
        foreach ($state->getPlayersOnPitch($side) as $p) {
            $jeDvojice = $p->getId() === $vrhac || $p->getId() === $spoluhrac;
            $vzadu += abs(self::x($p) - $side->lajna()) === $nejhloub && $jeDvojice === false ? 1 : 0;
        }

        // křídla ≤ 2 (ř. 315-317), na lajně dál ≥ 3 nebo kolik bylo (ř. 318-319)
        return $nahore <= 2 && $dole <= 2 && $naLajne($state) >= min(3, $predtim) && $vzadu >= 1 ? $state : null;
    }

    private static function naPole(GameState $state, int $id, Position $pole): GameState
    {
        $odkud = $state->getPlayer($id)?->getPosition();
        if ($odkud === null || $odkud->equals($pole) === true) {
            return $state;
        }
        $stoji = $state->getPlayerAtPosition($pole);
        if ($stoji !== null) {
            $state = $state->withPlayer($stoji->withPosition($odkud));
        }

        $hrac = $state->getPlayer($id);

        return $hrac === null ? $state : $state->withPlayer($hrac->withPosition($pole));
    }

    private static function x(MatchPlayerDTO $p): int
    {
        return $p->getPosition()?->getX() ?? -100;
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
