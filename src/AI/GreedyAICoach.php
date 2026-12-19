<?php

declare(strict_types=1);

namespace App\AI;

use App\DTO\GameState;
use App\Engine\Formation;
use App\ValueObject\Raw;
use App\DTO\MatchPlayerDTO;
use App\Engine\RulesEngine;
use App\Engine\BombTarget;
use App\Engine\Action\BlitzHandler;
use App\Engine\Action\BlockHandler;
use App\Engine\StrengthCalculator;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;

/** @phpstan-import-type MoveTarget from \App\Engine\RulesEngine */
final class GreedyAICoach implements AICoachInterface
{
    /**
     * P379b: stupně cíle blitzu (uživatel 16. 12. 2026) — nosič > surf jiného > ostatní. Uvnitř stupně kostky × 30 (nejvýš
     * 90 < odstup 200), u nosiče šance srazit × 90 (P379c); surf nosiče jen při shodě šance (0,01 < nejmenší rozdíl
     * dvou šancí × 90 ≈ 0,4).
     */
    private const int BLITZ_STUPEN_NOSIC = 500;
    private const int BLITZ_STUPEN_SURF = 300;
    private const int BLITZ_STUPEN_OSTATNI = 100;
    private const int BLITZ_SANCE_NOSICE = 90;
    private const float BLITZ_SURF_NOSICE = 0.01;

    private readonly StrengthCalculator $strCalc;

    /**
     * ⭐⭐ PHP40 (14.09.2026): CACHE POHYBOVYCH POLI NA JEDNO ROZHODNUTI.
     *   Tataz vec jako v `LearningAICoach` -- `getValidMoveTargets()` se pro
     *   tehoz hrace a tyz stav volal v jednom `decideAction()` vickrat.
     *
     * ⛔⛔ UZIVATEL 14.09.: "cache je vzdy ta, na kterou se musi davat pozor --
     *   kdyz neco nefunguje, je prvni ke kontrole."
     * ⇒ Platnost je proto UMYSLNE uzka: zije jen po dobu jednoho
     *   `decideAction()` a na jeho zacatku se ZAHAZUJE. Uvnitr jednoho
     *   rozhodnuti se deska nemeni -- kouc nic neprovadi, jen ocenuje nabidku.
     *
     * @var array<int, list<MoveTarget>>
     */
    private array $poleCache = [];

    /** ⭐ `BB_CACHE_SELFCHECK=1` = kazde cteni se dopocita znovu a porovna. */
    private readonly bool $kontrolaCache;

    /** ⭐ `BB_CACHE_OFF=1` = chovej se, jako by cache nebyla (jen pro mereni). */
    private readonly bool $cacheVypnuta;

    public function __construct()
    {
        $this->strCalc = new StrengthCalculator();
        $this->kontrolaCache = getenv('BB_CACHE_SELFCHECK') === '1';
        $this->cacheVypnuta = getenv('BB_CACHE_OFF') === '1';
    }

    /**
     * Pohybova pole hrace v aktualnim rozhodnuti. Viz `$poleCache`.
     *
     * @return list<MoveTarget>
     */
    private function moznaPole(GameState $state, RulesEngine $rules, int $playerId): array
    {
        if ($this->cacheVypnuta === true) {
            return $rules->getValidMoveTargets($state, $playerId);
        }

        if (isset($this->poleCache[$playerId]) === false) {
            $this->poleCache[$playerId] = $rules->getValidMoveTargets($state, $playerId);

            return $this->poleCache[$playerId];
        }

        if ($this->kontrolaCache === true) {
            $cerstve = $rules->getValidMoveTargets($state, $playerId);
            if ($cerstve !== $this->poleCache[$playerId]) {
                throw new \RuntimeException(
                    "CACHE POHYBU VRACI JINOU ODPOVED NEZ VYPOCET (hrac {$playerId}). "
                    . 'Klic cache nepokryva vsechno, co odpoved meni.',
                );
            }
        }

        return $this->poleCache[$playerId];
    }

