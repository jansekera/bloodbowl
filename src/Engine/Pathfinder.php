<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\MovePath;
use App\DTO\MoveStep;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\ValueObject\Position;

final class Pathfinder
{
    private const int GFI_SQUARES = 2;
    /** Hod na vstání pod 3 pole pohybu (`rules_bb2016.txt` ř. 690-692). */
    public const int CIL_VSTANI = 4;
    private const int SPRINT_GFI_SQUARES = 3;

    private readonly TacklezoneCalculator $tzCalc;

    public function __construct(?TacklezoneCalculator $tzCalc = null)
    {
        $this->tzCalc = $tzCalc ?? new TacklezoneCalculator();
    }

    /**
     * Pohyb, který hráči zbude po vstání na začátku akce (bez GFI) -- JEDINÉ místo pro MOVE i dosah Blitzu.
     * `rules_bb2016.txt` ř. 670-672: vstání stojí 3 pole; ř. 690-695: pod 3 pole hod 4+ a pak „may not move
     * further squares unless he Goes For It“ ⇒ 0; Jump Up ř. 8197-8199 zdarma. Hod samotný je
     * `MoveHandler::resolveStandUp`. OPRAVENO 19.11.2026 (P86) -- pod 3 MA se dřív nevracela žádná cesta,
     * takže ležící pod 3 MA nesměl po vstání GFI. Vzor: C++ `movementAfterStandUp` (helpers.cpp).
     */
    public static function pohybPoVstani(MatchPlayerDTO $player): int
    {
        $ma = $player->getMovementRemaining();
        if ($player->getState() !== PlayerState::PRONE || $player->hasSkill(SkillName::JumpUp)) {
            return $ma;
        }

        return $ma >= 3 ? $ma - 3 : 0;
    }

    /**
     * Kolik GFI hráč smí za akci: 2 (ř. 1695-1697), se Sprintem 3 (ř. 8487-8490), zakořeněný 0 (ř. 8577-8578). JEDINÉ
     * místo -- pathfinder, dosah blitzu (`BlitzHandler::poleDopadu`) i rána v blitzu (`BlockHandler::gfiPodlaha`).
     * Vzor: C++ `maxGfiSquares` (helpers.cpp). P86 review 19.11.2026: dřív tři kopie, v `poleDopadu` bez zakořenění.
     */
    public static function maxGfi(MatchPlayerDTO $player): int
    {
        if ($player->isRooted() === true) {
            return 0;
        }

        return $player->hasSkill(SkillName::Sprint) ? self::SPRINT_GFI_SQUARES : self::GFI_SQUARES;
    }

    /**
     * Šance, že hráč na začátku akce vstane (bez přehozu): 1, pokud nestojí na hodu; pod 3 pole hod 4+ (ř. 690-692).
     * Týž rozpočet jako `pohybPoVstani`. P86 (19.11.2026): nabídka pohybu dřív ukazovala vstání s jistotou.
     */
    public static function sanceVstani(MatchPlayerDTO $player, ?GameState $state = null): float
    {
        $naHod = $player->getState() === PlayerState::PRONE && $player->hasSkill(SkillName::JumpUp) === false
            && $player->getMovementRemaining() < 3;

        return $naHod ? (7 - self::cilVstani($player, $state)) / 6.0 : 1.0;
    }

    /**
     * Cíl hodu na vstání (ř. 690-692: 4+). P321 — Timmm-ber! (ř. 8625-8636): každý spoluhráč, který s ním sousedí,
     * stojí a není v soupeřově tackle zóně, přidá +1; „a 1 is always a failure“ ⇒ cíl nejníž 2. Bez stavu hry
     * (odhad bez znalosti okolí) se pomocníci nepočítají.
     */
    public static function cilVstani(MatchPlayerDTO $player, ?GameState $state = null): int
    {
        if ($state === null || $player->hasSkill(SkillName::Timmmber) === false) {
            return self::CIL_VSTANI;
        }

        return max(2, self::CIL_VSTANI - self::pomocniciVstani($state, $player));
    }

    /** P321 Timmm-ber!: sousední stojící spoluhráči mimo soupeřovy tackle zóny (pomoc není akce, ř. 8634-8636). */
    public static function pomocniciVstani(GameState $state, MatchPlayerDTO $player): int
    {
        $pos = $player->getPosition();
        if ($pos === null) {
            return 0;
        }
        $tz = new TacklezoneCalculator();
        $pocet = 0;
        foreach ($state->getPlayersOnPitch($player->getTeamSide()) as $mate) {
            $matePos = $mate->getPosition();
            if ($mate->getId() === $player->getId() || $matePos === null || $matePos->distanceTo($pos) !== 1) {
                continue;
            }
            if ($mate->getState() !== PlayerState::STANDING) {
                continue;
            }
            if ($tz->countTacklezones($state, $matePos, $mate->getTeamSide()) > 0) {
                continue;
            }
            $pocet++;
        }

        return $pocet;
    }

