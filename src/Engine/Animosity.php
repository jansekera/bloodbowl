<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\PlayerState;
use App\Enum\RollType;
use App\Enum\SkillName;

/**
 * Animosity (rules_bb2016.txt ř. 7796-7811; uživatel 25. 12. 2026 „přidej animosity všude“): „If this player at the end
 * of his Hand-off or Pass Action attempts to hand-off or pass the ball to a team-mate that is not the same race as the
 * Animosity player, roll a D6. On a 2+, the pass/hand-off is carried out as normal. On a 1, the player refuses to try to
 * give the ball to any team-mate except one of his own race. The coach may choose to change the target of the
 * pass/hand-off to another team-mate of the same race as the Animosity player, however no more movement is allowed for
 * the Animosity player, so the current Action may be lost for the turn.“ FAQ ř. 9285-9290: „Players with Animosity
 * never hate Star Players.“ Jen Pass a Hand-off Action — Dump-Off (Quick Pass mimo Pass Action), bomba ani hod
 * spoluhráčem ne. C++ `animosityRollNeeded` / `animosityCheck` (pass_handler.cpp) — tytéž vektory testů.
 */
final class Animosity
{
    /** Hází `$giver` D6, když dává míč `$receiver`? Obě rasy neznámé = táž; jen jedna = různé. */
    public static function hazi(MatchPlayerDTO $giver, MatchPlayerDTO $receiver): bool
    {
        return $giver->hasSkill(SkillName::Animosity)
            && $receiver->getRaceName() !== MatchPlayerDTO::RASA_HVEZDY
            && $receiver->getRaceName() !== $giver->getRaceName();
    }

    /** Odhad AI: šance, že Animosity míč pustí (5/6 s hodem, jinak 1.0). Na 1 míč zůstane házeči bez turnoveru. */
    public static function sance(MatchPlayerDTO $giver, MatchPlayerDTO $receiver): float
    {
        return self::hazi($giver, $receiver) ? 5 / 6 : 1.0;
    }

    /**
     * Na koho smí házeč po 1 přesměrovat: STOJÍCÍ spoluhráči (ležící/omráčený ⇒ zachycení nelze, jako v nabídce přihrávky), na které se Animosity nevztahuje, a na které akce jde
     * z místa („no more movement is allowed“) — předávka vedle, přihrávka legální cíl (`ThrowTarget::posud`).
     *
     * @return list<MatchPlayerDTO>
     */
    public static function kandidati(GameState $state, MatchPlayerDTO $giver, bool $predavka): array
    {
        $odkud = $giver->requirePosition();

        return array_values(array_filter(
            $state->getPlayersOnPitch($giver->getTeamSide()),
            static fn(MatchPlayerDTO $p): bool => $p->getId() !== $giver->getId()
                && $p->getState() === PlayerState::STANDING
                && self::hazi($giver, $p) === false
                && ($predavka
                    ? $odkud->distanceTo($p->requirePosition()) === 1
                    : ThrowTarget::posud($state, $giver, $odkud, $p->requirePosition())['chyba'] === null),
        ));
    }

    /**
     * Hod a volba kouče. Vrací příjemce (původní = hod prošel nebo se nehází, jiný = přesměrováno; null = házeč si míč
     * nechá, akce propadla, turnover není) a stav (přehoz spotřebuje Pro / týmový přehoz). AI nepřesměruje (`suggested`
     * null — přesměrovaná přihrávka nese nové riziko, které plán nepočítal); kouč-člověk volí `animosity`.
     * P427a (31. 12. 2026): ZMĚNĚNO — dřív se 1 nepřehazovala. Hod je „any dice roll“ ve vlastním tahu (ř. 929-932) ⇒
     * Pro (ř. 8381-8386) nebo týmový přehoz (Loner 4+, ř. 8287-8290); kouč-člověk dostane otázku, AI přehodí, smí-li.
     *
     * @param list<GameEvent> $events
     * @return array{state: GameState, komu: ?MatchPlayerDTO}
     */
    public static function hod(
        DiceRollerInterface $dice,
        Coach $coach,
        GameState $state,
        MatchPlayerDTO $giver,
        MatchPlayerDTO $receiver,
        bool $predavka,
        array &$events,
    ): array {
        if (self::hazi($giver, $receiver) === false) {
            return ['state' => $state, 'komu' => $receiver];
        }
        $roll = $dice->rollD6();
        $events[] = GameEvent::animosity($giver->getId(), $receiver->getId(), $roll, $roll >= 2);
        if ($roll >= 2) {
            return ['state' => $state, 'komu' => $receiver];
        }
        $giverId = $giver->getId();
        $receiverId = $receiver->getId();
        // házeč ze stavu, ne z argumentu — volající ho už mohl označit (hasActed); přehoz ho do stavu zapíše zpět
        $prehoz = ThrowReroll::prehoditNaCil(
            $dice,
            $state,
            $state->requirePlayer($giverId),
            true,
            $events,
            $coach,
            RollType::ANIMOSITY,
            $roll,
            2,
            udalost: static fn(int $r, bool $ok): GameEvent => GameEvent::animosity($giverId, $receiverId, $r, $ok),
        );
        $state = $prehoz['state']->withPlayer($prehoz['thrower']);
        if ($prehoz['ok'] === true) {
            return ['state' => $state, 'komu' => $receiver];
        }
        $giver = $state->requirePlayer($giverId);
        $kandidati = self::kandidati($state, $giver, $predavka);
        if ($kandidati === []) {
            return ['state' => $state, 'komu' => null];
        }
        $nabidka = array_map(static fn(MatchPlayerDTO $p): array => ['playerId' => $p->getId()], $kandidati);
        $volba = $coach->volba($giver->getTeamSide(), 'animosity', $nabidka, null, true, $state);

        return ['state' => $state, 'komu' => $volba === null ? null : $state->requirePlayer($volba['playerId'])];
    }
}
