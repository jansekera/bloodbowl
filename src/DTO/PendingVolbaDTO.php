<?php

declare(strict_types=1);

namespace App\DTO;

use App\ValueObject\Raw;

/**
 * Volba kouče-člověka z nabídky, nebo „nepoužít“ (12. 12. 2026 — jedna otázka pro víc dovedností místo kopie na každou):
 * - `kick_off_return` (uživatel 12. 12. „2 ano“ u P364; ř. 8249-8256 „may use“): možnost {playerId, x, y};
 * - `pass_block` (uživatel 12. 12. „2 ano“; ř. 8338-8360 „is allowed to move“): {playerId, x, y} pro jednoho hráče;
 * - `bnc_smer` (uživatel 12. 12. „1 ano“; ř. 7810-7812 „place the throw-in template … facing up or down the pitch or
 *   towards either sideline“): {playerId, dx, dy}, „nepoužít“ se nenabízí (natočit se musí);
 * - `touchback` (review 12. 12. M3, uživatel 14. 12. „1 ano“; ř. 280-282 „the receiving coach … must give the ball to any
 *   player“): {playerId}, „nepoužít“ se nenabízí;
 * - `diving_tackle` (review 12. 12. L8, uživatel 14. 12. „3 přidej dotaz taky“; ř. 8072-8085 „MAY use … after an opposing
 *   player attempts to dodge“): {playerId} skokana — jen v hodu, který skok obrátí;
 * - `bnc_gfi` (P366a, uživatel 14. 12. „2 a ano“; ř. 7817-7819 „You may then GFI using the same process if you wish“):
 *   {playerId} Ball & Chain po krocích MA, „ne“ = pohyb končí;
 * - `shadowing_kdo` / `shadowing` (14. 12., ř. 8455-8469 „may use“, „may move into the square vacated“): kdo ze
 *   stínujících zkusí (jen jeden), a po úspěšném hodu, zda vstoupí — {playerId};
 * - `dodge_blok` (14. 12., ř. 8090-8092 „the Dodge skill, IF USED, affects the results rolled on the Block dice“): obránce
 *   použije Dodge proti Defender Stumbles — {playerId};
 * - `break_tackle` (14. 12., ř. 7987-7991 „may use his Strength … once per turn“): PO hodu úhybu (15. 12.), jen když hod
 *   s Obratností neprojde a se Silou ano — {playerId};
 * - `kick_target` (15. 12., P376, ř. 261-264 „places the ball in any square in the opponent's half“): pole výkopu — {x, y}
 *   všech polí půlky přijímajících; odmítnout nejde (web: klik na zvýrazněné pole, ne nabídka v okně);
 * - `kick` (14. 12., ř. 8211-8213 „you may choose to halve the number of squares that the ball scatters“): po hodu
 *   rozptylu {playerId, pul 1/0, x, y dopadu}; odmítnout nejde (jedna z obou);
 * - `dump_off` (14. 12., ř. 8093-8095 „allows the player to make a Quick Pass“): komu nosič před blokem hodí — {playerId}
 *   spoluhráče v dosahu rychlé přihrávky, nebo nic.
 * `suggested` = volba AI (null = AI by nepoužila). Stav s otázkou je okamžik otázky; po odpovědi se akce přehraje.
 */
final class PendingVolbaDTO
{
    /**
     * @param list<array<string, int>> $options
     * @param array<string, int>|null $suggested
     */
    public function __construct(
        private readonly string $druh,
        private readonly array $options,
        private readonly ?array $suggested,
        private readonly bool $smiOdmitnout,
        private readonly ReplayContext $replay,
    ) {}

    public function getDruh(): string
    {
        return $this->druh;
    }

    /** @return list<array<string, int>> */
    public function getOptions(): array
    {
        return $this->options;
    }

    /** @return array<string, int>|null */
    public function getSuggested(): ?array
    {
        return $this->suggested;
    }

    public function smiOdmitnout(): bool
    {
        return $this->smiOdmitnout;
    }

    public function getReplay(): ReplayContext
    {
        return $this->replay;
    }

    /**
     * Odpověď z parametrů akce (klíče první možnosti), nebo null, když v nabídce není.
     *
     * @param array<string, mixed> $params
     * @return array<string, int>|null
     */
    public function volbaZParametru(array $params): ?array
    {
        $volba = [];
        foreach (array_keys($this->options[0] ?? []) as $klic) {
            if (is_int($params[$klic] ?? null) === false) {
                return null;
            }
            $volba[$klic] = $params[$klic];
        }

        return in_array($volba, $this->options, true) ? $volba : null;
    }

    /**
     * @param bool $sPrehranim false = pro klienta (P306 E1: přehrání potřebuje jen server)
     * @return array<string, mixed>
     */
    public function toArray(bool $sPrehranim = true): array
    {
        return [
            'druh' => $this->druh,
            'options' => $this->options,
            'suggested' => $this->suggested,
            'canDecline' => $this->smiOdmitnout,
        ] + ($sPrehranim ? ['replay' => $this->replay->toArray()] : []);
    }

    /**
     * Možnost z uložených dat (klíče → celá čísla) — i pro odpovědi v `ReplayAnswers`.
     *
     * @return array<string, int>
     */
    public static function volbaZPole(mixed $o): array
    {
        $pole = Raw::toMap($o, 'volba');
        $volba = [];
        foreach (array_keys($pole) as $klic) {
            $volba[$klic] = Raw::int($pole, $klic);
        }

        return $volba;
    }

    /** @param array<string, mixed> $data */
    public static function fromArray(array $data): self
    {
        return new self(
            Raw::string($data, 'druh'),
            array_values(array_map(self::volbaZPole(...), Raw::arr($data, 'options'))),
            isset($data['suggested']) ? self::volbaZPole($data['suggested']) : null,
            ($data['canDecline'] ?? true) === true,
            ReplayContext::fromArray(Raw::map($data, 'replay')),
        );
    }
}
