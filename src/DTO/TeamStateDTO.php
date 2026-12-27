<?php

declare(strict_types=1);

namespace App\DTO;

use App\Enum\TeamSide;
use App\ValueObject\Raw;

final class TeamStateDTO
{
    public function __construct(
        private readonly int $teamId,
        private readonly string $name,
        private readonly string $raceName,
        private readonly TeamSide $side,
        private int $score,
        private int $rerolls,
        private bool $rerollUsedThisTurn,
        private int $turnNumber,
        private bool $blitzUsedThisTurn,
        private bool $passUsedThisTurn,
        private bool $handOffUsedThisTurn,
        private bool $foulUsedThisTurn,
        private bool $hasApothecary = true,
        private bool $apothecaryUsed = false,
        // ⭐ 16.09.2026: vychozi pocet prehozu -- o polocase se na nej vraci
        //   (`rules_bb2016.txt` r. 941-943). `null` = doplni se z `rerolls`.
        private ?int $rerollsStart = null,
        // P287 (10.11.2026): úplatky (ř. 2871-2879, Get the Ref ř. 1270-1282) a vyhozený hlavní trenér
        //   (Argue the call na 1, ř. 1091-1102). Parita s C++ team_state.h.
        private int $bribes = 0,
        private bool $headCoachEjected = false,
        // Halfling Master Chef (`rules_bb2016.txt` ř. 2883-2891): 3D6 na začátku každého poločasu
        //   (`GameFlowResolver::zacatekPolocasu`). Parita C++ `TeamRoster.masterChef`; zapnutý u Human B a Halfling B (P423).
        private bool $masterChef = false,
        // Leader (`rules_bb2016.txt` ř. 8259-8268, 25. 12. 2026): Leader přehoz (0/1) MIMO `rerolls` — použít ho smí tým
        //   jen s hráčem s Leader na hřišti (`GameState::canUseTeamReroll`), spotřebuje se první. Parita s C++
        //   `TeamState::leaderRerolls`.
        private int $leaderRerolls = 0,
    ) {
        $this->rerollsStart ??= $this->rerolls;
    }

    public static function create(
        int $teamId,
        string $name,
        string $raceName,
        TeamSide $side,
        int $rerolls,
        bool $hasApothecary = true,
        int $bribes = 0,
        bool $masterChef = false,
    ): self {
        return new self(
            teamId: $teamId,
            name: $name,
            raceName: $raceName,
            side: $side,
            score: 0,
            rerolls: $rerolls,
            rerollUsedThisTurn: false,
            // P353 (10. 12. 2026): počet kol, která tým v poločase ZAČAL (ukazatel kol, ř. 406-409) — na začátku 0;
            //   přijímající dostane +1 při výkopu, každý další tah na začátku kola (`resetForNewTurn`). Dřív 1 ⇒ kopající
            //   tým odehrál v poločase jen 7 kol (ř. 1034: „both coaches have had eight turns each“). Jako C++.
            turnNumber: 0,
            blitzUsedThisTurn: false,
            passUsedThisTurn: false,
            handOffUsedThisTurn: false,
            foulUsedThisTurn: false,
            hasApothecary: $hasApothecary,
            apothecaryUsed: false,
            rerollsStart: $rerolls,
            bribes: $bribes,
            masterChef: $masterChef,
        );
    }

    public function getBribes(): int
    {
        return $this->bribes;
    }

    public function withBribes(int $bribes): self
    {
        $clone = clone $this;
        $clone->bribes = $bribes;

        return $clone;
    }

    public function hasMasterChef(): bool
    {
        return $this->masterChef;
    }

    public function isHeadCoachEjected(): bool
    {
        return $this->headCoachEjected;
    }

    public function withHeadCoachEjected(): self
    {
        $clone = clone $this;
        $clone->headCoachEjected = true;

        return $clone;
    }

    public function getTeamId(): int
    {
        return $this->teamId;
    }
    public function getName(): string
    {
        return $this->name;
    }
    public function getRaceName(): string
    {
        return $this->raceName;
    }
    public function getSide(): TeamSide
    {
        return $this->side;
    }
    public function getScore(): int
    {
        return $this->score;
    }
    public function getRerolls(): int
    {
        return $this->rerolls;
    }
    /** Vychozi pocet tymovych prehozu -- na nej se vraci o polocase (r. 941-943). */
    public function getRerollsStart(): int
    {
        return $this->rerollsStart ?? $this->rerolls;
    }
    public function isRerollUsedThisTurn(): bool
    {
        return $this->rerollUsedThisTurn;
    }
    public function getTurnNumber(): int
    {
        return $this->turnNumber;
    }
    public function isBlitzUsedThisTurn(): bool
    {
        return $this->blitzUsedThisTurn;
    }
    public function isPassUsedThisTurn(): bool
    {
        return $this->passUsedThisTurn;
    }

    /**
     * ⛔ DOPLNENO 11.09.2026 (PHP21): hand-off NEMEL VLASTNI LIMIT VUBEC.
     *   BB2016 dava tymu jednu Hand-off Action za kolo, stejne jako jeden
     *   Blitz, Pass a Foul. Bez toho mohl mic putovat RETEZEM -- podavajici
     *   dostal `hasActed`, ale PRIJEMCE ne, takze smel podat dal, a tak
     *   porad dokola pres cele hriste.
     * ⚠️ C++ engine ma `handOffUsedThisTurn` od 17.08. (`f5998575`,
     *   polozka P7 ve fronte). PHP kopie ho nedostala.
     */
    public function isHandOffUsedThisTurn(): bool
    {
        return $this->handOffUsedThisTurn;
    }
    public function isFoulUsedThisTurn(): bool
    {
        return $this->foulUsedThisTurn;
    }
    public function hasApothecary(): bool
    {
        return $this->hasApothecary;
    }
    public function isApothecaryUsed(): bool
    {
        return $this->apothecaryUsed;
    }

