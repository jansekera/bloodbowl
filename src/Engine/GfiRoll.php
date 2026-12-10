<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\RollType;
use App\Enum\SkillName;
use App\Enum\Weather;
use App\ValueObject\Position;

/**
 * Hod „going for it“ na jednom místě (P339, 10. 12. 2026 — dřív tentýž postup ve třech kopiích: krok pohybu
 * a skok v `MoveHandler`, rána v blitzu v `BlockHandler`).
 *
 * - Cíl: na 1 hráč padá (`rules_bb2016.txt` ř. 1701-1703), za sněhové bouře na 1–2 (ř. 1489-1491) ⇒ 2+ / 3+.
 * - Nepovedený hod přehodí Sure Feet, jen jednou za kolo (ř. 8540-8541); po něm už nic (jeden hod se přehazuje
 *   jen jednou, ř. 926). Jinak Pro → týmový přehoz, kouč-člověk otázkou (`ThrowReroll::prehoditNaCil`).
 *
 * Parita s C++ `gfiTarget` (engine/src/helpers.cpp) + `attemptRoll` se Sure Feet.
 */
final class GfiRoll
{
    public static function cil(Weather $pocasi): int
    {
        return $pocasi === Weather::BLIZZARD ? 3 : 2;
    }

    /**
     * Hodí GFI hráče `$hrac` (i s přehozy). Stav i hráč se upraví odkazem (Sure Feet použit, přehoz utracen).
     * Pád ani turnover neřeší — to je věc volajícího (pole pádu se liší: krok, skok, rána).
     *
     * @param list<GameEvent> $events
     * @param Position $kam pole, kde se hází (otázka na přehoz kouči-člověku)
     */
    public static function hodit(
        DiceRollerInterface $dice,
        Coach $kouc,
        GameState &$state,
        MatchPlayerDTO &$hrac,
        RollType $druh,
        Position $kam,
        array &$events,
    ): bool {
        $id = $hrac->getId();
        $cil = self::cil($state->getWeather());
        $hod = $dice->rollD6();
        $ok = $hod >= $cil;
        $events[] = GameEvent::gfiAttempt($id, $hod, $ok);
        if ($ok === true) {
            return true;
        }

        if ($hrac->hasSkill(SkillName::SureFeet) && $hrac->isSureFeetUsedThisTurn() === false) {
            $hrac = $hrac->withSureFeetUsedThisTurn(true);
            $state = $state->withPlayer($hrac);
            $hod = $dice->rollD6();
            $ok = $hod >= $cil;
            $events[] = GameEvent::rerollUsed($id, 'Sure Feet');
            $events[] = GameEvent::gfiAttempt($id, $hod, $ok);

            return $ok;
        }

        $res = ThrowReroll::prehoditNaCil(
            $dice,
            $state,
            $hrac,
            true,
            $events,
            $kouc,
            $druh,
            $hod,
            $cil,
            $kam,
            static fn(int $r, bool $o): GameEvent => GameEvent::gfiAttempt($id, $r, $o),
        );
        $state = $res['state'];
        $hrac = $res['thrower'];

        return $res['ok'];
    }
}