    public function decideAction(GameState $state, RulesEngine $rules): array
    {
        // ⛔ Cache plati JEN pro tohle jedno rozhodnuti (viz `$poleCache`).
        $this->poleCache = [];

        $side = $state->getActiveTeam();
        $actions = $rules->getAvailableActions($state);

        // ⛔⛔⛔ OPRAVA 11.09.2026 -- polozka #1 auditu "kde engine ukoncuje tah".
        //   `$bestAction` startoval na END_TURN, takze END_TURN vyhraval
        //   VYCHOZI HODNOTOU: stacilo, aby `scoreAction` vratil `null` pro
        //   vsechny nabidnute akce, a ukoncilo se kolo CELEHO TYMU.
        //   A `null` vraci snadno -- `scoreMove` zahazuje tah se skore `<= 0`
        //   a pro `throw_team_mate` rameno vubec neni.
        //
        // ⭐ ZMERENO PRED OPRAVOU (60 her, 12 135 rozhodnuti,
        //   `cli/diag_ai_endturn_20260911.php`): 0,6 % rozhodnuti, ale
        //   **3,7 % KOL**, prumer **7,19 hrace** propadlo, maximum **11**,
        //   tedy cely tym. Rozpad podle toho, co skorer videl a zahodil:
        //   `move` 66,7 %, `throw_team_mate` 33,3 %.
        //
        // ⭐ PRAVIDLOVA KOTVA (`rules_bb2016.txt` r. 363-367 + uzavreny
        //   sedmicленny katalog turnoveru r. 368-384): "skorer nic neohodnotil"
        //   v tom katalogu NENI. Ukoncit tah tady je vada, ne prisnost.
        //
        // ⇒ Oprava je TATAZ jako v C++ enginu (`0630f854`, `greedyPolicy`) a
        //   v `RandomAICoach` (`b0d01ccb`): kdyz nic neskorovalo, vrat PRVNI
        //   HRATELNOU akci z nabidky; END_TURN az kdyz nabidka nic nema.
        //   Zadne nove skore se tu nevymysli -- je to zamerne nejslabsi mozna
        //   oprava, ktera jen prestane zahazovat kolo.
        //
        // ⚠️ Co se tim NEMENI: prah `$bestScore <= 0` ve `scoreMove` ani
        //   chybejici rameno pro `throw_team_mate`. Obojí je vlastni polozka
        //   (viz fronta), protoze zmena prahu uz je NOVA HEURISTIKA, ne oprava
        //   s jedinym resenim.
        $bestScore = -1;
        $bestAction = null;
        $bestPoradi = PHP_INT_MAX;
        // P382 (uživatel 19.12.2026 „přednost má klec“): KOHO blitzovat určuje klíč `klic` (stupně cíle, pruh klece);
        //   ZDA blitzovat jako dřív nejvyšší `score` blitzu na jeho místě v pořadí nabídky (shoda = dřívější) — nezávislá
        //   kontrola 19.12.: se skóre cíle z klíče blitz v S10 vůbec nepadl.
        $nejBlitz = null;
        $maxBlitzScore = -1;
        $maxBlitzPoradi = PHP_INT_MAX;
        $maxBlitzHrac = null;
        $fallbackPlayerId = null;

        foreach ($actions as $poradi => $action) {
            $type = ActionType::from($action['type']);
            $playerId = $action['playerId'] ?? null;

            if ($type === ActionType::END_TURN) {
                continue;
            }
            // ⏸ PHP25: schopnost "nic nedelat" uz v enginu JE, ale kouc ji
            //   zatim NEPOUZIVA -- kdy ji ma volit, je vlastni rozhodnuti
            //   (jinak by se tise vratila vada, kterou PHP13/PHP24 zaviraly).
            if ($type === ActionType::STAND_PAT) {
                continue;
            }

            if ($type === ActionType::SETUP_PLAYER || $type === ActionType::END_SETUP) {
                continue;
            }
            // P358: kdo stojí pod míčem ve vzduchu (Blitz!), zůstane — při dopadu chytá (C++ `keepOnLandingId`)
            if ($playerId !== null && CoachHeuristics::stojiPodMicemVeVzduchu($state, $state->requirePlayer($playerId)) === true) {
                continue;
            }
            if ($playerId === null) {
                continue;
            }

            $scored = $this->scoreAction($state, $rules, $type, $playerId, $side);
            if ($scored !== null) {
                if ($scored['action'] === ActionType::BLITZ) {
                    if ($nejBlitz === null || ($scored['klic'] ?? $scored['score']) > ($nejBlitz['klic'] ?? $nejBlitz['score'])) {
                        $nejBlitz = $scored;
                    }
                    if ($scored['score'] > $maxBlitzScore) {
                        $maxBlitzScore = $scored['score'];
                        $maxBlitzPoradi = $poradi;
                        $maxBlitzHrac = $playerId;
                    }
                } elseif ($scored['score'] > $bestScore) {
                    $bestScore = $scored['score'];
                    $bestAction = ['action' => $scored['action'], 'params' => $scored['params']];
                    $bestPoradi = $poradi;
                }
                continue;
            }

            // ⭐ Jen si zapamatuj, KOHO by se zachrana tykala. Postavit ji
            //   tady by znamenalo pustit pathfinder podruhe pro tehoz hrace
            //   (uvnitr `scoreMove` uz bezel) -- a v 99,4 % rozhodnuti se
            //   vysledek zahodi, protoze nakonec neco skoruje.
            if ($fallbackPlayerId === null && $type === ActionType::MOVE) {
                $fallbackPlayerId = $playerId;
            }
        }

        if ($nejBlitz !== null && ($maxBlitzScore > $bestScore || ((float) $maxBlitzScore === (float) $bestScore && $bestAction !== null && $maxBlitzPoradi < $bestPoradi))) {
            $vyhrazeni = array_values(array_filter([Raw::nullableInt($nejBlitz['params'], 'playerId'), $maxBlitzHrac], static fn(?int $id): bool => $id !== null));

            return CoachHeuristics::napredPomocnikKBlitzu($this->strCalc, $rules, $state, $side, $actions, $vyhrazeni)
                ?? ['action' => $nejBlitz['action'], 'params' => $nejBlitz['params']];
        }
        if ($bestAction !== null) {
            return $bestAction;
        }

        return ($fallbackPlayerId !== null
                ? $this->buildFallbackMove($state, $rules, $fallbackPlayerId, $side)
                : null)
            ?? ['action' => ActionType::END_TURN, 'params' => []];
    }

