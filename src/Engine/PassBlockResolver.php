<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Engine\Action\MoveHandler;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\ValueObject\Position;

/**
 * Pass Block (P363, 12. 12. 2026; uživatel „1 ano“ — přepsat podle pravidel). `rules_bb2016.txt` ř. 8338-8360: hráč
 * smí při ohlášené přihrávce (ne bombě) „move up to three squares … after the range has been measured, but before any
 * interception attempts … A player may not make the move unless able to reach a legal destination and may not follow a
 * route that would not allow them to reach a legal destination. A legal destination puts the player in a position to
 * attempt an interception, an empty square that is the target of the pass, or with his tackle zone on the thrower or
 * catcher. … The move is made using all of the normal rules and skills and the player does have to dodge in order to
 * leave opposing players' tackle zones.“ Hráčů s Pass Block se smí pohnout víc, každý jednou.
 *
 * OPRAVENO: dřív se pohnul jediný hráč (do 3 polí od házeče či cíle) přímo k cíli, bez úhybů a bez legálního cíle.
 * Volba (kdo, kam, kudy) je AI: cíl s nejlepší hodnotou po zvážení úhybů, jen když je lepší než zůstat (skill je volba).
 */
final class PassBlockResolver
{
    /** Hodnota legálního cíle pro AI: pozice k zachycení × šance; zóna na chytajícím / házeči (−1 k hodu); cílové pole. */
    private const float ZACHYCENI = 10.0;
    private const float ZONA_NA_CHYTAJICIM = 3.0;
    private const float ZONA_NA_HAZECI = 2.0;
    private const float CILOVE_POLE = 1.0;
    /** Cena pádu při úhybu (srážený hráč chybí v obraně). */
    private const float PAD = 5.0;

    public function __construct(
        private readonly TacklezoneCalculator $tzCalc,
        private readonly MoveHandler $moveHandler,
        // 12.12.2026 (uživatel „2 ano“): hráče kouče-člověka se ptá, kam (nebo nepoužít) — „is allowed to move“
        private readonly Coach $coach = new Coach(),
    ) {}

    /**
     * „Players with Pass Block may use this skill against a Dump Off pass. If a player performing a Pass Block in their
     * own turn is Knocked Down then this is a turnover, no other players may perform Pass Block moves“ (ř. 8356-8359) ⇒
     * `srazenVeSvemTahu`. Blokující útočník (`$blokujici`, Dump-Off) se nehýbe — blok musí dokončit (ř. 8099-8100).
     *
     * @param \Closure(GameState, MatchPlayerDTO): int $cilZachyceni cíl hodu na zachycení (2-6)
     * @return array{state: GameState, events: list<GameEvent>, srazenVeSvemTahu: bool}
     */
    public function resolve(GameState $state, MatchPlayerDTO $thrower, Position $from, Position $to, \Closure $cilZachyceni, ?int $blokujici): array
    {
        $events = [];
        $hraci = array_filter(
            $state->getPlayersOnPitch($thrower->getTeamSide()->opponent()),
            static fn(MatchPlayerDTO $p): bool => $p->smiPouzit(SkillName::PassBlock) && $p->getId() !== $blokujici,
        );
        usort($hraci, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int => $a->getId() <=> $b->getId());
        foreach ($hraci as $puvodni) {
            $hrac = $state->requirePlayer($puvodni->getId());
            if ($hrac->getState() !== PlayerState::STANDING) {
                continue;
            }
            $cesta = $this->zvolCestu($state, $hrac, $from, $to, $cilZachyceni);
            if ($cesta === null) {
                continue;
            }
            $state = $this->provest($state, $hrac, $cesta, $events);
            if ($hrac->getTeamSide() === $state->getActiveTeam() && $state->requirePlayer($hrac->getId())->getState() !== PlayerState::STANDING) {
                return ['state' => $state, 'events' => $events, 'srazenVeSvemTahu' => true];
            }
        }

        return ['state' => $state, 'events' => $events, 'srazenVeSvemTahu' => false];
    }

    /**
     * Legální cíl (ř. 8347-8350) a jeho hodnota pro AI; 0 = není legální.
     *
     * @param \Closure(GameState, MatchPlayerDTO): int $cilZachyceni
     */
    private function hodnota(GameState $state, MatchPlayerDTO $hrac, Position $q, Position $from, Position $to, \Closure $cilZachyceni): float
    {
        $tam = $hrac->withPosition($q);
        $chytajici = $state->getPlayerAtPosition($to);
        $hodnoty = [0.0];
        if (PassResolver::smiZachytit($tam, $from, $to) === true) {
            $hodnoty[] = self::ZACHYCENI * (7 - $cilZachyceni($state->withPlayer($tam), $tam)) / 6;
        }
        if ($q->equals($to) === true) {
            $hodnoty[] = self::CILOVE_POLE;   // na prázdné cílové pole (obsazené mezi volnými poli být nemůže)
        }
        if ($hrac->hasLostTacklezones() === false) {
            if ($q->distanceTo($from) === 1) {
                $hodnoty[] = self::ZONA_NA_HAZECI;
            }
            if ($chytajici !== null && $chytajici->getId() !== $hrac->getId() && $chytajici->getTeamSide() !== $hrac->getTeamSide()
                && $q->distanceTo($to) === 1) {
                $hodnoty[] = self::ZONA_NA_CHYTAJICIM;
            }
        }

        return max($hodnoty);
    }

