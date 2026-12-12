<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\DTO\PendingVolbaDTO;
use App\DTO\ReplayContext;

/** Volba kouče z nabídky (Kick-Off Return, Pass Block, natočení Ball & Chain — viz PendingVolbaDTO). */
final class VolbaQuestion extends CoachQuestion
{
    /**
     * @param list<array<string, int>> $options
     * @param array<string, int>|null $suggested
     */
    public function __construct(
        public readonly string $druh,
        public readonly array $options,
        public readonly ?array $suggested,
        public readonly bool $smiOdmitnout,
    ) {
        parent::__construct("Coach choice ({$druh}) pending");
    }

    public function pending(GameState $state, ReplayContext $replay): GameState
    {
        return $state->withPendingVolba(new PendingVolbaDTO($this->druh, $this->options, $this->suggested, $this->smiOdmitnout, $replay));
    }
}