    /**
     * Postav POHYB, ktery skorer odmitl ohodnotit (skore `<= 0`), aby se dal
     * zahrat aspon jako zachrana pred propadnutim kola.
     *
     * ⛔ Vraci `null`, kdyz hrac nema kam -- tim se vyradi z uvahy misto toho,
     *    aby ukoncil kolo (tataz past jako v `RandomAICoach`, `71f8ac17`).
     * ⭐ Jen MOVE: ostatni typy, ktere skorer vraci `null`, tenhle kouc
     *    postavit neumi, a `BALL_AND_CHAIN` se sem nedostane vubec --
     *    `scoreBallAndChain` ma navratovy typ `array` a vzdy skoruje 200.
     *
     * @return array{action: ActionType, params: array<string, mixed>}|null
     */
    private function buildFallbackMove(
        GameState $state,
        RulesEngine $rules,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $targets = $this->moznaPole($state, $rules, $playerId);
        if ($targets === []) {
            return null;
        }

        // Nejdal k souperove koncove zone, tedy postup vpred. Jeden pruchod
        // s `min` -- tridit cele pole kvuli jednomu prvku je zbytecne.
        $endZoneX = CoachHeuristics::endZoneX($side);
        $best = $targets[0];
        $bestDist = abs($best['x'] - $endZoneX);
        foreach ($targets as $t) {
            $d = abs($t['x'] - $endZoneX);
            if ($d < $bestDist) {
                $bestDist = $d;
                $best = $t;
            }
        }

        return [
            'action' => ActionType::MOVE,
            'params' => ['playerId' => $playerId, 'x' => $best['x'], 'y' => $best['y']],
        ];
    }

