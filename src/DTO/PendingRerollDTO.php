<?php

declare(strict_types=1);

namespace App\DTO;

use App\Enum\RollType;
use App\ValueObject\Raw;

/**
 * Otázka kouči-člověku na přehoz nepovedeného hodu (druhy a jejich kategorie: `RollType`).
 *
 * P294 krok 5f (17.11.2026): jediný způsob je přehrání akce (`replay`: akce, zapsané hody, odpovědi + nová; jako
 * Diving Catch) — dialog uprostřed akce s ručním pokračováním (`resumeAction`, `gfiRemaining`, `RerollHandler`) smazán.
 */
final class PendingRerollDTO
{
    public function __construct(
        private readonly RollType $rollType,
        private readonly int $playerId,
        private readonly int $target,
        private readonly int $roll,
        private readonly bool $proAvailable,
        private readonly bool $teamRerollAvailable,
        private readonly int $targetX,
        private readonly int $targetY,
        private readonly ReplayContext $replay,
        // ⭐ 18.09.2026: hod Pro padl 1-3 => puvodni vysledek plati a tymovy
        //   prehoz smi prehodit uz jen HOD PRO (`rules_bb2016.txt` r. 8385-8387).
        private readonly bool $proFailed = false,
    ) {}

    public function getRollType(): RollType
    {
        return $this->rollType;
    }
    public function getPlayerId(): int
    {
        return $this->playerId;
    }
    public function getTarget(): int
    {
        return $this->target;
    }
    public function getRoll(): int
    {
        return $this->roll;
    }
    public function isProAvailable(): bool
    {
        return $this->proAvailable;
    }
    public function isTeamRerollAvailable(): bool
    {
        return $this->teamRerollAvailable;
    }
    public function getTargetX(): int
    {
        return $this->targetX;
    }
    public function getTargetY(): int
    {
        return $this->targetY;
    }
    public function isProFailed(): bool
    {
        return $this->proFailed;
    }

    /** P294 krok 4: přehrání akce (akce, hody, odpovědi) */
    public function getReplay(): ReplayContext
    {
        return $this->replay;
    }

    /**
     * Volba kouče se musí krýt s nabídkou (oprava 18.09.2026: dřív šlo 'pro' i bez skillu a 'team_reroll' i bez
     * nabídnutého přehozu; `rules_bb2016.txt` ř. 8381, 8385-8386, 926).
     */
    public function assertChoice(string $choice): void
    {
        if ($choice === 'pro' && $this->proAvailable === false) {
            throw new \InvalidArgumentException('Pro not available');
        }
        if ($choice === 'team_reroll' && $this->teamRerollAvailable === false) {
            throw new \InvalidArgumentException('Team reroll not available');
        }
        if (in_array($choice, ['pro', 'team_reroll', 'decline'], true) === false) {
            throw new \InvalidArgumentException("Invalid reroll choice: {$choice}");
        }
    }

    /**
     * @param bool $sPrehranim false = pro klienta (P306 E1: přehrání potřebuje jen server)
     * @return array<string, mixed>
     */
    public function toArray(bool $sPrehranim = true): array
    {
        return [
            'rollType' => $this->rollType->value,
            'playerId' => $this->playerId,
            'target' => $this->target,
            'roll' => $this->roll,
            'proAvailable' => $this->proAvailable,
            'teamRerollAvailable' => $this->teamRerollAvailable,
            'targetX' => $this->targetX,
            'targetY' => $this->targetY,
            'proFailed' => $this->proFailed,
        ] + ($sPrehranim ? ['replay' => $this->replay->toArray()] : [
            // P306 A7: popisek, kategorie a následek odmítnutí z jednoho místa (`RollType`), web je jen vykreslí;
            //   do uloženého stavu nejdou (/simplify P306)
            'label' => $this->rollType->label(),
            'category' => $this->rollType->category()->value,
            'consequence' => $this->rollType->consequence(),
        ]);
    }

    /**
     * @param array<string, mixed> $data
     */
    public static function fromArray(array $data): self
    {
        return new self(
            rollType: RollType::from(Raw::string($data, 'rollType')),   // neznámý druh hodu spadne tady (P306 A7)
            playerId: Raw::int($data, 'playerId'),
            target: Raw::int($data, 'target'),
            roll: Raw::int($data, 'roll'),
            proAvailable: (bool) ($data['proAvailable'] ?? false),
            teamRerollAvailable: (bool) ($data['teamRerollAvailable'] ?? false),
            targetX: Raw::intOr($data, 'targetX', 0),
            targetY: Raw::intOr($data, 'targetY', 0),
            replay: ReplayContext::fromArray(Raw::map($data, 'replay')),
            proFailed: (bool) ($data['proFailed'] ?? false),
        );
    }
}
