<?php

declare(strict_types=1);

namespace App\AI;

use App\DTO\GameState;
use App\ValueObject\Raw;
use App\DTO\MatchPlayerDTO;
use App\Engine\BigGuyCheckResolver;
use App\Engine\RulesEngine;
use App\Engine\ScatterCalculator;
use App\Engine\StrengthCalculator;
use App\Engine\TacklezoneCalculator;
use App\Engine\ThrowTarget;
use App\Enum\ActionType;
use App\Enum\PassRange;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;

/**
 * ⭐⭐ PHP39: SPOLECNA ZAKLADNA OBOU KOUCU (13.09.2026).
 *
 * ⛔ DOLOZENY DUVOD: `LearningAICoach` a `GreedyAICoach` mely tataz pravidla
 *   napsana DVAKRAT -- riziko podle `successChance`, klec jen na diagonaly,
 *   nosic nesmi vedle soupere, nosic nebojuje, ocenení bloku kostkami,
 *   `endZoneX` (7x v codebase) a `match` na dosah prihravky. Komentare
 *   v Greedym to samy priznavaly ("tataz oprava jako v LearningAICoach").
 *
 * ⛔ A UZ TO JEDNOU SELHALO: oprava klicu dosahu prihravky ('short' proti
 *   'short_pass') probehla 13.09. rano jen v Learningu a v Greedym zustaly
 *   rozbite az do odpoledne. Proto se tady dosah cte pres enum `PassRange`:
 *   preklep v retezci uz neni kam napsat.
 *
 * ⭐ A HLAVNE: kouc si nepocita to, co engine UZ UMI.
 *   `TacklezoneCalculator::countTacklezones()` (vcetne `$exceptPlayerId`),
 *   `getMarkingPlayers()`, `StrengthCalculator::countAssists()`,
 *   `GameState::getPlayerAtPosition()`, `Position::distanceTo()`.
 *
 * ⚠️ CO SEM NEPATRI: ciselne hodnoty bonusu a pokut. Ty nesou herni
 *   rozhodnuti uzivatele a u kazdeho kouce jsou v jine stupnici
 *   (Learning 0-10, Greedy 0-1000), takze zustavaji v koucich.
 */
final class CoachHeuristics
{
    /**
     * ⭐⭐⭐ PHP38, uzivatel 13.09.: "vsechny akce si musi hlidat, at maji
     *   turnover sanci pod 50 % -- nebo akci provest jen v nouzi."
     *   ⇒ "Pod 50 %" znamena `pT < 0,5`; rovnych 50 % uz pod prahem NENI.
     */
    public const float NOUZE_PRAH = 0.5;

    /**
     * ⛔ Pravdepodobnost, ze JEDNA blokova kostka skonci turnoverem.
     *   `BlockHandler::rollBlockDie()`: 1 = Attacker Down, 2 = Both Down,
     *   3-6 = neco ve prospech utocnika. Attacker Down srazi utocnika vzdy,
     *   Both Down jen tehdy, kdyz utocnik NEMA Block
     *   (`BlockHandler.php:912` -- `if (!$attacker->hasSkill(Block))`).
     */
    private const float KOSTKA_TURNOVER = 2 / 6;
    private const float KOSTKA_TURNOVER_S_BLOCKEM = 1 / 6;

    /**
     * ⛔ Vyhozeni za faul: `FoulHandler.php:87` -- dvojka na obou kostkach,
     *   tedy 6 z 36. Sneaky Git vyhozeni obchazi uplne.
     */
    private const float FAUL_VYHOZENI = 6 / 36;

    private static ?TacklezoneCalculator $tz = null;

    private static function tz(): TacklezoneCalculator
    {
        return self::$tz ??= new TacklezoneCalculator();
    }

    /** Souperova koncova zona -- x, na ktere se dava touchdown. */
    public static function endZoneX(TeamSide $side): int
    {
        return $side === TeamSide::HOME ? 25 : 0;
    }