    public function setupFormation(GameState $state, TeamSide $side): GameState
    {
        return Formation::place($state, $side, Formation::basic($side));
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float, klic?: int|float}|null
     */
    private function scoreAction(
        GameState $state,
        RulesEngine $rules,
        ActionType $type,
        int $playerId,
        TeamSide $side,
    ): ?array {
        // ⛔⛔ NOSIC NEBLOKUJE A NEBLITZUJE -- tataz oprava jako v
        //   `LearningAICoach` (uzivatel 12.09.).
        if (CoachHeuristics::jeNosic($state, $playerId)
            && CoachHeuristics::nosicNebojuje($type)) {
            return null;
        }

        return match ($type) {
            ActionType::MOVE => $this->scoreMove($state, $rules, $playerId, $side),
            ActionType::BLOCK => $this->scoreBlock($state, $playerId, $side),
            ActionType::BLITZ => $this->scoreBlitz($state, $rules, $playerId, $side),
            ActionType::PASS => $this->scorePass($state, $rules, $playerId, $side),
            ActionType::HAND_OFF => $this->scoreHandOff($state, $rules, $playerId, $side),
            ActionType::FOUL => $this->scoreFoul($state, $rules, $playerId),
            ActionType::BALL_AND_CHAIN => $this->scoreBallAndChain($playerId),
            ActionType::HYPNOTIC_GAZE => $this->scoreHypnoticGaze($state, $rules, $playerId, $side),
            ActionType::BOMB_THROW => $this->scoreBombThrow($state, $playerId),
            ActionType::THROW_TEAM_MATE => $this->scoreThrowTeamMate($state, $rules, $playerId),
            ActionType::MULTIPLE_BLOCK => $this->scoreMultipleBlock($state, $playerId, $side),
            default => null,
        };
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    /**
     * Cena rizika v mericich jednotkach `scoreMove` (0-1000).
     *
     * ⭐ `successChance` z nabidky uz agilitu zohlednuje: AG 2 => 33,
     *    AG 3 => 50, AG 4 => 67. Pod 50 % se pripocitava tvrda privazka --
     *    uzivatel 12.09.: "ma ho zastavit, ze je dodge hodne nebezpecny pro nej."
     *
     * @param MoveTarget $target
     */
    private static function riskPenalty(array $target, bool $isCarrier): float
    {
        $sance = max(0, min(100, Raw::intOr($target, 'successChance', 100)));
        $vaha = $isCarrier ? 500.0 : 150.0;
        $pokuta = (1 - $sance / 100) * $vaha;
        if ($sance < 50) {
            $pokuta += $isCarrier ? 400.0 : 200.0;
        }

        return $pokuta;
    }

    /** @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null */
    private function scoreMove(
        GameState $state,
        RulesEngine $rules,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $targets = $this->moznaPole($state, $rules, $playerId);
        if ($targets === []) {
            return null;
        }

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return null;
        }

        $ball = $state->getBall();
        $volnyMic = CoachHeuristics::volnyMic($state);
        $isCarrier = CoachHeuristics::jeNosic($state, $playerId);
        $endZoneX = CoachHeuristics::endZoneX($side);

        $bestTarget = null;
        $bestScore = -1;

        foreach ($targets as $target) {
            $score = 0;
            $pos = new Position($target['x'], $target['y']);

            // Score touchdown: ball carrier reaching end zone
            if ($isCarrier && $pos->isInEndZone($side !== TeamSide::HOME)) {
                // ⛔ RIZIKO PODLE TOHO, KDO HO PODSTUPUJE (12.09.2026) -- tataz
                //   oprava jako v `LearningAICoach`. Pausal `dodges * 30`
                //   stal stejne trpaslika s AG 2 (sance 33 %) i elfa s AG 4 (67 %).
                $riskPenalty = self::riskPenalty($target, $isCarrier);
                $score = 1000 - $riskPenalty;
                if ($bestTarget === null || $score > $bestScore) {
                    $bestTarget = $target;
                    $bestScore = $score;
                }
                continue;
            }

            // Pick up ball: move to loose ball position (P358: i pod míč ve vzduchu po Blitz!)
            if ($volnyMic !== null) {
                if ($pos->equals($volnyMic) === true) {
                    // ⛔ RIZIKO PODLE TOHO, KDO HO PODSTUPUJE (12.09.2026) -- tataz
                    //   oprava jako v `LearningAICoach`. Pausal `dodges * 30`
                    //   stal stejne trpaslika s AG 2 (sance 33 %) i elfa s AG 4 (67 %).
                    $riskPenalty = self::riskPenalty($target, $isCarrier);
                    $score = 400 - $riskPenalty;
                    if ($bestTarget === null || $score > $bestScore) {
                        $bestTarget = $target;
                        $bestScore = $score;
                    }
                    continue;
                }
            }

            // ⭐ KLEC -- ROH ANO, HRANA NE (12.09.2026, tataz oprava jako
            //   v `LearningAICoach`). Do ted stacila JAKAKOLI sousednost
            //   s nosicem, z cehoz vznikla hvezda, ne klec. Klec je nosic
            //   + ctyri DIAGONALNI rohy.
            if ($isCarrier === false && $ball->isHeld() && $ball->getCarrierId() !== null) {
                $carrier = $state->getPlayer($ball->getCarrierId());
                if ($carrier !== null && $carrier->getTeamSide() === $side) {
                    $carrierPos = $carrier->getPosition();
                    if ($carrierPos !== null
                        && CoachHeuristics::jeRohKlece($carrierPos, $pos)) {
                        // ⛔ RIZIKO PODLE TOHO, KDO HO PODSTUPUJE (12.09.2026) -- tataz
                        //   oprava jako v `LearningAICoach`. Pausal `dodges * 30`
                        //   stal stejne trpaslika s AG 2 (sance 33 %) i elfa s AG 4 (67 %).
                        $riskPenalty = self::riskPenalty($target, $isCarrier);
                        $score = 200 - $riskPenalty;
                    }
                }
            }

            // ⛔⛔ NOSIC NESMI SKONCIT VEDLE SOUPERE (uzivatel 12.09.) --
            //   odtud ho souper BLOKUJE, a blok je neomezeny.
            if ($isCarrier === true) {
                foreach ($state->getPlayersOnPitch($side->opponent()) as $nepritel) {
                    if ($nepritel->getState() !== PlayerState::STANDING) {
                        continue;
                    }
                    $np = $nepritel->getPosition();
                    if ($np !== null && $np->distanceTo($pos) === 1) {
                        $score -= 500;
                        break;
                    }
                }
            }

            // Move forward: closer to opponent end zone
            $distToEndZone = abs($target['x'] - $endZoneX);
            $currentPos = $player->getPosition();
            if ($currentPos !== null) {
                $currentDist = abs($currentPos->getX() - $endZoneX);
                $advancement = $currentDist - $distToEndZone;
                if ($advancement > 0) {
                    // ⛔ RIZIKO PODLE TOHO, KDO HO PODSTUPUJE (12.09.2026) -- tataz
                    //   oprava jako v `LearningAICoach`. Pausal `dodges * 30`
                    //   stal stejne trpaslika s AG 2 (sance 33 %) i elfa s AG 4 (67 %).
                    $riskPenalty = self::riskPenalty($target, $isCarrier);
                    $score = max($score, 50 + $advancement * 10 - $riskPenalty);
                }
            }

            if ($score > $bestScore) {
                $bestScore = $score;
                $bestTarget = $target;
            }
        }

        if ($bestTarget === null || $bestScore <= 0) {
            return null;
        }

        return [
            'action' => ActionType::MOVE,
            'params' => ['playerId' => $playerId, 'x' => $bestTarget['x'], 'y' => $bestTarget['y']],
            'score' => $bestScore,
        ];
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scoreBlock(
        GameState $state,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $player = $state->getPlayer($playerId);
        if ($player === null || $player->getPosition() === null) {
            return null;
        }

        $bestScore = -1;
        $bestTargetId = null;

        foreach (self::adjacentActiveEnemies($state, $player, $side) as $enemy) {

            $dice = CoachHeuristics::kostkyBloku($this->strCalc, $state, $player, $enemy)['signed'];
            $score = match (true) {
                $dice >= 2 => 300,
                $dice === 1 => 150,
                default => 50, // both down risk
            };

            // Bonus for blocking ball carrier
            $ball = $state->getBall();
            if ($ball->isHeld() && $ball->getCarrierId() === $enemy->getId()) {
                $score += 200;
            }

            if ($score > $bestScore) {
                $bestScore = $score;
                $bestTargetId = $enemy->getId();
            }
        }

        if ($bestTargetId === null) {
            return null;
        }

        return [
            'action' => ActionType::BLOCK,
            'params' => ['playerId' => $playerId, 'targetId' => $bestTargetId],
            'score' => $bestScore,
        ];
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float, klic?: int|float}|null
     */
    private function scoreBlitz(
        GameState $state,
        RulesEngine $rules,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $player = $state->getPlayer($playerId);
        if ($player === null || $player->getPosition() === null) {
            return null;
        }

        $ball = $state->getBall();
        $enemies = $state->getPlayersOnPitch($side->opponent());

        $bestKlic = -1;
        $maxScore = -1;
        $bestTargetId = null;
        $dopady = $rules->blitzLandingSquares($state, $playerId, $enemies);

        foreach ($enemies as $enemy) {
            $enemyPos = $enemy->getPosition();
            if ($enemyPos === null) {
                continue;
            }
            // Lezici ani omraceny se blokovat nesmi (`rules_bb2016.txt` r. 540-541);
            //   `LearningAICoach` je vynechava taky.
            if ($enemy->getState()->canAct() === false) {
                continue;
            }

            // ⭐ P227: ne do kostek, kde voli obrance ze 3+ (ze 2 mimo nosice) -- totez pravidlo jako
            //   `LearningAICoach` (`CoachHeuristics::blitzKostkamiPovolen`). Dřív se tu blitz vybíral bez
            //   prahu a nosič dostal +400 i do tří kostek proti.
            // OPRAVENO 29.10.2026 (review P227) -- dosah se nehlídal vůbec: vzdálený nosič vyhrál s 500
            //   a jednorázový blitz se utratil za procházku bez rány (`BlitzHandler::resolve`, P82).
            $dopad = $dopady[$enemy->getId()] ?? null;
            if ($dopad === null || CoachHeuristics::blitzKostkamiPovolen($this->strCalc, $state, $player, $enemy, $dopad) === false) {
                continue;
            }

            // ⭐ P379b (uživatel 16. 12. 2026: „sražení nosiče > surf nosiče > surf jiného hráče > vše ostatní“): stupně,
            //   kostky (nejvýš 3 × 30) je nepřeskočí. Surf = rána z pole dopadu pošle cíl do davu (ř. 639, 650-651,
            //   `BlitzHandler::blitzPosleDoDavu`). U nosiče rozhoduje šance srazit (P379c), surf jen při shodě.
            //   Dřív 500 nosič / 100 ostatní a surf se neznal: cíl se dvěma kostkami předběhl soupeře, který jde do davu.
            $surf = BlitzHandler::blitzPosleDoDavu($state, $player, $enemy, $dopad);

            // Bonus for favorable strength -- OPRAVENO 29.10.2026 (P227): kostky z pole dopadu a s Horns,
            //   dřív z pole, kde hráč stojí (asistence obránce se počítají kolem pole bloku, ř. 1662-1669).
            $dice = CoachHeuristics::kostkyBloku(
                $this->strCalc,
                $state,
                $player,
                $enemy,
                0,
                $dopad,
                $player->hasSkill(SkillName::Horns) ? 1 : 0,
            )['signed'];
            if ($ball->isHeld() && $ball->getCarrierId() === $enemy->getId()) {
                // OPRAVENO 19.12.2026 (P379c) -- šance srazit se odhadovala jen počtem kostek (× 30) a surf +10 pak
                //   rozhodl i proti blitzujícímu, který srazí častěji (Tackle proti Dodge, ř. 8566-8571). Teď skutečná
                //   šance srazit nebo vyrazit míč z pole dopadu (`BlockHandler::sanceSrazitNeboVyrazit`).
                $naDopadu = $player->withPosition($dopad);
                $sance = BlockHandler::sanceSrazitNeboVyrazit($state->withPlayer($naDopadu), $naDopadu, $enemy, true, $dice, static fn(GameState $s): bool => $surf);
                //   Kostky proti (volí obránce; P227 je pouští jen na nosiče) dál bez bonusu jako dřív (× max(0, kostky)) —
                //   jinak by blitz 2 proti (500 + k²·90) předběhl blok nosiče 2 pro (300 + 200), review P379c.
                $score = self::BLITZ_STUPEN_NOSIC + ($dice > 0 ? $sance * self::BLITZ_SANCE_NOSICE : 0.0) + ($surf ? self::BLITZ_SURF_NOSICE : 0.0);
            } else {
                $score = ($surf ? self::BLITZ_STUPEN_SURF : self::BLITZ_STUPEN_OSTATNI) + max(0, $dice) * 30;
            }
            // P382 (N2 z C++, uživatel 19.12.2026 „přednost má klec“): soupeř v pruhu postupu klece má mezi blitzy přednost
            //   před surfem (klíč `klic`); proti pohybu a jiným akcím soutěží blitz svým `score` jako dřív.
            //   P388 (uživatel 19.12.2026): jen na 2+ kostky — na 1 kostku napřed pomocník (`decideAction`), jinak surf a dál.
            $klic = $score + (CoachHeuristics::vPruhuKlece($state, $enemy, $side) && $dice >= 2 ? self::BLITZ_STUPEN_NOSIC : 0);
            $maxScore = max($maxScore, $score);   // proti jiným akcím nejlepší cíl, jako před P382

            if ($klic > $bestKlic) {
                $bestKlic = $klic;
                $bestTargetId = $enemy->getId();
            }
        }

        if ($bestTargetId === null) {
            return null;
        }

        return [
            'action' => ActionType::BLITZ,
            'params' => ['playerId' => $playerId, 'targetId' => $bestTargetId],
            'score' => $maxScore,
            'klic' => $bestKlic,
        ];
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scorePass(
        GameState $state,
        RulesEngine $rules,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return null;
        }

        $targets = CoachHeuristics::cileHoduProAi($rules, $state, $player);   // P266: i Hail Mary
        if ($targets === []) {
            return null;
        }

        $endZoneX = CoachHeuristics::endZoneX($side);
        $bestScore = -1;
        $bestTarget = null;

        foreach ($targets as $target) {
            $targetPos = new Position($target['x'], $target['y']);
            // Prefer passing to a teammate closer to the end zone
            $receiver = $state->getPlayerAtPosition($targetPos);
            if ($receiver === null || $receiver->getTeamSide() !== $side) {
                continue;
            }

            $distToEndZone = abs($target['x'] - $endZoneX);
            $score = 150 - $distToEndZone * 5;

            // Prefer shorter passes (more accurate)
            $rangePenalty = match ($target['range']) {
                // ⛔ OPRAVA 13.09. (simplify/reuse): klice byly 'quick'/'short'/
                //   'long'/'bomb', ale engine vraci 'quick_pass'/'short_pass'/
                //   'long_pass'/'long_bomb' -- `match` tedy NIKDY nesedl
                //   a vsechny dosahy mely tutez cenu. V `LearningAICoach` se
                //   to opravilo rano, tady to zustalo.
                'quick_pass' => 0,
                'short_pass' => 10,
                'long_pass' => 30,
                'long_bomb' => 60,
                // P266: Hail Mary jen jako poslední akce do volna (cileHoduProAi) — vždy nepřesná, nikdy nechycená
                'hail_mary' => 70,
                default => 20,
            };
            $score -= $rangePenalty;

            if ($score > $bestScore) {
                $bestScore = $score;
                $bestTarget = $target;
            }
        }

        if ($bestTarget === null || $bestScore <= 0) {
            return null;
        }

        return [
            'action' => ActionType::PASS,
            'params' => ['playerId' => $playerId, 'targetX' => $bestTarget['x'], 'targetY' => $bestTarget['y']],
            'score' => $bestScore,
        ];
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scoreHandOff(
        GameState $state,
        RulesEngine $rules,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return null;
        }

        $targets = $rules->getHandOffTargets($state, $player);
        if ($targets === []) {
            return null;
        }

        $endZoneX = CoachHeuristics::endZoneX($side);
        $bestScore = -1;
        $bestTargetId = null;

        foreach ($targets as $receiver) {
            $receiverPos = $receiver->getPosition();
            if ($receiverPos === null) {
                continue;
            }

            $distToEndZone = abs($receiverPos->getX() - $endZoneX);
            $score = 150 - $distToEndZone * 5;

            if ($score > $bestScore) {
                $bestScore = $score;
                $bestTargetId = $receiver->getId();
            }
        }

        if ($bestTargetId === null || $bestScore <= 0) {
            return null;
        }

        return [
            'action' => ActionType::HAND_OFF,
            'params' => ['playerId' => $playerId, 'targetId' => $bestTargetId],
            'score' => $bestScore,
        ];
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scoreFoul(
        GameState $state,
        RulesEngine $rules,
        int $playerId,
    ): ?array {
        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return null;
        }

        $targets = $rules->getFoulTargets($state, $player);
        if ($targets === []) {
            return null;
        }

        // Pick the weakest armour target
        $bestTarget = $targets[0];
        $lowestArmour = $bestTarget->getStats()->getArmour();
        foreach ($targets as $target) {
            $av = $target->getStats()->getArmour();
            if ($av < $lowestArmour) {
                $lowestArmour = $av;
                $bestTarget = $target;
            }
        }

        return [
            'action' => ActionType::FOUL,
            'params' => ['playerId' => $playerId, 'targetId' => $bestTarget->getId()],
            'score' => 80,
        ];
    }

    /**
     * Ball & Chain is the only action B&C players can take — always use it.
     *
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}
     */
    private function scoreBallAndChain(int $playerId): array
    {
        // ⛔ OPRAVA 11.09.2026: `'params' => []` NEOBSAHOVALO `playerId`.
        //   `BallAndChainHandler:36` dela `(int) $params['playerId']` =>
        //   chybejici klic => `(int) null` = 0 => `getPlayer(0)` = null =>
        //   `throw new InvalidArgumentException('Player not found')`.
        //   Nebyl to okrajovy pripad: hrac s Ball & Chain se timhle NEMOHL
        //   pohnout NIKDY -- a je to jeho JEDINA povolena akce
        //   (`rules_engine.cpp` i `RulesEngine` nabizeji B&C hraci jen ji).
        //   V zive hre to `AITurnService` nechytal.
        return [
            'action' => ActionType::BALL_AND_CHAIN,
            'params' => ['playerId' => $playerId],
            'score' => 200,
        ];
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scoreHypnoticGaze(
        GameState $state,
        RulesEngine $rules,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return null;
        }

        $targets = $rules->getHypnoticGazeTargets($state, $player);
        if ($targets === []) {
            return null;
        }

        $ball = $state->getBall();
        $bestScore = -1;
        $bestTargetId = $targets[0]->getId();

        foreach ($targets as $target) {
            $score = 120;

            // High priority: gaze the ball carrier
            if ($ball->isHeld() && $ball->getCarrierId() === $target->getId()) {
                $score += 150;
            }

            // Bonus for gazing strong players
            if ($target->getStats()->getStrength() >= 4) {
                $score += 30;
            }

            if ($score > $bestScore) {
                $bestScore = $score;
                $bestTargetId = $target->getId();
            }
        }

        // Penalty for gazer being in many tackle zones (reduces success chance)
        $gazerPos = $player->getPosition();
        if ($gazerPos !== null) {
            $enemies = $state->getPlayersOnPitch($side->opponent());
            $tzCount = 0;
            foreach ($enemies as $enemy) {
                $enemyPos = $enemy->getPosition();
                if ($enemyPos !== null && $gazerPos->distanceTo($enemyPos) === 1 && $enemy->getState()->canAct()) {
                    $tzCount++;
                }
            }
            // Each extra TZ beyond the target itself reduces score
            $bestScore -= max(0, $tzCount - 1) * 20;
        }

        return [
            'action' => ActionType::HYPNOTIC_GAZE,
            'params' => ['playerId' => $playerId, 'targetId' => $bestTargetId],
            'score' => max(1, $bestScore),
        ];
    }

    /**
     * P270: hod nosiče s Right Stuff vpřed (CoachHeuristics::hodSpoluhraceProAi). Cena jako pohyb nosiče k endzóně
     *   (150 − 5 × zbývající sloupce, stupnice scorePass) minus riziko: hod −1, vždy 3 rozptyly, přistání na AG.
     *
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scoreThrowTeamMate(GameState $state, RulesEngine $rules, int $playerId): ?array
    {
        $hazec = $state->getPlayer($playerId);
        if ($hazec === null) {
            return null;
        }
        $hod = CoachHeuristics::hodSpoluhraceProAi($rules, $state, $hazec);
        if ($hod === null) {
            return null;
        }
        $score = 150 - CoachHeuristics::doKoncoveZony($hazec->getTeamSide(), $hod['targetX']) * 5 - 60;
        return $score > 0
            ? ['action' => ActionType::THROW_TEAM_MATE, 'params' => ['playerId' => $playerId] + $hod, 'score' => $score]
            : null;
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scoreBombThrow(GameState $state, int $playerId): ?array
    {
        $player = $state->getPlayer($playerId);
        if ($player === null || $player->hasSkill(SkillName::Bombardier) === false) {
            return null;
        }
        // Review 9.11. (M4): cíl ze sdíleného BombTarget::vyber (pravítko, Hail Mary až potom, cena ≥ 1, náš mimo
        //   výbuch, chytající v cíli jen × šance, že nechytí) — parita s C++ makrem BOMB. Dřív vlastní počty v 3×3.
        $cil = BombTarget::vyber($state, $player, false);
        if ($cil === null) {
            return null;
        }
        $score = 80 + $cil['cena'] * 40 - ($cil['hailMary'] ? 60 : 0);
        if ($score <= 0) {
            return null;
        }
        return [
            'action' => ActionType::BOMB_THROW,
            'params' => ['playerId' => $playerId, 'targetX' => $cil['pos']->getX(), 'targetY' => $cil['pos']->getY()],
            'score' => $score,
        ];
    }

    /**
     * @return array{action: ActionType, params: array<string, mixed>, score: int|float}|null
     */
    private function scoreMultipleBlock(
        GameState $state,
        int $playerId,
        TeamSide $side,
    ): ?array {
        $player = $state->getPlayer($playerId);
        if ($player === null || $player->getPosition() === null) {
            return null;
        }

        $ball = $state->getBall();

        // Collect adjacent standing enemies with their individual scores
        $adjacentTargets = [];
        foreach (self::adjacentActiveEnemies($state, $player, $side) as $enemy) {

            // Each defender gets +2 ST in Multiple Block
            $dice = CoachHeuristics::kostkyBloku($this->strCalc, $state, $player, $enemy, 2)['signed'];
            $score = match (true) {
                $dice >= 2 => 120,
                $dice === 1 => 60,
                default => 20,
            };

            if ($ball->isHeld() && $ball->getCarrierId() === $enemy->getId()) {
                $score += 100;
            }

            $adjacentTargets[] = ['enemy' => $enemy, 'score' => $score];
        }

        if (count($adjacentTargets) < 2) {
            return null;
        }

        // Sort by score descending, pick best 2
        usort($adjacentTargets, fn($a, $b) => $b['score'] <=> $a['score']);
        $target1 = $adjacentTargets[0];
        $target2 = $adjacentTargets[1];
        $combinedScore = $target1['score'] + $target2['score'];

        return [
            'action' => ActionType::MULTIPLE_BLOCK,
            'params' => [
                'playerId' => $playerId,
                'targetId' => $target1['enemy']->getId(),
                'targetId2' => $target2['enemy']->getId(),
            ],
            'score' => $combinedScore,
        ];
    }

    /**
     * Soupeři vedle hráče, kteří můžou jednat (cíle bloku). R37: dřív stejná smyčka u bloku i vícenásobného bloku.
     *
     * @return list<MatchPlayerDTO>
     */
    private static function adjacentActiveEnemies(GameState $state, MatchPlayerDTO $player, TeamSide $side): array
    {
        $pos = $player->getPosition();
        $out = [];
        foreach ($state->getPlayersOnPitch($side->opponent()) as $enemy) {
            $enemyPos = $enemy->getPosition();
            if ($pos !== null && $enemyPos !== null && $pos->distanceTo($enemyPos) === 1 && $enemy->getState()->canAct() === true) {
                $out[] = $enemy;
            }
        }

        return $out;
    }
}