    public function canUseApothecary(): bool
    {
        return $this->hasApothecary && $this->apothecaryUsed === false;
    }

    public function withApothecaryUsed(): self
    {
        $clone = clone $this;
        $clone->apothecaryUsed = true;
        return $clone;
    }

    public function getLeaderRerolls(): int
    {
        return $this->leaderRerolls;
    }

    public function withLeaderRerolls(int $leaderRerolls): self
    {
        $clone = clone $this;
        $clone->leaderRerolls = $leaderRerolls;
        return $clone;
    }

    public function withScore(int $score): self
    {
        $clone = clone $this;
        $clone->score = $score;
        return $clone;
    }

    public function withRerolls(int $rerolls): self
    {
        $clone = clone $this;
        $clone->rerolls = $rerolls;
        return $clone;
    }

    /**
     * Spotřebuje týmový přehoz: Leader přehoz, smí-li se použít (`$leaderPouzitelny`, Leader na hřišti), jinak běžný.
     * Volá jen `GameState::withTeamRerollConsumed` (tam se pozná Leader na hřišti).
     */
    public function withRerollUsed(bool $leaderPouzitelny): self
    {
        $clone = clone $this;
        $clone->rerollUsedThisTurn = true;
        if ($leaderPouzitelny === true && $clone->leaderRerolls > 0) {
            $clone->leaderRerolls--;
        } else {
            $clone->rerolls--;
        }
        return $clone;
    }

    public function withTurnNumber(int $turnNumber): self
    {
        $clone = clone $this;
        $clone->turnNumber = $turnNumber;
        return $clone;
    }

    public function withBlitzUsed(): self
    {
        $clone = clone $this;
        $clone->blitzUsedThisTurn = true;
        return $clone;
    }

    public function withPassUsed(): self
    {
        $clone = clone $this;
        $clone->passUsedThisTurn = true;
        return $clone;
    }

    public function withHandOffUsed(): self
    {
        $clone = clone $this;
        $clone->handOffUsedThisTurn = true;

        return $clone;
    }

    public function withFoulUsed(): self
    {
        $clone = clone $this;
        $clone->foulUsedThisTurn = true;
        return $clone;
    }

    public function resetForNewTurn(): self
    {
        $clone = $this->resetForBonusTurn();
        $clone->turnNumber++;
        return $clone;
    }

    /** Příznaky kola (přehoz, blitz, přihrávka …) bez posunu ukazatele — bonusové kolo Blitz! (ř. 1334-1341, P358). */
    public function resetForBonusTurn(): self
    {
        $clone = clone $this;
        $clone->rerollUsedThisTurn = false;
        $clone->blitzUsedThisTurn = false;
        $clone->passUsedThisTurn = false;
        $clone->handOffUsedThisTurn = false;
        $clone->foulUsedThisTurn = false;
        return $clone;
    }

    /**
     * @return array<string, mixed>
     */
    public function toArray(): array
    {
        return [
            'teamId' => $this->teamId,
            'name' => $this->name,
            'raceName' => $this->raceName,
            'side' => $this->side->value,
            'score' => $this->score,
            'rerolls' => $this->rerolls,
            'rerollsStart' => $this->getRerollsStart(),
            'rerollUsedThisTurn' => $this->rerollUsedThisTurn,
            'turnNumber' => $this->turnNumber,
            'blitzUsedThisTurn' => $this->blitzUsedThisTurn,
            'passUsedThisTurn' => $this->passUsedThisTurn,
            'handOffUsedThisTurn' => $this->handOffUsedThisTurn,
            'foulUsedThisTurn' => $this->foulUsedThisTurn,
            'hasApothecary' => $this->hasApothecary,
            'apothecaryUsed' => $this->apothecaryUsed,
            'bribes' => $this->bribes,
            'headCoachEjected' => $this->headCoachEjected,
            'masterChef' => $this->masterChef,
            'leaderRerolls' => $this->leaderRerolls,
        ];
    }

    /**
     * @param array<string, mixed> $data
     */
    public static function fromArray(array $data): self
    {
        return new self(
            teamId: Raw::int($data, 'teamId'),
            name: Raw::string($data, 'name'),
            raceName: Raw::string($data, 'raceName'),
            side: TeamSide::from(Raw::string($data, 'side')),
            score: Raw::int($data, 'score'),
            rerolls: Raw::int($data, 'rerolls'),
            rerollUsedThisTurn: (bool) $data['rerollUsedThisTurn'],
            turnNumber: Raw::int($data, 'turnNumber'),
            blitzUsedThisTurn: (bool) ($data['blitzUsedThisTurn'] ?? false),
            passUsedThisTurn: (bool) ($data['passUsedThisTurn'] ?? false),
            handOffUsedThisTurn: (bool) ($data['handOffUsedThisTurn'] ?? false),
            foulUsedThisTurn: (bool) ($data['foulUsedThisTurn'] ?? false),
            hasApothecary: (bool) ($data['hasApothecary'] ?? true),
            apothecaryUsed: (bool) ($data['apothecaryUsed'] ?? false),
            rerollsStart: Raw::nullableInt($data, 'rerollsStart'),
            bribes: Raw::intOr($data, 'bribes', 0),
            headCoachEjected: (bool) ($data['headCoachEjected'] ?? false),
            masterChef: (bool) ($data['masterChef'] ?? false),   // uložené hry bez klíče = bez kuchaře
            leaderRerolls: Raw::intOr($data, 'leaderRerolls', 0),   // uložené hry bez klíče = bez Leader přehozu
        );
    }
}