    /**
     * P382 (N2 z C++ `inCageLane`, macro_actions.cpp; uživatel 25.11.2026 „vyhodnocení blitzu pro klec má vždy přednost“,
     * 19.12.2026 „přednost má klec“): je `$souper` v pruhu postupu klece strany `$side`? Míč drží hráč `$side`, soupeř
     * stojí 1–3 sloupce před ním ve směru útoku a nejvýš 2 řady vedle.
     */
    public static function vPruhuKlece(GameState $state, MatchPlayerDTO $souper, TeamSide $side): bool
    {
        $ball = $state->getBall();
        $nosicId = $ball->isHeld() ? $ball->getCarrierId() : null;
        $nosic = $nosicId === null ? null : $state->getPlayer($nosicId);
        $n = $nosic?->getPosition();
        $s = $souper->getPosition();
        // stojící soupeř jako C++ `inCageLane` (nezávislá kontrola P382: dřív to hlídali jen volající)
        if ($nosic === null || $nosic->getTeamSide() !== $side || $n === null || $s === null || $souper->getState() !== PlayerState::STANDING) {
            return false;
        }
        $dx = ($s->getX() - $n->getX()) * ($side === TeamSide::HOME ? 1 : -1);

        return $dx >= 1 && $dx <= 3 && abs($s->getY() - $n->getY()) <= 2;
    }