    /**
     * Kam hráč půjde: kouče-člověka se zeptá (nabídka legálních cílů, doporučení AI, „nepoužít“), jinak volí AI. Cesta do
     * cíle je vždy ta nejbezpečnější (nejvyšší šance úhybů, při shodě méně kroků). Null = nehýbat se.
     *
     * @param \Closure(GameState, MatchPlayerDTO): int $cilZachyceni
     * @return list<Position>|null
     */
    private function zvolCestu(GameState $state, MatchPlayerDTO $hrac, Position $from, Position $to, \Closure $cilZachyceni): ?array
    {
        $cile = $this->legalniCile($state, $hrac, $from, $to, $cilZachyceni);
        if ($cile === []) {
            return null;
        }
        $ai = null;
        $nejHodnota = max(0.0, $this->hodnota($state, $hrac, $hrac->requirePosition(), $from, $to, $cilZachyceni));
        foreach ($cile as $klic => $c) {
            $ocekavana = $c['hodnota'] * $c['sance'] - self::PAD * (1 - $c['sance']);
            if ($ocekavana > $nejHodnota) {
                $ai = $klic;
                $nejHodnota = $ocekavana;
            }
        }
        if ($this->coach->decides($hrac->getTeamSide()) === false) {
            return $ai === null ? null : $cile[$ai]['cesta'];
        }
        $nabidka = array_values(array_map(static fn(array $c): array => ['playerId' => $hrac->getId(), 'x' => $c['pole']->getX(), 'y' => $c['pole']->getY()], $cile));
        $doporuceni = $ai === null ? null : ['playerId' => $hrac->getId(), 'x' => $cile[$ai]['pole']->getX(), 'y' => $cile[$ai]['pole']->getY()];
        $volba = $this->coach->volba('pass_block', $nabidka, $doporuceni, true, $state);

        return $volba === null ? null : $cile[(string) new Position($volba['x'], $volba['y'])]['cesta'];
    }

    /**
     * Legální cíle (ř. 8347-8350) do 3 kroků po volných polích na hřišti, každý s nejbezpečnější cestou: úhyb, když krok
     * začíná v zóně soupeře; šance = součin šancí úhybů.
     *
     * @param \Closure(GameState, MatchPlayerDTO): int $cilZachyceni
     * @return array<string, array{pole: Position, cesta: list<Position>, sance: float, hodnota: float}>
     */
    private function legalniCile(GameState $state, MatchPlayerDTO $hrac, Position $from, Position $to, \Closure $cilZachyceni): array
    {
        $start = $hrac->requirePosition();
        $cile = [];
        $fronta = [[$start, [], 1.0]];
        for ($krok = 0; $krok < 3; $krok++) {
            $dalsi = [];
            foreach ($fronta as [$pole, $cesta, $sance]) {
                $uhyb = $this->tzCalc->countTacklezones($state, $pole, $hrac->getTeamSide()) > 0;
                foreach ($pole->getAdjacentPositions() as $q) {
                    if ($q->equals($start) === true || in_array((string) $q, array_map(strval(...), $cesta), true) === true || $state->getPlayerAtPosition($q) !== null) {
                        continue;
                    }
                    $s = $uhyb ? $sance * $this->sanceUhybu($state, $hrac, $pole, $q) : $sance;
                    $nova = [...$cesta, $q];
                    $dalsi[] = [$q, $nova, $s];
                    $h = $this->hodnota($state, $hrac, $q, $from, $to, $cilZachyceni);
                    if ($h > 0 && (isset($cile[(string) $q]) === false || $s > $cile[(string) $q]['sance'])) {
                        $cile[(string) $q] = ['pole' => $q, 'cesta' => $nova, 'sance' => $s, 'hodnota' => $h];
                    }
                }
            }
            $fronta = $dalsi;
        }

        return $cile;
    }

    /** Šance úhybu `$z` → `$q`; s Dodge (ještě nepoužitým) jako dva pokusy — AI odhad, Tackle nezohledňuje. */
    private function sanceUhybu(GameState $state, MatchPlayerDTO $hrac, Position $z, Position $q): float
    {
        $p = (7 - $this->tzCalc->calculateDodgeTarget($state, $hrac->withPosition($z), $q, $z)) / 6;

        return $hrac->hasSkill(SkillName::Dodge) && $hrac->isDodgeUsedThisTurn() === false ? 1 - (1 - $p) ** 2 : $p;
    }

    /**
     * Pohyb po cestě: úhyb z každé zóny (`MoveHandler::uhyb` — Tentacles, Dodge, Pro, Diving Tackle, Shadowing; týmový
     * přehoz jen ve vlastním tahu, ř. 929-933). Tentacles ⇒ stojí, kde je; pád ⇒ srážen na poli, kam uhýbal.
     *
     * @param list<Position> $cesta
     * @param list<GameEvent> $events
     */
    private function provest(GameState $state, MatchPlayerDTO $hrac, array $cesta, array &$events): GameState
    {
        $start = $hrac->requirePosition();
        $tymovy = $hrac->getTeamSide() === $state->getActiveTeam();
        foreach ($cesta as $q) {
            $z = $hrac->requirePosition();
            if ($this->tzCalc->countTacklezones($state, $z, $hrac->getTeamSide()) > 0) {
                $vysledek = $this->moveHandler->uhyb($state, $hrac, $z, $q, $events, $tymovy);
                if ($vysledek === 'drzi') {
                    break;
                }
                if ($vysledek === 'padl') {
                    $events[] = GameEvent::playerFell($hrac->getId());
                    [$state, $events] = $this->moveHandler->knockDownAt($state, $hrac, $q, $events);

                    return $state;
                }
            }
            $hrac = $hrac->withPosition($q);
            $state = $state->withPlayer($hrac);
        }
        if ($hrac->requirePosition()->equals($start) === false) {
            $events[] = GameEvent::passBlock($hrac->getId(), (string) $start, (string) $hrac->requirePosition());
        }

        return $state;
    }
}
