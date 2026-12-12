<?php

declare(strict_types=1);

namespace App\DTO;

use App\ValueObject\Raw;

/**
 * P292 (10.11.2026): odpovědi kouče-člověka z dřívějších přerušení TÉŽE akce, všech druhů otázek najednou. Akce se
 * po každé odpovědi přehraje od začátku se zapsanými hody (`ReplayDiceRoller`) a otázky dostanou odpovědi v pořadí.
 * Dřív si každá otázka nesla jen své odpovědi ⇒ akce se dvěma druhy otázek (přehoz přihrávky, pak Diving Catch)
 * by po druhé odpovědi znovu položila první otázku (review 10.11., P293 bod 4).
 *
 * P312: `withX` přes jediné `pridat` (dřív každá metoda vypisovala všechna pole — s každým novým druhem otázky
 * se měnilo osm míst).
 */
final class ReplayAnswers
{
    /**
     * @param list<bool> $divingCatch Diving Catch ano / ne
     * @param list<array{x: int, y: int}> $bombTargets kam hodit chycenou bombu (P272)
     * @param list<array{bribe: bool, argue: bool}> $referee úplatek / protest u faulu (P291)
     * @param list<string> $rerolls přehoz hodu: 'pro' | 'team_reroll' | 'decline' (P292)
     * @param list<int> $blockDice index kostky bloku, kterou zvolil obránce-člověk v tahu AI (P308)
     * @param list<bool> $juggernaut Both Down brát jako Pushed ano / ne (P309)
     * @param list<bool> $pilingOn použít Piling On ano / ne (P310)
     * @param list<bool> $wrestle použít Wrestle ano / ne (P312)
     * @param list<array{x: int, y: int}|null> $sideStep pole Side Step, null = nepoužít (P312)
     * @param list<array{playerId: int, x: int, y: int}|null> $kickOffReturn kdo a kam Kick-Off Return, null = nepoužít
     */
    public function __construct(
        public readonly array $divingCatch = [],
        public readonly array $bombTargets = [],
        public readonly array $referee = [],
        public readonly array $rerolls = [],
        public readonly array $blockDice = [],
        public readonly array $juggernaut = [],
        public readonly array $pilingOn = [],
        public readonly array $wrestle = [],
        public readonly array $sideStep = [],
        public readonly array $kickOffReturn = [],
    ) {}

    public function withDivingCatch(bool $use): self
    {
        return $this->copy(divingCatch: [...$this->divingCatch, $use]);
    }

    /** @param array{x: int, y: int} $target */
    public function withBombTarget(array $target): self
    {
        return $this->copy(bombTargets: [...$this->bombTargets, $target]);
    }

    /** @param array{bribe: bool, argue: bool} $choice */
    public function withReferee(array $choice): self
    {
        return $this->copy(referee: [...$this->referee, $choice]);
    }

    public function withReroll(string $choice): self
    {
        return $this->copy(rerolls: [...$this->rerolls, $choice]);
    }

    public function withBlockDie(int $faceIndex): self
    {
        return $this->copy(blockDice: [...$this->blockDice, $faceIndex]);
    }

    public function withJuggernaut(bool $push): self
    {
        return $this->copy(juggernaut: [...$this->juggernaut, $push]);
    }

    public function withPilingOn(bool $use): self
    {
        return $this->copy(pilingOn: [...$this->pilingOn, $use]);
    }

    public function withWrestle(bool $use): self
    {
        return $this->copy(wrestle: [...$this->wrestle, $use]);
    }

    /** @param array{x: int, y: int}|null $square */
    public function withSideStep(?array $square): self
    {
        return $this->copy(sideStep: [...$this->sideStep, $square]);
    }

    /** @param array{playerId: int, x: int, y: int}|null $volba */
    public function withKickOffReturn(?array $volba): self
    {
        return $this->copy(kickOffReturn: [...$this->kickOffReturn, $volba]);
    }