    /**
     * P388 (uživatel 19.12.2026: „pokud je na jednu kostku — přidejme útočníkovi pomocníka, ať jsou ty kostky dvě —
     * stále chci preferovat podporu pohybu klece kupředu před surfem“): blitz do pruhu klece má přednost jen na 2+ kostky
     * (`blitzDoPruhuNaDveKostky`). Nemá-li je žádný blitzující, hledá se pomocník: náš stojící hráč, který ještě nejednal,
     * není nosič, roh klece ani vyhrazený (`$vyhrazeni` = jehož blitz rozhodl, ŽE se blitzuje — kontrola 19.12.: jinak blitz
     * propadl) a dojde BEZ HODU (bez úhybu i GFI) na volné pole vedle soupeře v pruhu, ne vedle nosiče, odkud blitz z pole
     * dopadu dostane 2+ kostky (asistence ř. 1662-1669, nebo pomocník drží v zóně soupeřova asistenta, ř. 1666-1667).
     * Obdoba C++ N1d (one_cage.cpp, uživatel 29.11.). Pořadí: víc kostek, pak kratší cesta pomocníka.
     * P389 (kontrola C++ P389, H2): pomocník ani nehází na aktivaci (`BigGuyCheckResolver::aktivaceSHodem`).
     * Výkon (kontrola 19.12.: medián 4,7 s): pole dopadu a cesta jednou na blitzujícího; znovu jen když pomocník stojí na
     * cestě nebo dopadu; vítěz se nakonec ověří plným výpočtem (`kostkyBlitzu` v desce s pomocníkem).
     *
     * @param list<int> $blitzujici kdo smí blitz vyhlásit (z nabídky akcí)
     * @param list<int> $vyhrazeni
     * @return array{pomocnik: int, x: int, y: int, cil: int}|null
     */
    public static function pomocnikKBlitzuDoPruhu(StrengthCalculator $str, RulesEngine $rules, GameState $state, TeamSide $side, array $blitzujici, array $vyhrazeni = []): ?array
    {
        $nosic = self::nosic($state, $side);
        $np = $nosic?->getPosition();
        if ($nosic === null || $np === null || $state->getTeamState($side)->isBlitzUsedThisTurn() === true) {
            return null;
        }
        $vPruhu = array_values(array_filter(
            $state->getPlayersOnPitch($side->opponent()),
            static fn(MatchPlayerDTO $e): bool => self::vPruhuKlece($state, $e, $side),
        ));
        if ($vPruhu === [] || self::blitzDoPruhuNaDveKostky($str, $rules, $state, $side, $blitzujici) === true) {
            return null;   // bez pruhu nic, s 2+ kostkami se blitzuje rovnou
        }
        $blitzujici = array_values(array_filter($blitzujici, static fn(int $id): bool => $id !== $nosic->getId()));

        // dopad a cesta každého blitzujícího na každého soupeře v pruhu (v desce bez pomocníka)
        $dopady = [];   // [bId][eId] => [dopad, set "x,y" polí cesty]
        foreach ($blitzujici as $bId) {
            $b = $state->requirePlayer($bId);
            $cesty = null;
            foreach ($rules->blitzLandingSquares($state, $bId, $vPruhu) as $eId => $dopad) {
                // jeden pomocník zvedne kostky o jeden stupeň (asistence útočníka, nebo drží soupeřova asistenta v zóně) ⇒
                //   2 kostky jen z 1 kostky; kdo na 1 nemá, pomocníka nedostane (vítěze stejně ověří plný výpočet níž)
                if ($dopad === null || self::blitzKostkamiPovolen($str, $state, $b, $state->requirePlayer($eId), $dopad) === false
                    || self::kostkyBloku($str, $state, $b, $state->requirePlayer($eId), 0, $dopad, $b->hasSkill(SkillName::Horns) ? 1 : 0)['signed'] !== 1) {
                    continue;
                }
                if ($cesty === null) {
                    $cesty = [];
                    foreach ($rules->getValidMoveTargets($state, $bId) as $t) {
                        $cesty[$t['x'] . ',' . $t['y']] = array_map(static fn(array $k): string => $k['x'] . ',' . $k['y'], $t['path']);
                    }
                }
                $klic = $dopad->getX() . ',' . $dopad->getY();
                $dopady[$bId][$eId] = [$dopad, array_flip([...($cesty[$klic] ?? []), $klic])];
            }
        }
        if ($dopady === []) {
            return null;
        }

        $kandidati = [];
        foreach ($state->getPlayersOnPitch($side) as $h) {
            $hp = $h->getPosition();
            if ($hp === null || $h->getId() === $nosic->getId() || in_array($h->getId(), $vyhrazeni, true)
                || $h->getState() !== PlayerState::STANDING || $h->hasActed() === true || $h->canMove() === false
                || self::jeRohKlece($np, $hp) === true
                || BigGuyCheckResolver::aktivaceSHodem($h) === true) {   // P389 (kontrola H2): ani hod na aktivaci
                continue;
            }
            $dosah = $h->getMovementRemaining() + 1;   // bez GFI: pole vedle soupeře nejvýš o MA + 1 dál
            if (array_filter($vPruhu, static fn(MatchPlayerDTO $e): bool => $hp->distanceTo($e->requirePosition()) <= $dosah) === []) {
                continue;
            }
            foreach ($rules->getValidMoveTargets($state, $h->getId()) as $t) {
                if ($t['dodges'] !== 0 || $t['gfis'] !== 0) {
                    continue;
                }
                $pole = new Position($t['x'], $t['y']);
                if ($pole->distanceTo($np) <= 1) {
                    continue;
                }
                $sim = null;
                foreach ($vPruhu as $e) {
                    if ($pole->distanceTo($e->requirePosition()) !== 1) {
                        continue;
                    }
                    $sim ??= $state->withPlayer($h->withPosition($pole)->withHasActed(true));
                    $eSim = $sim->requirePlayer($e->getId());
                    foreach ($dopady as $bId => $naCile) {
                        if ($bId === $h->getId() || isset($naCile[$e->getId()]) === false) {
                            continue;
                        }
                        [$dopad, $cesta] = $naCile[$e->getId()];
                        $b = $sim->requirePlayer($bId);
                        $kostky = isset($cesta[$t['x'] . ',' . $t['y']])
                            ? self::kostkyBlitzu($str, $rules, $sim, $bId, $eSim)   // pomocník na cestě / dopadu ⇒ znovu
                            : (self::blitzKostkamiPovolen($str, $sim, $b, $eSim, $dopad)
                                ? self::kostkyBloku($str, $sim, $b, $eSim, 0, $dopad, $b->hasSkill(SkillName::Horns) ? 1 : 0)['signed'] : null);
                        if ($kostky !== null && $kostky >= 2) {
                            $kandidati[] = ['klic' => [$kostky, -count($t['path'])], 'sim' => $sim, 'b' => $bId,
                                'tah' => ['pomocnik' => $h->getId(), 'x' => $t['x'], 'y' => $t['y'], 'cil' => $e->getId()]];
                        }
                    }
                }
            }
        }
        usort($kandidati, static fn(array $x, array $y): int => $y['klic'] <=> $x['klic']);
        foreach ($kandidati as $k) {
            // ověření plným výpočtem (uvolněné pole pomocníka může cestu blitzujícího změnit)
            if ((self::kostkyBlitzu($str, $rules, $k['sim'], $k['b'], $k['sim']->requirePlayer($k['tah']['cil'])) ?? 0) >= 2) {
                return $k['tah'];
            }
        }

        return null;
    }

