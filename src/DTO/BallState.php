<?php

declare(strict_types=1);

namespace App\DTO;

use App\ValueObject\Position;
use App\ValueObject\Raw;

final class BallState
{
    public function __construct(
        private readonly ?Position $position,
        private readonly bool $isHeld,
        private readonly ?int $carrierId,
    ) {}

    public static function onGround(Position $position): self
    {
        return new self($position, false, null);
    }

    public static function carried(Position $position, int $carrierId): self
    {
        return new self($position, true, $carrierId);
    }

    public static function offPitch(): self
    {
        return new self(null, false, null);
    }

    public function getPosition(): ?Position
    {
        return $this->position;
    }

    /** Pozice mice, ktery na hristi byt MUSI. */
    public function requirePosition(): Position
    {
        return $this->getPosition() ?? throw new \LogicException('Ball is not on the pitch');
    }

    public function isHeld(): bool
    {
        return $this->isHeld;
    }
    public function getCarrierId(): ?int
    {
        return $this->carrierId;
    }

    public function isOnPitch(): bool
    {
        return $this->position !== null;
    }

    /**
     * @return array<string, mixed>
     */
    public function toArray(): array
    {
        return [
            'position' => $this->position?->toArray(),
            'isHeld' => $this->isHeld,
            'carrierId' => $this->carrierId,
        ];
    }

    /**
     * @param array<string, mixed> $data
     */
    public static function fromArray(array $data): self
    {
        $position = isset($data['position'])
            ? new Position(Raw::int(Raw::arr($data, 'position'), 'x'), Raw::int(Raw::arr($data, 'position'), 'y'))
            : null;

        return new self(
            position: $position,
            isHeld: (bool) $data['isHeld'],
            carrierId: Raw::nullableInt($data, 'carrierId'),
        );
    }
}
