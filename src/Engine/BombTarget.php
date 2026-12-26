<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\Engine\Action\BombThrowHandler;
use App\DTO\MatchPlayerDTO;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;

/**
 * Kam hodit bombu — jedno místo pro kouče AI (Greedy, Learning) i povinný hod chycené bomby (BombThrowHandler,
 * P264). Parita s C++ bomb_model.cpp bombSquareValue / chooseBombTarget / shouldInterceptBomb (review dávky 9.11.,
 * M2, M4, L6, L10).
 *
 * @phpstan-type Pamet array{obsazeni: array<int, array<int, MatchPlayerDTO>>, vybuch?: array<int, array<int, array{0: float, 1: float}>>, rozptyl?: array<int, array<int, array<int, array<int, array{0: float, 1: float}>>>>, retez?: array<int, array<int, array<int, array{0: float, 1: float}>>>, cil?: array<int, Position|null>, mods?: array<int, array<string, int>>, rr0?: bool, nechyti?: array<int, float>, chyceni?: array<int, array<int, float>>, zach?: array<int, array<int, array<int, array{0: MatchPlayerDTO|null, 1: float}>>>, hodDal?: array<int, array{0: bool, 1: int}>}
 *     mezipaměť jednoho volání vyber / odhad (P418i-1); P418i-1d (stav se v jednom volání nemění, jako C++ BombCache):
 *     nechyti = šance, že hráč přesnou bombu nechytí (cena), chyceni = šance chycení podle [id, přesná], zach =
 *     zachycující a šance zachycení podle [házeč, cíl], hodDal = Hail Mary a modifikátory hodu dál podle držitele.
 *     P418i-1 N1d: každá složka klíče má vlastní úroveň pole ([x][y], [id][x][y] …) — ručně skládané číslo (id·390 + …)
 *     se při chybě v násobcích srazí s jiným klíčem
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
     * @param array<int, float>|null $nechyti mezipaměť šance nechycení podle id (vyber, stav se nemění; C++ CatchFailCache)
     * @param-out array<int, float> $nechyti
     * @return array{0: float, 1: bool} cena, zasáhne našeho
     */
    public static function cena(GameState $state, Position $c, TeamSide $strana, ?array $obsazeni = null, ?array &$nechyti = null): array
    {
        $v = 0.0;
        $nas = false;
        $nechyti ??= [];
        // P418i-1d: pole bez objektů Position (vyber volá cenu na ~360 polí každého hodu dál); pořadí jako
        //   [$c, ...getAdjacentPositions()], sčítá se tedy ve stejném pořadí
        foreach (self::OKOLI as [$dx, $dy]) {
            $x = $c->getX() + $dx;
            $y = $c->getY() + $dy;
            if ($x < 0 || $x >= Position::PITCH_WIDTH || $y < 0 || $y >= Position::PITCH_HEIGHT) {
                continue;
            }
            $p = $obsazeni !== null ? ($obsazeni[$x][$y] ?? null) : $state->getPlayerAtPosition(new Position($x, $y));
            if ($p === null) {
                continue;
            }
            $stred = $dx === 0 && $dy === 0;
            // P351 (uživatel 8.12.: „cena pole se měří podle ceny hráče“, „cenu dej i našim“): zásah váží hodnota
            //   hráče, lineman 50 tis. = 1 (parita s C++ bomb_model.cpp bombValueWith)
            $zasah = ($stred ? 1.0 : 0.5) * $p->getCost() / 50000;
            if ($p->getTeamSide() === $strana) {
                $nas = true;
                $v -= 2.0 * $zasah;
                continue;
            }
            if ($stred && self::mozeChytit($p)) {
                // chytá jen stojící (váha 1) ⇒ váha = šance, že přesnou bombu nechytí (+1, Catch přehodí)
                $n = $nechyti[$p->getId()] ?? null;
                if ($n === null) {
                    $n = (BallResolver::cilChyceni(new TacklezoneCalculator(), $state, $p, 1, true) - 1) / 6.0;
                    $nechyti[$p->getId()] = $n;
                }
                $w = $p->hasSkill(SkillName::Catch) === true ? $n * $n : $n;
            } else {
                $w = $p->getState() === PlayerState::STANDING ? 1.0 : 0.3;
            }
            $v += $zasah * $w;
        }
        return [$v, $nas];
    }

    /** Cíl a jeho sousedé v pořadí [$c, ...Position::getAdjacentPositions()] (cena). */
    private const array OKOLI = [[0, 0], [-1, -1], [-1, 0], [-1, 1], [0, -1], [0, 1], [1, -1], [1, 0], [1, 1]];

    /** P418i-1: shoda EV do této odchylky ⇒ první pole v pořadí ThrowTarget::cile (C++ kBombEvTie). */
    private const float EV_SHODA = 1e-9;

    /** P418i-1c: hloubka řetězu = strop resolveru, za ním výbuch v ruce držitele (C++ kBombChainDepth = kMaxBombHops). */
    private const int RETEZ_HLOUBKA = BombThrowHandler::MAX_PRESKOKU;

    /** @var array<int, array<int, float>>|null W3[dx+3][dy+3]: podíl z 8³ kombinací tří rozptylů D8 */
    private static ?array $rozptyl3 = null;

    /** @return array<int, array<int, float>> */
    private static function rozptyl3(): array
    {
        if (self::$rozptyl3 === null) {
            $sc = new ScatterCalculator();
            $w = array_fill(0, 7, array_fill(0, 7, 0.0));
            for ($a = 1; $a <= 8; $a++) {
                for ($b = 1; $b <= 8; $b++) {
                    for ($c = 1; $c <= 8; $c++) {
                        [$x1, $y1] = $sc->getDirectionOffset($a);
                        [$x2, $y2] = $sc->getDirectionOffset($b);
                        [$x3, $y3] = $sc->getDirectionOffset($c);
                        $w[$x1 + $x2 + $x3 + 3][$y1 + $y2 + $y3 + 3] += 1.0 / 512.0;
                    }
                }
            }
            self::$rozptyl3 = $w;
        }

        return self::$rozptyl3;
    }

    /**
     * Přehoz nepovedeného hodu rozdělený podle spotřeby týmového přehozu (C++ rerollLadder): [sn, su, fn, fu] = přehoz
     * proběhne bez / se spotřebou týmového, neproběhne bez / se spotřebou. Skill zdarma vždy; Pro (nepoužitý v tahu)
     * na 4+, po 1-3 týmový přehoz hodu Pro (Loner 4+); jinak týmový přehoz (Loner 4+). `$tym` = týmový smí a zbývá.
     *
     * @return array{0: float, 1: float, 2: float, 3: float}
     */
    private static function prehoz(MatchPlayerDTO $p, bool $skillZdarma, bool $tym): array
    {
        if ($skillZdarma === true) {
            return [1.0, 0.0, 0.0, 0.0];
        }
        $loner = $p->hasSkill(SkillName::Loner) === true ? 0.5 : 1.0;
        if ($p->hasSkill(SkillName::Pro) === true && $p->isProUsedThisTurn() === false) {
            return $tym ? [0.5, 0.5 * $loner * 0.5, 0.0, 0.5 * (1.0 - $loner * 0.5)] : [0.5, 0.0, 0.5, 0.0];
        }

        return $tym ? [0.0, $loner, 0.0, 1.0 - $loner] : [0.0, 0.0, 1.0, 0.0];
    }

    /**
     * Týmový přehoz smí jen hráč týmu na tahu mimo výkop a jen dokud ho větev řetězu nespotřebovala (C++
     * BombModel::teamOk → teamRerollAllowed s kickoffInProgress; P418i-1c parita).
     */
    private static function tymSmi(GameState $state, MatchPlayerDTO $p, bool $rr): bool
    {
        return $rr && $p->getTeamSide() === $state->getActiveTeam() && $state->getPhase() !== GamePhase::KICKOFF;
    }

    /**
     * Hod bombou (BombThrowHandler::letBomby): fumble = kostka 1 nebo kostka + mods ≤ 1, přehazuje se jen fumble (Pass
     * zdarma, Loner bez týmového); Hail Mary nikdy přesná (r. 8167-8168). C++ throwOdds.
     *
     * @return array{0: array{0: float, 1: float}, 1: array{0: float, 1: float}, 2: array{0: float, 1: float}} přesná,
     *     nepřesná, fumble; [0] = týmový přehoz zůstal, [1] = spotřeboval se
     */
    private static function sanceHodu(MatchPlayerDTO $h, bool $hailMary, int $mods, bool $tym): array
    {
        $cilHodu = $hailMary ? 2 : AgilityRoll::cil($h->getStats()->getAgility(), $mods);
        $nF = 0;
        $nA = 0;
        for ($r = 1; $r <= 6; $r++) {
            if ($r === 1 || $r + $mods <= 1) {
                $nF++;
            } elseif ($hailMary === false && $r >= $cilHodu) {
                $nA++;
            }
        }
        $pF = $nF / 6.0;
        $pA = $nA / 6.0;
        $pI = 1.0 - $pF - $pA;
        [$sn, $su, $fn, $fu] = self::prehoz($h, $h->hasSkill(SkillName::Pass), $tym && $h->hasSkill(SkillName::Loner) === false);

        return [
            [$pA + $pF * $sn * $pA, $pF * $su * $pA],
            [$pI + $pF * $sn * $pI, $pF * $su * $pI],
            [$pF * ($fn + $sn * $pF), $pF * ($fu + $su * $pF)],
        ];
    }

    /**
     * Výbuch v `$q` (r. 7968-7972): cíl vždy, sousední na 4+, i ležící; náš −2×cena, soupeř +cena (ležící 0,3);
     * turnover = padne náš. C++ BombModel::explode.
     *
     * @param Pamet $m
     * @return array{0: float, 1: float} hodnota, turnover
     */
    private static function vybuch(Position $q, TeamSide $strana, array &$m): array
    {
        $qx = $q->getX();
        $qy = $q->getY();
        if (isset($m['vybuch'][$qx][$qy]) === false) {
            $v = 0.0;
            $nasStred = false;
            $nasVedle = 0;
            foreach ([$q, ...$q->getAdjacentPositions()] as $r) {
                $p = $m['obsazeni'][$r->getX()][$r->getY()] ?? null;
                if ($p === null) {
                    continue;
                }
                $stred = $r === $q;   // první prvek seznamu je sám cíl
                $zasah = ($stred ? 1.0 : 0.5) * $p->getCost() / 50000;
                if ($p->getTeamSide() === $strana) {
                    $v -= 2.0 * $zasah;
                    if ($stred === true) {
                        $nasStred = true;
                    } else {
                        $nasVedle++;
                    }
                } else {
                    $v += $zasah * ($p->getState() === PlayerState::STANDING ? 1.0 : 0.3);
                }
            }
            $m['vybuch'][$qx][$qy] = [$v, $nasStred ? 1.0 : 1.0 - 0.5 ** $nasVedle];
        }

        return $m['vybuch'][$qx][$qy];
    }

    /**
     * Řetěz: držitel bombu hned hodí dál (BombThrowHandler::hodDal → vyber musí) — hod o úroveň hlouběji, `$rr` = týmový
     * přehoz ještě zbývá. Cíl hodu dál jen podle držitele ⇒ jednou na hráče. C++ BombModel::chain.
     *
     * @param Pamet $m
     * @return array{0: float, 1: float}
     */
    private static function retez(GameState $state, MatchPlayerDTO $h, TeamSide $strana, int $hloubka, bool $rr, array &$m): array
    {
        $id = $h->getId();
        $ri = $rr ? 1 : 0;
        if (isset($m['retez'][$hloubka][$ri][$id]) === false) {
            $odkud = $h->requirePosition();
            if ($hloubka + 1 > BombThrowHandler::MAX_PRESKOKU) {   // strop resolveru (hodDal): výbuch v ruce
                return $m['retez'][$hloubka][$ri][$id] = self::vybuch($odkud, $strana, $m);
            }
            if (array_key_exists($id, $m['cil'] ?? []) === false) {
                $m['cil'][$id] = self::vyber($state, $h, true, $m)['pos'] ?? null;   // sdílí obsazení a šance chycení
            }
            $cil = $m['cil'][$id];
            if ($cil === null) {
                $m['retez'][$hloubka][$ri][$id] = self::vybuch($odkud, $strana, $m);
            } else {
                if (isset($m['hodDal'][$id]) === false) {   // cíl hodu dál je pro držitele jeden ⇒ i pásmo a modifikátory
                    ['range' => $range, 'hailMary' => $hm] = ThrowTarget::posud($state, $h, $odkud, $cil);
                    $m['hodDal'][$id] = [$hm, $range === null ? 0 : PassResolver::modifikatorHoduZPasma(new TacklezoneCalculator(), $state, $h, $range)];
                }
                [$hm, $mods] = $m['hodDal'][$id];
                $m['retez'][$hloubka][$ri][$id] = array_slice(self::hod($state, $h, $cil, $hm, $mods, $strana, $hloubka + 1, $rr, $m), 0, 2);
            }
        }

        return $m['retez'][$hloubka][$ri][$id];
    }

    /**
     * Hod (BombThrowHandler::letBomby) z pole `$h` na `$cil`, `$hloubka` = kolikátý hod v řetězu (0 = první): zachycení
     * před hodem (Hail Mary ne, za RETEZ_HLOUBKA už ne), fumble vybuchne u házeče, dopad přesný / po rozptylu (dopad).
     * C++ BombModel::throwOut.
     *
     * @param Pamet $m
     * @return array{0: float, 1: float, 2: float, 3: float, 4: float, 5: float, 6: float, 7: float, 8: float} hodnota,
     *     turnover, pPřesný, pNepřesný, pFumble, pZachycení, evFumble, evRozptyl, evZachycení
     */
    private static function hod(GameState $state, MatchPlayerDTO $h, Position $cil, bool $hailMary, int $mods, TeamSide $strana, int $hloubka, bool $rr, array &$m): array
    {
        $odkud = $h->requirePosition();
        [$presny, $nepresny, $fumble] = self::sanceHodu($h, $hailMary, $mods, self::tymSmi($state, $h, $rr));
        $pZach = 0.0;
        $vZach = 0.0;
        $toZach = 0.0;
        if ($hailMary === false && $hloubka <= self::RETEZ_HLOUBKA) {
            $hid = $h->getId();
            $cx = $cil->getX();
            $cy = $cil->getY();
            if (isset($m['zach'][$hid][$cx][$cy]) === false) {   // [zachycující, který to zkusí, nebo null; šance]
                $tz = new TacklezoneCalculator();
                $z = PassResolver::zachycujici($tz, $state, $h, $odkud, $cil);
                $pz = 0.0;
                if ($z !== null && self::zachytit($state, $z->getTeamSide(), $cil)) {
                    $p = (7 - PassResolver::cilZachyceni($tz, $state, $z)) / 6.0;
                    $pz = $z->hasSkill(SkillName::Catch) === true ? 1.0 - (1.0 - $p) * (1.0 - $p) : $p;
                    if ($h->hasSkill(SkillName::SafeThrow) && $z->hasSkill(SkillName::VeryLongLegs) === false) {
                        $pz *= 1.0 - (7 - AgilityRoll::cil($h->getStats()->getAgility(), 0)) / 6.0;
                    }
                } else {
                    $z = null;
                }
                $m['zach'][$hid][$cx][$cy] = [$z, $pz];
            }
            [$z, $pz] = $m['zach'][$hid][$cx][$cy];
            if ($z !== null) {
                $pZach = $pz;
                [$vZach, $toZach] = self::retez($state, $z, $strana, $hloubka, $rr, $m);
            }
        }
        // větev se spotřebovaným týmovým přehozem existuje jen po přehozeném fumblu
        $vetve = $presny[1] + $nepresny[1] > 0.0 ? [0 => $rr, 1 => false] : [0 => $rr];
        // rozptyl 3× D8 od cíle: Σ W3 · dopad (bez +1); mimo hřiště bez účinku (r. 7967-7968)
        $sv = [0.0, 0.0];
        $sto = [0.0, 0.0];
        $w3 = self::rozptyl3();
        for ($dx = -3; $dx <= 3; $dx++) {
            for ($dy = -3; $dy <= 3; $dy++) {
                $x = $cil->getX() + $dx;
                $y = $cil->getY() + $dy;
                if ($x < 0 || $x >= Position::PITCH_WIDTH || $y < 0 || $y >= Position::PITCH_HEIGHT) {
                    continue;
                }
                foreach ($vetve as $b => $rrb) {
                    $ri = $rrb ? 1 : 0;
                    $r = $m['rozptyl'][$hloubka][$ri][$x][$y] ?? null;
                    if ($r === null) {
                        $r = self::dopad($state, new Position($x, $y), false, $strana, $hloubka, $rrb, $m);
                        $m['rozptyl'][$hloubka][$ri][$x][$y] = $r;
                    }
                    $sv[$b] += $w3[$dx + 3][$dy + 3] * $r[0];
                    $sto[$b] += $w3[$dx + 3][$dy + 3] * $r[1];
                }
            }
        }
        $vCil = [0.0, 0.0];
        $toCil = [0.0, 0.0];
        foreach ($vetve as $b => $rrb) {
            [$vCil[$b], $toCil[$b]] = self::dopad($state, $cil, true, $strana, $hloubka, $rrb, $m);
        }
        [$vFumble, $toFumble] = self::vybuch($odkud, $strana, $m);
        $pPresny = $presny[0] + $presny[1];
        $pNepresny = $nepresny[0] + $nepresny[1];
        $pFum = $fumble[0] + $fumble[1];
        $leti = 1.0 - $pZach;
        $evPresny = $presny[0] * $vCil[0] + $presny[1] * $vCil[1];
        $evRozptyl = $leti * ($nepresny[0] * $sv[0] + $nepresny[1] * $sv[1]);
        $evFumble = $leti * $pFum * $vFumble;
        $evZach = $pZach * $vZach;
        $to = $presny[0] * $toCil[0] + $presny[1] * $toCil[1] + $nepresny[0] * $sto[0] + $nepresny[1] * $sto[1] + $pFum * $toFumble;

        return [
            $leti * $evPresny + $evRozptyl + $evFumble + $evZach,
            $leti * $to + $pZach * $toZach,
            $pPresny, $pNepresny, $pFum, $pZach, $evFumble, $evRozptyl, $evZach,
        ];
    }

    /**
     * Dopad na `$q`: hráč v poli chytá (hodNaChyceni: +1 a Diving Catch jen přesná, Catch, Pro, týmový přehoz jen tým
     * na tahu), chycená bomba jde dál (řetěz), jinak výbuch; za stropem resolveru (MAX_PRESKOKU) výbuch v ruce. C++ BombModel::land.
     *
     * @param Pamet $m
     * @return array{0: float, 1: float}
     */
    private static function dopad(GameState $state, Position $q, bool $presna, TeamSide $strana, int $hloubka, bool $rr, array &$m): array
    {
        [$ve, $toe] = self::vybuch($q, $strana, $m);
        $c = $m['obsazeni'][$q->getX()][$q->getY()] ?? null;
        if ($c === null || self::mozeChytit($c) === false || $hloubka > self::RETEZ_HLOUBKA) {
            return [$ve, $toe];
        }
        $p = $m['chyceni'][$c->getId()][$presna ? 1 : 0] ??= (7 - BallResolver::cilChyceni(new TacklezoneCalculator(), $state, $c, $presna ? 1 : 0, $presna)) / 6.0;
        [$sn, $su] = self::prehoz($c, $c->hasSkill(SkillName::Catch), self::tymSmi($state, $c, $rr));
        $chyti0 = $p + (1.0 - $p) * $sn * $p;
        $chyti1 = (1.0 - $p) * $su * $p;
        $pusti = 1.0 - $chyti0 - $chyti1;
        [$v0, $to0] = self::retez($state, $c, $strana, $hloubka, $rr, $m);
        [$v1, $to1] = $chyti1 > 0.0 ? self::retez($state, $c, $strana, $hloubka, false, $m) : [0.0, 0.0];

        return [$chyti0 * $v0 + $chyti1 * $v1 + $pusti * $ve, $chyti0 * $to0 + $chyti1 * $to1 + $pusti * $toe];
    }

    /**
     * P418i-1 (uživatel 24.12.2026 „2 ano“): očekávaná hodnota hodu bombou na `$cil` (jednotky `cena`) a šance na
     * turnover týmu házeče:
     *   EV = (1 − pZach)·[pPřesný·L(cíl, přesná) + pNepřesný·Σ W3·L(dopad) + pFumble·výbuch(pole házeče)] + pZach·řetěz.
     * Fumble r. 1739-1747 (Stunty −1 r. 8533, zóny), výbuch fumblu v poli házeče r. 7967-7968, rozptyl r. 7964-7966;
     * chytá kdokoli v poli dopadu i zachycující (r. 7959-7963) a hází dál (řetěz, i ten jde chytit a zachytit, nejvýš
     * MAX_PRESKOKU hodů dál, pak výbuch v ruce držitele jako hodDal). Zachycení: Catch přehodí, Safe Throw ho zruší (ne proti Very Long Legs). Aproximace
     * a postup jako C++ BombModel (bomb_model.cpp).
     *
     * @param Pamet|null $m mezipaměť (vyber ji sdílí mezi kandidáty); null = nová
     * @param-out Pamet $m
     * @return array{ev: float, pTurnover: float, pPresny: float, pNepresny: float, pFumble: float, pZachyceni: float, evFumble: float, evRozptyl: float, evZachyceni: float}
     */
    public static function odhad(GameState $state, MatchPlayerDTO $hazec, Position $cil, ?array &$m = null): array
    {
        $nuly = ['ev' => 0.0, 'pTurnover' => 0.0, 'pPresny' => 0.0, 'pNepresny' => 0.0, 'pFumble' => 0.0, 'pZachyceni' => 0.0,
            'evFumble' => 0.0, 'evRozptyl' => 0.0, 'evZachyceni' => 0.0];
        $odkud = $hazec->getPosition();
        // házeč mimo hřiště (P418i-1c N5) ⇒ samé nuly, jako C++ estimateBombThrow
        if ($odkud === null || $odkud->isOnPitch() === false || $hazec->getState()->isOnPitch() === false) {
            return $nuly;
        }
        $strana = $hazec->getTeamSide();
        if ($m === null) {
            $m = ['obsazeni' => self::obsazeni($state)];
        }
        ['range' => $range, 'hailMary' => $hailMary, 'chyba' => $chyba] = ThrowTarget::posud($state, $hazec, $odkud, $cil);
        // nelegální cíl i pole mimo hřiště ⇒ samé nuly (jako C++ estimateBombThrow)
        if ($chyba !== null || $odkud->equals($cil) === true || $cil->isOnPitch() === false) {
            return $nuly;
        }
        $mods = 0;
        if ($range !== null) {   // modifikátory podle pásma jednou na volání vyber (C++ BombModel::mods)
            $mods = $m['mods'][$hazec->getId()][$range->value] ??= PassResolver::modifikatorHoduZPasma(new TacklezoneCalculator(), $state, $hazec, $range);
        }
        $rr0 = $m['rr0'] ??= $state->getTeamState($state->getActiveTeam())->canUseReroll();
        [$ev, $to, $pPresny, $pNepresny, $pFum, $pZach, $evFumble, $evRozptyl, $evZach] = self::hod($state, $hazec, $cil, $hailMary, $mods, $strana, 0, $rr0, $m);

        return [
            'ev' => $ev, 'pTurnover' => $to, 'pPresny' => $pPresny, 'pNepresny' => $pNepresny, 'pFumble' => $pFum,
            'pZachyceni' => $pZach, 'evFumble' => $evFumble, 'evRozptyl' => $evRozptyl, 'evZachyceni' => $evZach,
        ];
    }

    /** @return array<int, array<int, MatchPlayerDTO>> mapa [x][y] hráčů na hřišti */
    private static function obsazeni(GameState $state): array
    {
        $obsazeni = [];
        foreach ($state->getPlayers() as $p) {
            $pp = $p->getPosition();
            if ($pp !== null) {
                $obsazeni[$pp->getX()][$pp->getY()] = $p;
            }
        }

        return $obsazeni;
    }

    /**
     * Pole z legálních cílů hodu (ThrowTarget::cile, i Hail Mary):
     * `$musi = false` (AI): kandidát = pole s cenou ≥ 1 (0,999 kvůli zaokrouhlení, jako C++) bez našeho v dosahu výbuchu, pravítko před Hail Mary (P263); Hail Mary jen
     *   bez našeho do 4 polí od cíle (3 rozptyly + výbuch). ZMĚNĚNO 24.12.2026 (P418i-1, uživatel „2 ano“) — dřív vyhrála
     *   nejvyšší cena cíle bez ohledu na fumble, rozptyl a chycení; teď nejvyšší očekávaná hodnota hodu (`odhad`, klíč
     *   `ev`) a jen kladná. Nic ⇒ null.
     * `$musi = true` (hod chycené bomby): nejvyšší cena, při shodě nejdál od našich.
     * Při úplné shodě platí první pole v pořadí ThrowTarget::cile.
     *
     * @param Pamet|null $m mezipaměť (retez ji předá hodu dál, P418i-1d — jinak obsazení a šance chycení znovu na každém
     *     z ~360 polí); null = nová
     * @param-out Pamet $m
     * @return array{pos: Position, cena: float, hailMary: bool, ev: float}|null
     */
    public static function vyber(GameState $state, MatchPlayerDTO $hazec, bool $musi, ?array &$m = null): ?array
    {
        $strana = $hazec->getTeamSide();
        // mapa obsazení jednou (jinak 9 dotazů na pole, každý přes všechny hráče)
        if ($m === null) {
            $m = ['obsazeni' => self::obsazeni($state)];
        }
        $obsazeni = $m['obsazeni'];
        $m['nechyti'] ??= [];
        $nasi = array_map(static fn(MatchPlayerDTO $p): array => [$p->requirePosition()->getX(), $p->requirePosition()->getY()], $state->getPlayersOnPitch($strana));
        if ($nasi === []) {   // nikdo náš na hřišti, ani házeč ⇒ není odkud hodit
            return null;
        }
        $odkud = $hazec->getPosition();
        if ($odkud === null) {   // jako ThrowTarget::cile: bez pole žádný cíl
            return null;
        }
        // P418i-1d (kontrola 4, nález 4: vyber(false) ~30× pomalejší): pole v pořadí ThrowTarget::cile (x, pak y), ale
        //   legalita hodu (posud) až u pole, které projde levnějšími podmínkami — tytéž podmínky v jiném pořadí, tedy
        //   stejný výsledek i při shodě; pole bez hráče v okolí má cenu 0 bez výpočtu
        $blizko = [];
        foreach ($obsazeni as $ox => $sloupec) {
            foreach (array_keys($sloupec) as $oy) {
                for ($dx = -1; $dx <= 1; $dx++) {
                    for ($dy = -1; $dy <= 1; $dy++) {
                        $blizko[$ox + $dx][$oy + $dy] = true;
                    }
                }
            }
        }
        $nej = null;
        $nejKlic = null;
        $nejAi = [null, null];   // AI: [pravítko, Hail Mary]
        $kandidat = [false, false];
        for ($x = 0; $x < Position::PITCH_WIDTH; $x++) {
            for ($y = 0; $y < Position::PITCH_HEIGHT; $y++) {
                if ($x === $odkud->getX() && $y === $odkud->getY()) {
                    continue;
                }
                [$v, $nas] = isset($blizko[$x][$y]) ? self::cena($state, new Position($x, $y), $strana, $obsazeni, $m['nechyti']) : [0.0, false];
                if ($musi === false) {
                    if ($nas || $v <= 0.999) {
                        continue;
                    }
                    $c = new Position($x, $y);
                    $range = ThrowTarget::posud($state, $hazec, $odkud, $c);
                    if ($range['chyba'] !== null) {
                        continue;
                    }
                    $hailMary = $range['range'] === null;
                    if ($hailMary && $state->maHraceDo($strana, $c, 4, false)) {
                        continue;
                    }
                    $k = $hailMary ? 1 : 0;
                    $kandidat[$k] = true;
                    $ev = self::odhad($state, $hazec, $c, $m)['ev'];
                    // shoda EV do EV_SHODA ⇒ první pole v pořadí (C++ kBombEvTie)
                    if ($ev > max(0.0, $nejAi[$k]['ev'] ?? 0.0) + self::EV_SHODA) {
                        $nejAi[$k] = ['pos' => $c, 'cena' => $v, 'hailMary' => $hailMary, 'ev' => $ev];
                    }
                    continue;
                }
                // povinný hod: [cena, vzdálenost k nejbližšímu našemu] po složkách, vyhraje jen vyšší klíč
                if ($nejKlic !== null && $v < $nejKlic[0]) {
                    continue;
                }
                $d = PHP_INT_MAX;   // vzdálenost k nejbližšímu našemu (Position::distanceTo)
                foreach ($nasi as [$nx, $ny]) {
                    $d = min($d, max(abs($nx - $x), abs($ny - $y)));
                }
                $klic = [$v, $d];
                if ($nejKlic !== null && ($klic > $nejKlic) === false) {
                    continue;
                }
                $c = new Position($x, $y);
                $range = ThrowTarget::posud($state, $hazec, $odkud, $c);
                if ($range['chyba'] === null) {
                    $nejKlic = $klic;
                    $nej = ['pos' => $c, 'cena' => $v, 'hailMary' => $range['range'] === null, 'ev' => 0.0];
                }
            }
        }
        // Hail Mary jen bez kandidáta na pravítku (jako před P418i-1): pravítkový kandidát se zápornou EV ji nepustí
        return $musi ? $nej : ($kandidat[0] ? $nejAi[0] : $nejAi[1]);
    }
}
