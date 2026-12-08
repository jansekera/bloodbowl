<?php

declare(strict_types=1);

namespace App\DTO;

/**
 * P310 (uživatel 24.11.2026: „3 ano“): Piling On jako volba kouče-člověka útočníka. `rules_bb2016.txt` ř. 8361-8371:
 * "You can use a team re-roll to re-roll the Armour roll or Injury roll. Then the Piling On player is Placed Prone".
 * `armour` = brnění sraženého `defenderId` vydrželo (přehodit brnění), jinak padlo jen Stunned (přehodit zranění).
 *
 * Stav s touto otázkou je okamžik otázky (jen k zobrazení); po odpovědi se akce přehraje z výchozího stavu
 * (`replay`, jako PendingJuggernautDTO).
 */
final class PendingPilingOnDTO extends PendingPlayerDefenderDTO
{
    public function __construct(
        int $playerId,
        int $defenderId,
        private readonly bool $armour,
        ReplayContext $replay,
    ) {
        parent::__construct($playerId, $defenderId, $replay);
    }

    public function isArmour(): bool
    {
        return $this->armour;
    }

    /**
     * @param bool $sPrehranim false = pro klienta (P306 E1: přehrání potřebuje jen server)
     * @return array<string, mixed>
     */
    public function toArray(bool $sPrehranim = true): array
    {
        return $this->pairArray($sPrehranim, ['armour' => $this->armour]);
    }

    /** @param array<string, mixed> $data */
    public static function fromArray(array $data): self
    {
        [$playerId, $defenderId, $replay] = self::pairFields($data);

        return new self($playerId, $defenderId, (bool) $data['armour'], $replay);
    }
}