    /**
     * P388: kouč se rozhodl blitzovat — je-li pomocník k blitzu do pruhu (`pomocnikKBlitzuDoPruhu`), táhne napřed on
     * (blitz zůstane na další rozhodnutí, kdy už má pruh 2 kostky). Jinak null a hraje se zvolený blitz.
     *
     * @param list<array{type: string, playerId?: int}> $nabidka `RulesEngine::getAvailableActions`
     * @param list<int> $vyhrazeni hráči, jejichž blitz rozhodl, ŽE se blitzuje (zvolený blitz a blitz s nejvyšším skóre)
     * @return array{action: ActionType, params: array<string, mixed>}|null
     */
    public static function napredPomocnikKBlitzu(StrengthCalculator $str, RulesEngine $rules, GameState $state, TeamSide $side, array $nabidka, array $vyhrazeni): ?array
    {
        $blitzujici = [];
        foreach ($nabidka as $a) {
            if ($a['type'] === ActionType::BLITZ->value && ($a['playerId'] ?? null) !== null) {
                $blitzujici[] = $a['playerId'];
            }
        }
        $p = self::pomocnikKBlitzuDoPruhu($str, $rules, $state, $side, $blitzujici, $vyhrazeni);

        return $p === null ? null : ['action' => ActionType::MOVE, 'params' => ['playerId' => $p['pomocnik'], 'x' => $p['x'], 'y' => $p['y']]];
    }

    /**
     * P388: má některý blitzující blitz na soupeře v pruhu klece na 2+ kostky (z pole dopadu, s Horns, v prahu P227)?
     *
     * @param list<int> $blitzujici
     */
    public static function blitzDoPruhuNaDveKostky(StrengthCalculator $str, RulesEngine $rules, GameState $state, TeamSide $side, array $blitzujici): bool
    {
        foreach ($state->getPlayersOnPitch($side->opponent()) as $e) {
            if (self::vPruhuKlece($state, $e, $side) === false) {
                continue;
            }
            foreach ($blitzujici as $bId) {
                if (self::jeNosic($state, $bId) === false && (self::kostkyBlitzu($str, $rules, $state, $bId, $e) ?? 0) >= 2) {
                    return true;
                }
            }
        }

        return false;
    }

    /** Kostky blitzu `$bId` na `$cil` z pole dopadu (se znaménkem), null = nedojde nebo práh P227 nepustí. */
    public static function kostkyBlitzu(StrengthCalculator $str, RulesEngine $rules, GameState $state, int $bId, MatchPlayerDTO $cil): ?int
    {
        $b = $state->requirePlayer($bId);
        $dopad = $rules->blitzLandingSquares($state, $bId, [$cil])[$cil->getId()] ?? null;
        if ($dopad === null || self::blitzKostkamiPovolen($str, $state, $b, $cil, $dopad) === false) {
            return null;
        }

        return self::kostkyBloku($str, $state, $b, $cil, 0, $dopad, $b->hasSkill(SkillName::Horns) ? 1 : 0)['signed'];
    }

    /** Kolik poli zbyva do souperovy koncove zony. */
    public static function doKoncoveZony(TeamSide $side, int $x): int
    {
        return abs($x - self::endZoneX($side));
    }

    /**
     * ⭐ KLEC = NOSIC + CTYRI DIAGONALNI ROHY (zadani uzivatele 12.09.).
     *   Ortogonalni soused je k nicemu: souper na nosice dosahne stejne
     *   a jeste si to pole sam zabere.
     */
    public static function jeRohKlece(Position $nosic, Position $pos): bool
    {
        return abs($nosic->getX() - $pos->getX()) === 1
            && abs($nosic->getY() - $pos->getY()) === 1;
    }

    /** Nosic mice z vlastniho tymu, nebo `null`. */
    public static function nosic(GameState $state, TeamSide $side): ?MatchPlayerDTO
    {
        $ball = $state->getBall();
        if ($ball->isHeld() === false || $ball->getCarrierId() === null) {
            return null;
        }
        $nosic = $state->getPlayer($ball->getCarrierId());

        return ($nosic !== null && $nosic->getTeamSide() === $side) ? $nosic : null;
    }

    /** Pozice vlastniho nosice, nebo `null`. */
    public static function pozicNosice(GameState $state, TeamSide $side): ?Position
    {
        return self::nosic($state, $side)?->getPosition();
    }

    /**
     * Volný míč pro AI: leží na hřišti, nebo (Blitz!, P358) je ve vzduchu nad polem v přijímající polovině — stoupnout
     * si pod něj je legální, při dopadu ho hráč chytá (ř. 278-279). Jako C++ `looseBallSquare` (uživatel 2. 10. #3 —
     * dřív AI míč ve vzduchu neviděla). Dopad mimo přijímající polovinu je touchback, pod ten se nejde.
     */
    public static function volnyMic(GameState $state): ?Position
    {
        $ball = $state->getBall();
        if ($ball->isHeld() === false && $ball->isOnPitch() === true) {
            return $ball->getPosition();
        }
        $dopad = $state->getKickoffLanding();
        $kopajici = $state->getKickingTeam();
        if ($dopad === null || $kopajici === null) {
            return null;
        }

        return (new ScatterCalculator())->isInReceivingHalf($dopad, $kopajici->opponent()) === true ? $dopad : null;
    }