    /**
     * Find all valid move destinations for a player.
     *
     * @return array<string, MovePath> keyed by "x,y"
     */
    public function findValidMoves(GameState $state, MatchPlayerDTO $player): array
    {
        $pos = $player->getPosition();
        if ($pos === null || $player->canMove() === false) {
            return [];
        }
        // ⛔ P83 (30.09.2026), port C++ 6e2f084c. `rules_bb2016.txt` r. 8575-8580:
        //   zakoreneny ma MA 0 a „may not Go For It ... or use any skill that
        //   would allow him to move out of his current square" (ani Leap).
        //   Vstani na miste resi `MoveHandler::resolveStandUp`, ne pathfinder.
        if ($player->isRooted() === true) {
            return [];
        }

        $ma = self::pohybPoVstani($player);

        $gfiSquares = self::maxGfi($player);
        $maxRange = $ma + $gfiSquares;
        $isInTz = $this->tzCalc->isInTacklezone($state, $player);

        // P277: Leap jen jednou za kolo (ř. 8277) — i přes víc akcí pohybu v kole (tah přerušený přehozem)
        $hasLeap = $player->hasSkill(SkillName::Leap) && $player->isLeapUsedThisTurn() === false;
        // OPRAVENO 10.11.2026 (P277, audit goblinů) — přičítaly se zóny u cíle. Ř. 8270-8271: „No modifiers apply to
        //   this D6 roll unless he has Very Long Legs“ (VLL −1). C++ helpers.cpp calculateLeapTarget. Pro hráče stálé.
        $leapTarget = $hasLeap ? self::cilSkoku($player) : 0;

        // BFS
        /** @var array<string, array{cost: int, dodges: int, gfis: int, steps: list<MoveStep>, prev: ?string, hasLeaped: bool}> */
        $visited = [];
        $startKey = $pos->getX() . ',' . $pos->getY();
        $visited[$startKey] = [
            'cost' => 0,
            'dodges' => 0,
            'gfis' => 0,
            'steps' => [],
            'prev' => null,
            'hasLeaped' => false,
        ];

        /** @var list<array{pos: Position, key: string}> */
        $queue = [['pos' => $pos, 'key' => $startKey]];
        $results = [];

        while ($queue !== []) {
            $current = array_shift($queue);
            $currentPos = $current['pos'];
            $currentKey = $current['key'];
            $currentData = $visited[$currentKey];
            $currentCost = $currentData['cost'];

            // Normal adjacent moves
            foreach ($currentPos->getAdjacentPositions() as $neighbor) {
                $neighborKey = $neighbor->getX() . ',' . $neighbor->getY();

                // Can't move to occupied square
                if ($state->getPlayerAtPosition($neighbor) !== null) {
                    continue;
                }

                $newCost = $currentCost + 1;
                if ($newCost > $maxRange) {
                    continue;
                }

                // Dodge required when leaving a tackle zone
                $leavingTz = $this->tzCalc->countTacklezones(
                    $state,
                    $currentPos,
                    $player->getTeamSide(),
                ) > 0;

                // Don't count leaving from start position unless player is actually in TZ
                if ($currentKey === $startKey) {
                    $leavingTz = $isInTz;
                }

                $requiresDodge = $leavingTz;
                $dodgeTarget = $requiresDodge
                    ? $this->tzCalc->calculateDodgeTarget($state, $player, $neighbor, $currentPos)
                    : 0;

                $isGfi = $newCost > $ma;
                $newDodges = $currentData['dodges'] + ($requiresDodge ? 1 : 0);
                $newGfis = $currentData['gfis'] + ($isGfi ? 1 : 0);

                $step = new MoveStep(
                    position: $neighbor,
                    movementCost: $newCost,
                    requiresDodge: $requiresDodge,
                    dodgeTarget: $dodgeTarget,
                    isGfi: $isGfi,
                );

                $newSteps = $currentData['steps'];
                $newSteps[] = $step;

                // Only keep the best path (fewest dodges, then fewest GFIs, then lowest cost)
                if (isset($visited[$neighborKey]) === true) {
                    $existing = $visited[$neighborKey];
                    if ($this->isBetterPath($newDodges, $newGfis, $newCost, $existing) === true) {
                        // Replace with better path
                        $visited[$neighborKey] = [
                            'cost' => $newCost,
                            'dodges' => $newDodges,
                            'gfis' => $newGfis,
                            'steps' => $newSteps,
                            'prev' => $currentKey,
                            'hasLeaped' => $currentData['hasLeaped'],
                        ];
                        // Re-enqueue for exploration from this node
                        $queue[] = ['pos' => $neighbor, 'key' => $neighborKey];
                    }
                    continue;
                }

                $visited[$neighborKey] = [
                    'cost' => $newCost,
                    'dodges' => $newDodges,
                    'gfis' => $newGfis,
                    'steps' => $newSteps,
                    'prev' => $currentKey,
                    'hasLeaped' => $currentData['hasLeaped'],
                ];

                $queue[] = ['pos' => $neighbor, 'key' => $neighborKey];
            }

            // Leap: skok na kterékoli prázdné pole do 2 polí (ř. 8268-8269), jednou za kolo
            // Cena skoku nezávisí na cíli ⇒ počítá se jednou za uzel (a přes rozpočet se cíle vůbec neprochází)
            $leapCost = $currentCost + 2;
            if ($hasLeap && $currentData['hasLeaped'] === false && $leapCost <= $maxRange) {
                $newCost = $leapCost;
                $isGfi = $newCost > $ma;
                $newDodges = $currentData['dodges'] + 1; // count leap as a "dodge" for path scoring
                // P277: skok za 2 pole může stát 2 GFI (ř. 1701 „each extra square“)
                $newGfis = $currentData['gfis'] + max(0, $newCost - max($ma, $currentCost));
                foreach ($this->getLeapDestinations($currentPos) as $leapDest) {
                    if ($leapDest->isOnPitch() === false || $state->getPlayerAtPosition($leapDest) !== null) {
                        continue;
                    }
                    $leapDestKey = $leapDest->getX() . ',' . $leapDest->getY();

                    $step = new MoveStep(
                        position: $leapDest,
                        movementCost: $newCost,
                        requiresDodge: false,
                        dodgeTarget: $leapTarget,
                        isGfi: $isGfi,
                        isLeap: true,
                    );

                    $newSteps = $currentData['steps'];
                    $newSteps[] = $step;

                    if (isset($visited[$leapDestKey]) === true) {
                        $existing = $visited[$leapDestKey];
                        if ($this->isBetterPath($newDodges, $newGfis, $newCost, $existing) === true) {
                            $visited[$leapDestKey] = [
                                'cost' => $newCost,
                                'dodges' => $newDodges,
                                'gfis' => $newGfis,
                                'steps' => $newSteps,
                                'prev' => $currentKey,
                                'hasLeaped' => true,
                            ];
                            $queue[] = ['pos' => $leapDest, 'key' => $leapDestKey];
                        }
                        continue;
                    }

                    $visited[$leapDestKey] = [
                        'cost' => $newCost,
                        'dodges' => $newDodges,
                        'gfis' => $newGfis,
                        'steps' => $newSteps,
                        'prev' => $currentKey,
                        'hasLeaped' => true,
                    ];

                    $queue[] = ['pos' => $leapDest, 'key' => $leapDestKey];
                }
            }
        }

        // Build result paths (skip start position)
        foreach ($visited as $key => $data) {
            if ($key === $startKey) {
                continue;
            }

            $parts = explode(',', $key);
            $destination = new Position((int) $parts[0], (int) $parts[1]);

            $results[$key] = new MovePath(
                destination: $destination,
                steps: $data['steps'],
                totalCost: $data['cost'],
                dodgeCount: $data['dodges'],
                gfiCount: $data['gfis'],
            );
        }

        return $results;
    }

