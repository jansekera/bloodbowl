<?php

declare(strict_types=1);

namespace App\DTO;

use App\ValueObject\Raw;

/**
 * Kick-Off Return jako volba kouče-člověka přijímajících (uživatel 12. 12. 2026 „2 ano“; C++ P200 z 14. 10.).
 * `rules_bb2016.txt` ř. 8249-8256: hráč přijímajících mimo lajnu a mimo soupeřovy zóny „MAY use this skill … move up to
 * 3 squares … Only one player may use this skill each kick-off“. `options` = nabídka (hráč a pole, kam dojde),
 * `suggested` = volba AI (null = AI by nepoužila); odpověď „ne“ = nikdo se nepohne.
 *
 * Stav s touto otázkou je okamžik otázky (jen k zobrazení); po odpovědi se výkop přehraje z výchozího stavu.
 */
final class PendingKickOffReturnDTO
{
    /**
     * @param list<array{playerId: int, x: int, y: int}> $options
     * @param array{playerId: int, x: int, y: int}|null $suggested
     */
    public function __construct(
        private readonly array $options,
        private readonly ?array $suggested,
        private readonly ReplayContext $replay,
    ) {}

    /** @return list<array{playerId: int, x: int, y: int}> */
    public function getOptions(): array
    {
        return $this->options;
    }

    /** @return array{playerId: int, x: int, y: int}|null */
    public function getSuggested(): ?array
    {
        return $this->suggested;
    }

    public function getReplay(): ReplayContext
    {
        return $this->replay;
    }

    public function isOption(int $playerId, int $x, int $y): bool
    {
        return in_array(['playerId' => $playerId, 'x' => $x, 'y' => $y], $this->options, true);
    }

    /**
     * @param bool $sPrehranim false = pro klienta (P306 E1: přehrání potřebuje jen server)
     * @return array<string, mixed>
     */
    public function toArray(bool $sPrehranim = true): array
    {
        return [
            'options' => $this->options,
            'suggested' => $this->suggested,
        ] + ($sPrehranim ? ['replay' => $this->replay->toArray()] : []);
    }

    /** @param array<string, mixed> $data */
    public static function fromArray(array $data): self
    {
        $volba = static fn(mixed $o): array => [
            'playerId' => Raw::int((array) $o, 'playerId'),
            'x' => Raw::int((array) $o, 'x'),
            'y' => Raw::int((array) $o, 'y'),
        ];

        return new self(
            array_values(array_map($volba, (array) $data['options'])),
            isset($data['suggested']) ? $volba($data['suggested']) : null,
            ReplayContext::fromArray(Raw::map($data, 'replay')),
        );
    }
}