    /**
     * Blitz! (P358): hráč už stojí pod míčem ve vzduchu ⇒ zůstane, při dopadu chytá. Jako C++ `keepOnLandingId`
     * (druhé review S1 2. 10.: „k míči“ ho posílalo na sousední pole a zpátky, pálilo MA i GFI).
     */
    public static function stojiPodMicemVeVzduchu(GameState $state, MatchPlayerDTO $hrac): bool
    {
        $dopad = $state->getKickoffLanding();

        return $dopad !== null && $dopad->equals(self::volnyMic($state) ?? new Position(-1, -1))
            && $hrac->getPosition()?->equals($dopad) === true;
    }

    /** Drzi tenhle hrac mic? */
    public static function jeNosic(GameState $state, int $playerId): bool
    {
        $ball = $state->getBall();

        return $ball->isHeld() && $ball->getCarrierId() === $playerId;
    }

    /**
     * ⛔⛔ NOSIC NEBOJUJE (uzivatel 12.09.: "nosic nesmi blitzovat ani jit
     *   vedle soupere -- na blitz mame mit lepsi kandidaty a asistenty").
     *   Blok, blitz, multiblok i faul ho postavi k souperi a riskuji jeho
     *   srazeni s micem.
     */
    public static function nosicNebojuje(ActionType $type): bool
    {
        return in_array($type, [
            ActionType::BLOCK,
            ActionType::BLITZ,
            ActionType::MULTIPLE_BLOCK,
            ActionType::FOUL,
        ], true);
    }

    /**
     * Kolik SOUPEROVYCH zon zachyceni je na danem poli.
     *
     * ⭐ PHP39: prevzato z `TacklezoneCalculator::countTacklezones()` misto
     *   vlastni smycky. Engine navic odecita hrace, kteri zonu ZTRATILI
     *   (`hasLostTacklezones()`, tedy napr. po Hypnotic Gaze) -- kouci si to
     *   ve svych kopiich nehlidali a stali se hypnotizovaneho soupere bali.
     */
    public static function zonyZachyceni(GameState $state, Position $pos, TeamSide $side, ?int $krome = null): int
    {
        return self::tz()->countTacklezones($state, $pos, $side, $krome);
    }

    /**
     * ⛔⛔ "Postavit nosice vedle soupere nesmime uz vubec" (uzivatel 12.09.).
     *   Odtud ho souper BLOKUJE, a blok je neomezeny.
     */
    public static function jeVedleSoupere(GameState $state, Position $pos, TeamSide $side, ?int $krome = null): bool
    {
        return self::zonyZachyceni($state, $pos, $side, $krome) > 0;
    }

    /**
     * Souperovi hraci, kteri dane pole drzi v zone zachyceni.
     *
     * @return list<MatchPlayerDTO>
     */
    public static function znackujici(GameState $state, Position $pos, TeamSide $side): array
    {
        return self::tz()->getMarkingPlayers($state, $pos, $side);
    }

    /**
     * ⭐ PHP38: pravdepodobnost turnoveru za CESTU na dane pole.
     *   `successChance` z `getValidMoveTargets` uz agilitu, dodge, GFI
     *   i zony zachyceni zohlednuje (AG 2 => 33, AG 3 => 50, AG 4 => 67).
     *   ⛔ Kdyz klic chybi, pocita se 100 % uspechu -- bezpecny vychozi stav.
     *
     * @param array<string, mixed> $target polozka z `getValidMoveTargets`
     */
    public static function pTurnoverCesty(array $target): float
    {
        $sance = max(0, min(100, Raw::intOr($target, 'successChance', 100)));

        return 1 - $sance / 100;
    }

    /**
     * ⭐⭐⭐ PHP38: SKLADANI RIZIK. Turnover nastane, kdyz selze KTERAKOLI
     *   z casti akce, takze se pravdepodobnosti NESCITAJI, ale skladaji:
     *   `1 - Π(1-pᵢ)`.
     *
     * ⛔ DOLOZENY ROZPOR, ktery tim mizi: cesta k mici 60 % a zvednuti 60 %
     *   se do 13.09. odecitaly jako DVE NEZAVISLE POKUTY, prestoze skutecna
     *   sance turnoveru je `1 - 0,6*0,6 = 64 %` -- a to cislo nikde nevznikalo.
     */
    public static function pTurnoverCelkem(float ...$p): float
    {
        $prezije = 1.0;
        foreach ($p as $jedna) {
            $prezije *= 1 - max(0.0, min(1.0, $jedna));
        }

        return 1 - $prezije;
    }