    /**
     * Find specific path to a destination.
     */
    public function findPathTo(GameState $state, MatchPlayerDTO $player, Position $destination): ?MovePath
    {
        $key = $destination->getX() . ',' . $destination->getY();
        $moves = $this->findValidMoves($state, $player);
        return $moves[$key] ?? null;
    }

    /** Hod na skok: 7 − AG bez modifikátorů, Very Long Legs −1 (ř. 8270-8271, VLL). Parita s C++ calculateLeapTarget. */
    public static function cilSkoku(MatchPlayerDTO $player): int
    {
        $cil = 7 - $player->getStats()->getAgility() - ($player->hasSkill(SkillName::VeryLongLegs) ? 1 : 0);
        return max(2, min(6, $cil));
    }

    /**
     * Pole, kam jde skočit: kterékoli do 2 polí (ř. 8268-8269 „any empty square 1 to 2 squares“; volnost a hřiště
     * kontroluje volající). OPRAVENO 10.11.2026 (P277) — dřív jen 8 polí přesně 2 rovně / šikmo.
     *
     * @return list<Position>
     */
    private function getLeapDestinations(Position $pos): array
    {
        $destinations = [];
        for ($dx = -2; $dx <= 2; $dx++) {
            for ($dy = -2; $dy <= 2; $dy++) {
                if ($dx !== 0 || $dy !== 0) {
                    $destinations[] = new Position($pos->getX() + $dx, $pos->getY() + $dy);
                }
            }
        }
        return $destinations;
    }

    /**
     * @param array{cost: int, dodges: int, gfis: int, steps: list<MoveStep>, prev: ?string} $existing
     */
    private function isBetterPath(int $newDodges, int $newGfis, int $newCost, array $existing): bool
    {
        // Prefer fewer dodges
        if ($newDodges < $existing['dodges']) {
            return true;
        }
        if ($newDodges > $existing['dodges']) {
            return false;
        }

        // Then fewer GFIs
        if ($newGfis < $existing['gfis']) {
            return true;
        }
        if ($newGfis > $existing['gfis']) {
            return false;
        }

        // Then lower cost
        return $newCost < $existing['cost'];
    }
}
