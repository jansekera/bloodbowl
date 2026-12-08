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
 * Kam hodit bombu — jedno místo pro kouče AI (Greedy, Learning) i povinný hod chycené bomby (BombThrowHandler,
 * P264). Parita s C++ helpers.cpp bombSquareValue / chooseBombTarget / shouldInterceptBomb (review dávky 9.11.,
 * M2, M4, L6, L10).
 */
final class BombTarget
{
    /** Bombu smí chytit / zachytit stojící hráč se zónou a s rukama (r. 7959-7961, jako míč). */
    public static function mozeChytit(MatchPlayerDTO $p): bool
    {
        return $p->getState() === PlayerState::STANDING && $p->hasLostTacklezones() === false && $p->hasSkill(SkillName::NoHands) === false;
    }

    /**
     * Zachytit bombu (volba kouče, r. 7959-7961) zkusí jen hráč, jehož týmu výbuch v cíli hrozí. Engine rozhoduje za
     * oba kouče (P272); tady je jediné místo té volby.
     */
    public static function zachytit(GameState $state, TeamSide $strana, Position $cil): bool
    {
        return $state->maHraceDo($strana, $cil, 1, false);
    }

    /**
     * Cena výbuchu na poli `$c` pro stranu `$strana`: cílové pole srazí vždy, sousední na 4+ (r. 7968-7972); stojící
     * soupeř +1 (ležící 0,3, jen zranění), náš −2 (turnover) × šance zásahu × hodnota hráče / 50 tis. (P351). Soupeř v cílovém poli, který bombu chytit
     * může, jen × šance, že přesnou bombu nechytí (+1, Catch přehodí; review M2) — na agilního se proto míří vedle.
     *
     * @param array<int, array<int, MatchPlayerDTO>>|null $obsazeni mapa [x][y] (vyber); null = dotaz na stav
     * @return array{0: float, 1: bool} cena, zasáhne našeho
     */
    public static function cena(GameState $state, Position $c, TeamSide $strana, ?array $obsazeni = null): array
    {
        $v = 0.0;
        $nas = false;
        foreach ([$c, ...$c->getAdjacentPositions()] as $q) {
            $p = $obsazeni !== null ? ($obsazeni[$q->getX()][$q->getY()] ?? null) : $state->getPlayerAtPosition($q);
            if ($p === null) {
                continue;
            }
            $stred = $q === $c;   // první prvek seznamu je sám cíl
            // P351 (uživatel 8.12.: „cena pole se měří podle ceny hráče“, „cenu dej i našim“): zásah váží hodnota
            //   hráče, lineman 50 tis. = 1 (parita s C++ helpers.cpp bombValueWith)
            $zasah = ($stred ? 1.0 : 0.5) * $p->getCost() / 50000;
            if ($p->getTeamSide() === $strana) {
                $nas = true;
                $v -= 2.0 * $zasah;
                continue;
            }
            if ($stred && self::mozeChytit($p)) {
                // chytá jen stojící (váha 1) ⇒ váha = šance, že přesnou bombu nechytí (+1, Catch přehodí)
                $nechyti = (BallResolver::cilChyceni(new TacklezoneCalculator(), $state, $p, 1, true) - 1) / 6.0;
                $w = $p->hasSkill(SkillName::Catch) === true ? $nechyti * $nechyti : $nechyti;
            } else {
                $w = $p->getState() === PlayerState::STANDING ? 1.0 : 0.3;
            }
            $v += $zasah * $w;
        }
        return [$v, $nas];
    }

    /**
     * Pole z legálních cílů hodu (ThrowTarget::cile, i Hail Mary):
     * `$musi = false` (AI): pole s cenou ≥ 1 (0,999 kvůli zaokrouhlení, jako C++) bez našeho v dosahu výbuchu, pravítko před Hail Mary (P263); Hail Mary jen
     *   bez našeho do 4 polí od cíle (3 rozptyly + výbuch). Nic ⇒ null.
     * `$musi = true` (hod chycené bomby): nejvyšší cena, při shodě nejdál od našich.
     * Při úplné shodě platí první pole v pořadí ThrowTarget::cile.
     *
     * @return array{pos: Position, cena: float, hailMary: bool}|null
     */
    public static function vyber(GameState $state, MatchPlayerDTO $hazec, bool $musi): ?array
    {
        $strana = $hazec->getTeamSide();
        // mapa obsazení jednou (jinak 9 dotazů na pole, každý přes všechny hráče)
        $obsazeni = [];
        foreach ($state->getPlayers() as $p) {
            $pp = $p->getPosition();
            if ($pp !== null) {
                $obsazeni[$pp->getX()][$pp->getY()] = $p;
            }
        }
        $nasi = array_map(static fn(MatchPlayerDTO $p): Position => $p->requirePosition(), $state->getPlayersOnPitch($strana));
        if ($nasi === []) {   // nikdo náš na hřišti, ani házeč ⇒ není odkud hodit
            return null;
        }
        $nej = null;
        $nejKlic = null;
        foreach (ThrowTarget::cile($state, $hazec, true) as $t) {
            $c = new Position($t['x'], $t['y']);
            $hailMary = $t['range'] === 'hail_mary';
            [$v, $nas] = self::cena($state, $c, $strana, $obsazeni);
            if ($musi === false && ($nas || $v <= 0.999 || ($hailMary && $state->maHraceDo($strana, $c, 4, false)))) {
                continue;
            }
            // porovnává se po složkách: povinný hod [cena, vzdálenost k nejbližšímu našemu], AI [pravítko, cena]
            $klic = $musi ? [$v, min(array_map(static fn(Position $q): int => $q->distanceTo($c), $nasi))] : [$hailMary === false, $v];
            if ($nejKlic === null || $klic > $nejKlic) {
                $nejKlic = $klic;
                $nej = ['pos' => $c, 'cena' => $v, 'hailMary' => $hailMary];
            }
        }
        return $nej;
    }
}