    /** ⭐ PHP38: kandidat s timhle rizikem uz patri do vrstvy NOUZE. */
    public static function jeNouze(float $pT): bool
    {
        return $pT >= self::NOUZE_PRAH;
    }

    /**
     * Kostky bloku VCETNE ASISTENCI -- pres `StrengthCalculator`, ktery je
     * pocita uz pro engine.
     *
     * @param int $bonusObrance +2 u Multiple Blocku (`BlockHandler:468`)
     * @param Position|null $odkud pole, ze ktereho utocnik blokuje (u blitzu pole dopadu); null = kde stoji.
     *   Asistence obrance se pocitaji kolem tohoto pole (ř. 1662-1669), proto se na nej utocnik presune.
     * @param int $bonusUtocnika sila navic pred asistencemi (Horns v blitzu, uspesny Dauntless)
     * @return array{count: int, attackerChooses: bool, signed: int}
     */
    public static function kostkyBloku(
        StrengthCalculator $str,
        GameState $state,
        MatchPlayerDTO $utocnik,
        MatchPlayerDTO $obrance,
        int $bonusObrance = 0,
        ?Position $odkud = null,
        int $bonusUtocnika = 0,
    ): array {
        if ($odkud !== null && $utocnik->getPosition() !== null && $odkud->equals($utocnik->getPosition()) === false) {
            $utocnik = $utocnik->withPosition($odkud);
            $state = $state->withPlayer($utocnik);
        }
        $up = $utocnik->getPosition();
        $op = $obrance->getPosition();
        if ($up === null || $op === null) {
            return ['count' => 1, 'attackerChooses' => true, 'signed' => 1];
        }

        $info = $str->getBlockDiceInfo(
            $str->calculateEffectiveStrength($state, $utocnik, $op) + $bonusUtocnika,
            $str->calculateEffectiveStrength($state, $obrance, $up) + $bonusObrance,
        );

        // ⭐ Znamenkovy pocet kostek: kladne = vybira utocnik. Oba kouci si
        //   ho pocitali sami, Greedy dokonce na trech mistech.
        $info['signed'] = $info['attackerChooses'] ? $info['count'] : -$info['count'];

        return $info;
    }

    /**
     * ⭐ P227 (uzivatel 21.10.2026: „Tri proti nedava smysl ani proti nosici“; ke dvema proti „3b“ = jen
     *   na nosice). Smi kouc poslat `$utocnik` blitzem na `$obrance`? Obrance voli ze 3+ kostek ⇒ nikdy;
     *   ze 2 ⇒ jen na soupeřova nosice mice. Kostky z pole `$dopad`, odkud hra po dobehu opravdu blokuje
     *   (`RulesEngine::blitzLandingSquares`), s Horns (+1 v blitzu, ř. 8172-8175).
     *   JEDINE misto pravidla v PHP -- vola ho nabidka blitzu obou koucu. Parita s C++ `blitzDiceAllowed`
     *   (sloučeno 26.10., `64fcb256`). Dřív PHP kouci blitz do kostek, kde voli obrance, nabizeli:
     *   Learning jen s pokutou (bonus za nosice ji prebil), Greedy bez prahu.
     * ⭐ Dauntless (uzivatel 26.10. „2 ano“): blitz, ktery prah neprojde, smi, kdyz se Dauntless povede
     *   aspon ve 2 ze 3 pripadu A kostky po uspechu prah projdou. Pravidla ř. 8023-8035: D6 + sila > sila
     *   soupere (obe pred asistencemi, po ostatnich upravach) ⇒ stejna sila; sance (6 − rozdil) / 6 ≥ 2/3
     *   ⇔ rozdil ≤ 2.
     */
    public static function blitzKostkamiPovolen(
        StrengthCalculator $str,
        GameState $state,
        MatchPlayerDTO $utocnik,
        MatchPlayerDTO $obrance,
        Position $dopad,
    ): bool {
        $naNosice = $state->getBall()->isHeld() && $state->getBall()->getCarrierId() === $obrance->getId();
        $projde = static fn(int $signed): bool => $signed > -2 || ($signed === -2 && $naNosice);
        $horns = $utocnik->hasSkill(SkillName::Horns) ? 1 : 0;
        if ($projde(self::kostkyBloku($str, $state, $utocnik, $obrance, 0, $dopad, $horns)['signed']) === true) {
            return true;
        }
        if ($utocnik->hasSkill(SkillName::Dauntless) === false) {
            return false;
        }
        $rozdil = $obrance->getStats()->getStrength() - ($utocnik->getStats()->getStrength() + $horns);
        if ($rozdil <= 0 || $rozdil > 2) {
            return false;
        }

        return $projde(self::kostkyBloku($str, $state, $utocnik, $obrance, 0, $dopad, $horns + $rozdil)['signed']);
    }

