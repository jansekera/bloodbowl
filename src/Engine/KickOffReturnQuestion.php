<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\DTO\PendingKickOffReturnDTO;
use App\DTO\ReplayContext;

/**
 * Kick-Off Return jako otázka kouči přijímajících (uživatel 12. 12. 2026 „2 ano“; C++ P200 z 14. 10.): kdo a kam (nebo
 * nepoužít). Chytá `ActionResolver::resolveSPrehranim`.
 */
final class KickOffReturnQuestion extends CoachQuestion
{
    /**
     * @param list<array{playerId: int, x: int, y: int}> $options
     * @param array{playerId: int, x: int, y: int}|null $suggested
     */
    public function __construct(
        public readonly array $options,
        public readonly ?array $suggested,
    ) {
        parent::__construct('Kick-Off Return question pending');
    }

    public function pending(GameState $state, ReplayContext $replay): GameState
    {
        return $state->withPendingKickOffReturn(new PendingKickOffReturnDTO($this->options, $this->suggested, $replay));
    }
}
