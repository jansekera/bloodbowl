<?php

declare(strict_types=1);

namespace App\DTO;

use App\ValueObject\Raw;

/**
 * Otázka kouči-člověku útočníka `playerId` vůči obránci `defenderId`, po odpovědi se akce přehraje z `replay`
 * (Juggernaut, Piling On). R37 (8.12.2026, duplicity): společné položky a jejich (de)serializace na jednom místě.
 */
abstract class PendingPlayerDefenderDTO
{
    public function __construct(
        private readonly int $playerId,
        private readonly int $defenderId,
        private readonly ReplayContext $replay,
    ) {}

    public function getPlayerId(): int
    {
        return $this->playerId;
    }

    public function getDefenderId(): int
    {
        return $this->defenderId;
    }

    public function getReplay(): ReplayContext
    {
        return $this->replay;
    }

    /**
     * @param bool $sPrehranim false = pro klienta (P306 E1: přehrání potřebuje jen server)
     * @param array<string, mixed> $extra položky odvozené otázky (mezi obránce a přehrání — pořadí klíčů jako dřív)
     * @return array<string, mixed>
     */
    protected function pairArray(bool $sPrehranim, array $extra = []): array
    {
        return ['playerId' => $this->playerId, 'defenderId' => $this->defenderId] + $extra
            + ($sPrehranim ? ['replay' => $this->replay->toArray()] : []);
    }

    /**
     * @param array<string, mixed> $data
     * @return array{int, int, ReplayContext}
     */
    protected static function pairFields(array $data): array
    {
        return [Raw::int($data, 'playerId'), Raw::int($data, 'defenderId'), ReplayContext::fromArray(Raw::map($data, 'replay'))];
    }
}