    /**
     * ⭐⭐ PHP38: PRAVDEPODOBNOST TURNOVERU Z BLOKU -- misto zaporne pokuty.
     *
     * ⛔ DOLOZENY ROZPOR, ktery tim mizi: `BLOCK_DICE_VALUE` mela zapornou
     *   pulku (`2-` = -1,5, `3-` = -3,0) a komentar u ni sliboval vyjimku
     *   "bonus za nosice to muze prebit" -- jenze -3,0 neprebije +0,8 NIKDY.
     *   Zakaz byl zapsany VELIKOSTI CISLA a nedelal to, co tvrdil.
     *   ⇒ Ted je nebezpeci bloku PRAVDEPODOBNOST, ne konstanta: dve kostky
     *   proti vyjdou na 55,6 %, tri proti na 70,4 % -- oboje nad prahem
     *   NOUZE, takze se takovy blok zahraje jen tehdy, kdyz nic jineho neni.
     *
     * @param array{count: int, attackerChooses: bool} $kostky
     */
    public static function pTurnoverBloku(array $kostky, MatchPlayerDTO $utocnik): float
    {
        // ⭐ Block (a Wrestle) meni Both Down z turnoveru na pouhy pad --
        //   viz `BlockHandler.php:864-917`.
        $naKostku = ($utocnik->hasSkill(SkillName::Block) || $utocnik->hasSkill(SkillName::Wrestle))
            ? self::KOSTKA_TURNOVER_S_BLOCKEM
            : self::KOSTKA_TURNOVER;

        $pocet = max(1, $kostky['count']);

        // Utocnik si vybira => turnover jen kdyz jsou SPATNE VSECHNY kostky.
        if ($kostky['attackerChooses'] === true) {
            return $naKostku ** $pocet;
        }

        // Souper vybira => staci, aby byla spatna JEDNA.
        return 1 - (1 - $naKostku) ** $pocet;
    }

    /**
     * ⛔ FAUL NENI TURNOVER -- `FoulHandler.php:110` to rika doslova:
     *   "Foul is NEVER a turnover (even with ejection)". Riziko faulu je tedy
     *   ZTRATA HRACE, ne ztrata tahu, a nepatri do turnoverove brany.
     *   Vraci se pravdepodobnost VYHOZENI (dvojka, 6 z 36; Sneaky Git nula).
     */
    public static function pVyhozeniZaFaul(MatchPlayerDTO $faulujici): float
    {
        return $faulujici->hasSkill(SkillName::SneakyGit) ? 0.0 : self::FAUL_VYHOZENI;
    }

    /**
     * ⛔ DOSAH PRIHRAVKY PRES ENUM, NE PRES RETEZEC (PHP39).
     *   Engine vraci 'quick_pass'/'short_pass'/'long_pass'/'long_bomb';
     *   oba kouci mely v `match` klice 'quick'/'short'/'long'/'bomb', takze
     *   vetev NIKDY nesedla a vsechny dosahy mely tutez cenu.
     *   ⇒ `PassRange::tryFrom()` na preklep spadne do `null`, a ten uz kazdy
     *   kouc resi vlastni vychozi vetvi.
     */
    public static function dosahPrihravky(mixed $range): ?PassRange
    {
        return is_string($range) ? PassRange::tryFrom($range) : null;
    }

    /** P266: do kolika polí od cíle HMP přihrávky nesmí stát soupeř (3 rozptyly, r. 8167-8168); C++ kHailMaryClearRadius. */
    public const int HAIL_MARY_VOLNO = 3;