    /**
     * P312: odpovědi `$a` před odpověďmi této sady (každý druh zvlášť) — pokračování akce přerušené otázkou
     * Stand Firm / Grab (`Coach::predradit`).
     */
    public function predradit(self $a): self
    {
        return new self(
            [...$a->divingCatch, ...$this->divingCatch],
            [...$a->bombTargets, ...$this->bombTargets],
            [...$a->referee, ...$this->referee],
            [...$a->rerolls, ...$this->rerolls],
            [...$a->blockDice, ...$this->blockDice],
            [...$a->juggernaut, ...$this->juggernaut],
            [...$a->pilingOn, ...$this->pilingOn],
            [...$a->wrestle, ...$this->wrestle],
            [...$a->sideStep, ...$this->sideStep],
            [...$a->kickOffReturn, ...$this->kickOffReturn],
        );
    }

    /** @return array<string, list<mixed>> */
    public function toArray(): array
    {
        return [
            'divingCatch' => $this->divingCatch,
            'bombTargets' => $this->bombTargets,
            'referee' => $this->referee,
            'rerolls' => $this->rerolls,
            'blockDice' => $this->blockDice,
            'juggernaut' => $this->juggernaut,
            'pilingOn' => $this->pilingOn,
            'wrestle' => $this->wrestle,
            'sideStep' => $this->sideStep,
            'kickOffReturn' => $this->kickOffReturn,
        ];
    }

    /** @param array<string, mixed> $data */
    public static function fromArray(array $data): self
    {
        $pole = static fn(mixed $p): array => ['x' => Raw::int((array) $p, 'x'), 'y' => Raw::int((array) $p, 'y')];

        return new self(
            array_values(array_map('boolval', (array) ($data['divingCatch'] ?? []))),
            array_values(array_map($pole, (array) ($data['bombTargets'] ?? []))),
            array_values(array_map(
                static fn(mixed $a): array => ['bribe' => (bool) ((array) $a)['bribe'], 'argue' => (bool) ((array) $a)['argue']],
                (array) ($data['referee'] ?? []),
            )),
            Raw::strings($data['rerolls'] ?? [], 'rerolls'),
            Raw::ints($data['blockDice'] ?? [], 'blockDice'),
            array_values(array_map('boolval', (array) ($data['juggernaut'] ?? []))),
            array_values(array_map('boolval', (array) ($data['pilingOn'] ?? []))),
            array_values(array_map('boolval', (array) ($data['wrestle'] ?? []))),
            array_values(array_map(static fn(mixed $p): ?array => $p === null ? null : $pole($p), (array) ($data['sideStep'] ?? []))),
            array_values(array_map(
                static fn(mixed $o): ?array => $o === null ? null : ['playerId' => Raw::int((array) $o, 'playerId')] + $pole($o),
                (array) ($data['kickOffReturn'] ?? []),
            )),
        );
    }

    /**
     * @param list<bool>|null $divingCatch
     * @param list<array{x: int, y: int}>|null $bombTargets
     * @param list<array{bribe: bool, argue: bool}>|null $referee
     * @param list<string>|null $rerolls
     * @param list<int>|null $blockDice
     * @param list<bool>|null $juggernaut
     * @param list<bool>|null $pilingOn
     * @param list<bool>|null $wrestle
     * @param list<array{x: int, y: int}|null>|null $sideStep
     * @param list<array{playerId: int, x: int, y: int}|null>|null $kickOffReturn
     */
    private function copy(
        ?array $divingCatch = null,
        ?array $bombTargets = null,
        ?array $referee = null,
        ?array $rerolls = null,
        ?array $blockDice = null,
        ?array $juggernaut = null,
        ?array $pilingOn = null,
        ?array $wrestle = null,
        ?array $sideStep = null,
        ?array $kickOffReturn = null,
    ): self {
        return new self(
            $divingCatch ?? $this->divingCatch,
            $bombTargets ?? $this->bombTargets,
            $referee ?? $this->referee,
            $rerolls ?? $this->rerolls,
            $blockDice ?? $this->blockDice,
            $juggernaut ?? $this->juggernaut,
            $pilingOn ?? $this->pilingOn,
            $wrestle ?? $this->wrestle,
            $sideStep ?? $this->sideStep,
            $kickOffReturn ?? $this->kickOffReturn,
        );
    }
}
