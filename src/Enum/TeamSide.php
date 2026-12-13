<?php

declare(strict_types=1);

namespace App\Enum;

enum TeamSide: string
{
    case HOME = 'home';
    case AWAY = 'away';

    public function opponent(): self
    {
        return $this === self::HOME ? self::AWAY : self::HOME;
    }

    /**
     * Sloupec lajny (line of scrimmage) strany — poslední sloupec její poloviny u půlicí čáry. Review 12. 12. 2026 (L4):
     * jedno místo místo `? 12 : 13` v pěti třídách.
     */
    public function lajna(): int
    {
        return $this === self::HOME ? 12 : 13;
    }
}