    /**
     * P266 (uživatel 9.11.2026: „hail mary když je oponent daleko“, upřesnil „obojí“) — cíle PŘIHRÁVKY pro kouče AI
     * na jednom místě: pravítko jako dřív + Hail Mary (mimo pravítko, ne ve vánici — RulesEngine/ThrowTarget) jen
     *  na stojícího spoluhráče vpřed, do HAIL_MARY_VOLNO polí od něj žádný stojící soupeř, a jen jako
     *    POSLEDNÍ akce tahu (ostatní naši už táhli) — nechycená HMP je turnover.
     * Parita s C++ rules_engine.cpp / helpers.cpp hailMaryPassWorthOffering (C++ podmínku „poslední akce“ nemá —
     * turnover tam ocení hledání). Bomba má vlastní výběr: Engine\BombTarget (review 9.11. M4).
     *
     * @return list<array{x: int, y: int, range: string}>
     */
    public static function cileHoduProAi(RulesEngine $rules, GameState $state, MatchPlayerDTO $hazec): array
    {
        $odkud = $hazec->getPosition();
        if ($odkud === null) {
            return [];
        }
        $strana = $hazec->getTeamSide();
        $posledni = true;
        foreach ($state->getPlayersOnPitch($strana) as $p) {
            if ($p->getId() !== $hazec->getId() && $p->canAct()) {
                $posledni = false;
                break;
            }
        }
        $cile = [];
        // Hail Mary jen jako poslední akce ⇒ jinak ho RulesEngine vůbec nepočítá (simplify 9.11., výsledek stejný)
        foreach ($rules->getPassTargets($state, $hazec, sHailMary: $posledni) as $t) {
            if ($t['range'] !== 'hail_mary') {
                $cile[] = $t;
                continue;
            }
            $pos = new Position($t['x'], $t['y']);
            $kdo = $state->getPlayerAtPosition($pos);
            if ($kdo === null || $kdo->getState() !== PlayerState::STANDING) {
                continue;
            }
            if ($kdo->getTeamSide() !== $strana || $posledni === false
                || self::doKoncoveZony($strana, $t['x']) >= self::doKoncoveZony($strana, $odkud->getX())) {
                continue;
            }
            if ($state->maHraceDo($strana->opponent(), $pos, self::HAIL_MARY_VOLNO, true) === false) {
                $cile[] = $t;
            }
        }
        return $cile;
    }

    /** P270: o kolik sloupců vpřed musí hod spoluhráčem nosiče posunout (3 rozptyly); C++ kTtmMinGain. */
    public const int TTM_MIN_ZISK = 4;

    /**
     * P270 (9.11.2026, převod P268; uživatel „bomba i hod spoluhráčem“) — parita s C++ offerBombAndTtmMacros:
     * hráč s Throw Team-Mate hodí sousedního stojícího nosiče míče s Right Stuff na prázdné pole rychlou/krátkou
     * přihrávkou (r. 8608-8609) aspoň TTM_MIN_ZISK sloupců k endzóně; po přistání smí nosič ještě táhnout (Right
     * Stuff, P269). Mezi takovými nejblíž endzóně, při shodě s méně zónami soupeře (přistání −1 za zónu).
     *
     * @return array{targetId: int, targetX: int, targetY: int}|null
     */
    public static function hodSpoluhraceProAi(RulesEngine $rules, GameState $state, MatchPlayerDTO $hazec): ?array
    {
        $odkud = $hazec->getPosition();
        $strana = $hazec->getTeamSide();
        $nosic = self::nosic($state, $strana);
        $np = $nosic?->getPosition();
        // kdo smí koho hodit: RulesEngine::getThrowTeamMateTargets (simplify 9.11.: dřív tu vlastní kopie podmínek)
        if ($odkud === null || $nosic === null || $np === null || $state->getTeamState($strana)->isPassUsedThisTurn()
            || in_array($nosic, $rules->getThrowTeamMateTargets($state, $hazec), true) === false) {
            return null;
        }
        $nejDal = self::doKoncoveZony($strana, $np->getX()) - self::TTM_MIN_ZISK + 1;
        $nejZony = PHP_INT_MAX;
        $cil = null;
        for ($dx = -7; $dx <= 7; $dx++) {
            for ($dy = -7; $dy <= 7; $dy++) {
                $t = new Position($odkud->getX() + $dx, $odkud->getY() + $dy);
                // levné kontroly napřed; zóny jen kandidátovi, který se s nejlepším porovná
                if ($t->isOnPitch() === false || ThrowTarget::ttm($odkud, $t) === null) {
                    continue;
                }
                $d = self::doKoncoveZony($strana, $t->getX());
                if ($d > $nejDal || $state->getPlayerAtPosition($t) !== null) {
                    continue;
                }
                $z = self::zonyZachyceni($state, $t, $strana);
                if ($d < $nejDal || ($cil !== null && $z < $nejZony)) {
                    $nejDal = $d;
                    $nejZony = $z;
                    $cil = $t;
                }
            }
        }
        return $cil === null ? null : ['targetId' => $nosic->getId(), 'targetX' => $cil->getX(), 'targetY' => $cil->getY()];
    }
}
