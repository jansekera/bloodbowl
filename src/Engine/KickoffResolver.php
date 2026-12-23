<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\BallState;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\KickoffEvent;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Enum\Weather;
use App\ValueObject\Position;

final class KickoffResolver
{
    public function __construct(
        private readonly DiceRollerInterface $dice,
        private readonly ScatterCalculator $scatterCalc,
        private readonly BallResolver $ballResolver,
        private readonly InjuryResolver $injuryResolver,
        private readonly TacklezoneCalculator $tzCalc,   // High Kick: hráč mimo zóny soupeře (P357)
        private readonly Coach $coach = new Coach(),     // Kick-Off Return: otázka kouči přijímajících (12. 12. 2026)
    ) {}

    /**
     * Resolve the full kickoff sequence.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function resolveKickoff(GameState $state, Position $kickTarget): array
    {
        // kopající stranu určí hod mincí / předchozí drive; bez ní výkop není (P339: dřív `?? HOME` / `?? AWAY`, které
        //   nikdy nenastaly)
        $kickingTeamSide = $state->getKickingTeam() ?? throw new \LogicException('Kick-off without a kicking team');
        $receivingTeam = $kickingTeamSide->opponent();

        // Scatter the ball from kick target
        $d8 = $this->dice->rollD8();
        $d6 = $this->dice->rollD6();

        // Kick skill: halve scatter distance (round up)
        $events = [];
        // ⛔⛔ OPRAVA 12.09.2026 (PHP32) -- Kick byl spatne DVEMA zpusoby.
        //   `rules_bb2016.txt` r. 8205-8213:
        //   (1) ZAOKROUHLOVANI: "halve the number of squares that the ball
        //       scatters on kick-off, ROUNDING ANY FRACTIONS DOWN (i.e.,
        //       1 = 0, 2-3 = 1, 4-5 = 2, 6 = 3)." Puvodne tu bylo `ceil`,
        //       tedy nahoru -- z hodu 1 vychazelo 1 misto 0 a z 5 tri misto dvou.
        //   (2) KDE SMI HRAC STAT: "the player must be set up on the pitch
        //       when his team kicks off. The player MAY NOT BE SET UP IN
        //       EITHER WIDE ZONE OR ON THE LINE OF SCRIMMAGE." Puvodne stacilo
        //       byt kdekoli na hristi a stat.
        // OPRAVENO 10. 12. 2026 (P339) -- událost nesla hráče 0 místo kopajícího (záznam neříkal, kdo kopal).
        // OPRAVENO 14. 12. 2026 (uživatel „bb nachystej všech 5 bodů … jako volitelné“): Kick je volba („you MAY choose to
        //   halve“, ř. 8211-8213) — dřív se půlilo vždy. Kouč kopajících volí po hodu rozptylu, kdy zná obě místa dopadu
        //   (`kick`: pul 1 = půlit, 0 = celý rozptyl); AI půlí (cíl výkopu s tím počítá). C++ `USE_KICK`.
        $kopac = $this->kopac($state, $kickingTeamSide);
        if ($kopac !== null) {
            $pul = $this->scatterCalc->scatterWithDistance($kickTarget, $d8, intdiv($d6, 2));
            $cely = $this->scatterCalc->scatterWithDistance($kickTarget, $d8, $d6);
            $nabidka = [
                ['playerId' => $kopac->getId(), 'pul' => 1, 'x' => $pul->getX(), 'y' => $pul->getY()],
                ['playerId' => $kopac->getId(), 'pul' => 0, 'x' => $cely->getX(), 'y' => $cely->getY()],
            ];
            $volba = $this->coach->volba($kickingTeamSide, 'kick', $nabidka, $nabidka[0], false, $state);
            if (($volba ?? $nabidka[0])['pul'] === 1) {
                $originalD6 = $d6;
                $d6 = intdiv($d6, 2);
                $events[] = GameEvent::kickSkill($kopac->getId(), $originalD6, $d6);
            }
        }

        $landingPos = $this->scatterCalc->scatterWithDistance($kickTarget, $d8, $d6);

        $events[] = GameEvent::kickoff((string) $kickTarget, (string) $landingPos);

        // Kick-Off Return PŘED tabulkou (P359, převod C++ P122 z 1. 10.): ř. 8249-8256 „after the ball has been scattered
        //   but before rolling on the Kick-Off table … may not be used for a touchback kick-off“. Dřív až po tabulce.
        if ($this->scatterCalc->isInReceivingHalf($landingPos, $receivingTeam) === true) {
            $korResult = $this->resolveKickOffReturn($state, $landingPos, $receivingTeam);
            $state = $korResult['state'];
            $events = array_merge($events, $korResult['events']);
        }

        // ⛔⛔ ODSTRANENO 24.09.2026 (balik G, 4/4): Sweltering Heat se resil TADY,
        //   tedy pri VYKOPU, a delal neco jineho nez pravidlo. Spravne patri na
        //   KONEC DRIVU -- `GameFlowResolver::hodyNaSwelteringHeat`.
        //   r. 1477-1481: "Roll a D6 for each player on the pitch AT THE END OF
        //   A DRIVE. On a roll of 1 the player collapses and may not be set up
        //   for the next kick-off."

        // Roll 2D6 kickoff table — zná místo dopadu (High Kick, Quick Snap, poryv při „Nice“ ho mohou využít / posunout)
        $kickoffTableResult = $this->resolveKickoffTable($state, $receivingTeam, $landingPos);
        $state = $kickoffTableResult['state'];
        $landingPos = $kickoffTableResult['landing'];
        $events = array_merge($events, $kickoffTableResult['events']);

        // P358: Blitz! — míč ve vzduchu, kopající hrají bonusové kolo; dopadne až po něm (`dopadVykopu` z konce kola)
        if ($state->getKickoffLanding() !== null) {
            return ['state' => $state, 'events' => $events];
        }
        $dopad = $this->dopadVykopu($state, $landingPos);

        return ['state' => $dopad['state'], 'events' => array_merge($events, $dopad['events'])];
    }

    /**
     * Dopad výkopu (ř. 274-283): touchback, Diving Catch, chytání nebo odraz. Hned po tabulce, nebo po bonusovém kole
     * Blitz! (P358, volá `EndTurnHandler`).
     *
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function dopadVykopu(GameState $state, Position $landingPos): array
    {
        $receivingTeam = ($state->getKickingTeam() ?? throw new \LogicException('Kick-off without a kicking team'))->opponent();
        $events = [];

        // Check if ball landed in receiving half
        if ($landingPos->isOnPitch() === false || $this->scatterCalc->isInReceivingHalf($landingPos, $receivingTeam) === false) {
            // Touchback
            $touchbackResult = $this->resolveTouchback($state, $receivingTeam);
            $events = array_merge($events, $touchbackResult['events']);
            return ['state' => $touchbackResult['state'], 'events' => $events];
        }

        // Ball landed on pitch in receiving half
        $state = $state->withBall(BallState::onGround($landingPos));

        // DOPLNĚNO 20. 10. 2026 (P223): Diving Catch i u výkopu (ř. 8065-8066). Hráč chytá "as if it had
        //   landed in his own square" (ř. 8068) -- stojí-li v kopající polovině (kopající hráč na
        //   lajně), míč tam "dopadl" ⇒ touchback (ř. 281-282, FAQ ř. 9316-9318), bez hodu.
        // OPRAVENO 20. 10. 2026 (uživatel: „proč by automaticky volil použití diving catch, ať je
        //   touchback — tyto skilly nejsou povinné“): Diving Catch je volba („can attempt“, ř. 8065).
        //   AI: kopající hráč na lajně by skokem dal soupeři touchback ⇒ sám neskočí (do P239 neskočil nikdy)
        //   a míč dopadne normálně;
        //   přijímající hráč v kopající polovině (po Quick Snap) skočí — touchback je pro něj.
        // Uživatel 30.10.2026: hráče kouče-člověka se ptá, i kopajícího; víc kandidátů (ř. 8069-8071)
        //   a pořadí stran řeší `divingCatchAttempt` — první rozhoduje přijímající (jako C++ `landBall`,
        //   kde je při dopadu na tahu přijímající).
        $diver = $this->ballResolver->divingCatchAttempt(
            $state,
            $landingPos,
            // P239a (uživatel 2.11.2026): kopající AI na lajně skočí, PRÁVĚ KDYŽ už skáče přijímající — dva
            //   pokusy ⇒ nechytá nikdo (ř. 8069-8071), touchback nevznikne. Týmový přehoz se při výkopu
            //   nepočítá (`rerollSide` null, ř. 1261-1263).
            fn(MatchPlayerDTO $p, bool $uzNekdoSkace) => $p->getTeamSide() === $receivingTeam
                || $this->scatterCalc->isInReceivingHalf($p->getPosition() ?? $landingPos, $receivingTeam)
                || $uzNekdoSkace,
            naTahu: $receivingTeam,
        );
        // skáče hráč na hřišti (P339: dřív navíc kontrola pozice null, která nastat nemohla)
        if ($diver !== null && $this->scatterCalc->isInReceivingHalf($diver->requirePosition(), $receivingTeam) === false) {
            $events[] = GameEvent::divingCatch($diver->getId());
            $touchbackResult = $this->resolveTouchback($state, $receivingTeam);
            return ['state' => $touchbackResult['state'], 'events' => array_merge($events, $touchbackResult['events'])];
        }

        // Chytání při dopadu výkopu bez týmového přehozu (ř. 1261-1263).
        $landingResult = $this->ballResolver->resolveLanding(
            $state,
            $landingPos,
            divingCatcher: $diver ?? false,
            kickoffReceiving: $receivingTeam,
        );
        $state = $landingResult['state'];
        $events = array_merge($events, $landingResult['events']);

        // Míč se odrazil ven nebo za lajnu (ř. 280-282, FAQ ř. 9315-9318) — `resolveBounce` ho tam nechal.
        $ball = $state->getBall();
        if ($ball->isHeld() === false && $this->scatterCalc->isInReceivingHalf($ball->requirePosition(), $receivingTeam) === false) {
            $touchbackResult = $this->resolveTouchback($state, $receivingTeam);
            return ['state' => $touchbackResult['state'], 'events' => array_merge($events, $touchbackResult['events'])];
        }

        return ['state' => $state, 'events' => $events];
    }

    /**
     * Roll 2D6 and resolve the kickoff table event. Tabulka se hází, než míč dopadne (ř. 1239-1243), proto dostává
     * místo dopadu `$landing` a vrací ho — po Changing Weather s výsledkem „Nice“ ho poryv posune o pole.
     * OPRAVENO 10. 12. 2026 (P357, převod C++ Ž5/Ž6/P91 z 2. 10.) -- tabulka místo dopadu neznala: High Kick
     *   míč na hřišti nenašel a neudělal nic, Quick Snap táhl všechny „dopředu“ i z lajny, poryv chyběl.
     * @return array{state: GameState, events: list<GameEvent>, landing: Position}
     */
    public function resolveKickoffTable(GameState $state, TeamSide $receivingTeam, Position $landing): array
    {
        $d1 = $this->dice->rollD6();
        $d2 = $this->dice->rollD6();
        $roll = $d1 + $d2;

        $kickoffEvent = KickoffEvent::from($roll);
        $kickingTeam = $receivingTeam->opponent();

        $vysledek = match ($kickoffEvent) {
            KickoffEvent::GetTheRef => $this->resolveGetTheRef($state, $roll),
            KickoffEvent::Riot => $this->resolveRiot($state, $roll, $receivingTeam),
            KickoffEvent::PerfectDefence => $this->resolvePerfectDefence($state, $roll),
            KickoffEvent::HighKick => $this->resolveHighKick($state, $roll, $receivingTeam, $landing),
            KickoffEvent::Cheering => $this->resolveCheering($state, $roll),
            KickoffEvent::BrilliantCoaching => $this->resolveBrilliantCoaching($state, $roll),
            KickoffEvent::ChangingWeather => $this->resolveChangingWeather($state, $roll),
            KickoffEvent::QuickSnap => $this->resolveQuickSnap($state, $roll, $receivingTeam, $landing),
            KickoffEvent::Blitz => $this->resolveBlitz($state, $roll, $kickingTeam, $landing),
            KickoffEvent::ThrowARock => $this->resolveThrowARock($state, $roll, $kickingTeam),
            KickoffEvent::PitchInvasion => $this->resolvePitchInvasion($state, $roll, $kickingTeam),
        };

        // P357 (P91 v C++): ř. 1318-1320 „If the new Weather roll was a 'Nice' result, then a gentle gust of wind makes
        //   the ball scatter one extra square in a random direction before landing.“ Jen míč, který ještě míří do
        //   přijímající poloviny — mimo hřiště / za lajnou už je touchback (FAQ ř. 9315-9318).
        if ($kickoffEvent === KickoffEvent::ChangingWeather && $vysledek['state']->getWeather() === Weather::NICE
            && $this->scatterCalc->isInReceivingHalf($landing, $receivingTeam)) {
            $pred = $landing;
            $landing = $this->scatterCalc->scatterWithDistance($landing, $this->dice->rollD8(), 1);
            $vysledek['events'][] = GameEvent::kickoffTableEvent($roll, 'Changing Weather', "A gentle gust moves the ball from {$pred} to {$landing}");
        }

        return ['state' => $vysledek['state'], 'events' => $vysledek['events'], 'landing' => $landing];
    }

    /**
     * Get the Ref! (2): ř. 1270-1282 „Each team receives 1 additional Bribe to use during this game.“
     * P287 (10.11.2026) — dřív bez účinku (popis mluvil o faulech, což je jiná edice). Parita s C++ kickoff_handler.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveGetTheRef(GameState $state, int $roll): array
    {
        foreach ([TeamSide::HOME, TeamSide::AWAY] as $side) {
            $team = $state->getTeamState($side);
            $state = $state->withTeamState($side, $team->withBribes($team->getBribes() + 1));
        }

        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, 'Get the Ref!', 'Each team receives 1 additional Bribe')],
        ];
    }

    /**
     * Riot! (3): Turn counter changes by 1.
     * If receiving team's turn 1: turn counter advances (+1 effectively loses a turn).
     * Otherwise: turn counter goes back (-1 effectively gains a turn).
     * Simplified: receiving team turn ±1.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveRiot(GameState $state, int $roll, TeamSide $receivingTeam): array
    {
        // OPRAVENO 10. 12. 2026 (P353, převod C++ Ž3 z 2. 10.) -- hýbala se jen značka přijímajícího a bez D6.
        //   Ř. 1284-1296: přijímající na 7. kole ⇒ obě značky zpět; ještě nehrál ⇒ obě vpřed; jinak D6 1-3 vpřed,
        //   4-6 zpět. Přijímajícímu výkop kolo už připsal (`SetupHandler`) ⇒ jeho značka = začatá kola − 1.
        $prijimajici = $state->getTeamState($receivingTeam);
        $kopajici = $state->getTeamState($receivingTeam->opponent());
        $znacka = $prijimajici->getTurnNumber() - 1;
        $posun = match (true) {
            $znacka === 7 => -1,
            $znacka === 0 => 1,
            default => $this->dice->rollD6() <= 3 ? 1 : -1,
        };
        $effect = $posun === 1 ? 'Fans riot! Both turn markers move forward one space' : 'Fans riot! Both turn markers move back one space';

        $state = $state->withTeamState($receivingTeam, $prijimajici->withTurnNumber($prijimajici->getTurnNumber() + $posun))
            ->withTeamState($receivingTeam->opponent(), $kopajici->withTurnNumber(max(0, $kopajici->getTurnNumber() + $posun)));

        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, 'Riot!', $effect)],
        ];
    }

    /**
     * Perfect Defence (4): No-op (auto - keep positions).
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolvePerfectDefence(GameState $state, int $roll): array
    {
        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, 'Perfect Defence', 'Kicking team keeps their defensive positions')],
        ];
    }

    /**
     * High Kick (5): Move the closest receiving player under the ball.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveHighKick(GameState $state, int $roll, TeamSide $receivingTeam, Position $landing): array
    {
        // OPRAVENO 10. 12. 2026 (P357, převod C++ Ž5): ř. 1300-1306 „Any one player on the receiving team who is not in
        //   an opposing player's tackle zone may be moved into the square where the ball will land … as long as the
        //   square is unoccupied.“ Dřív hledal míč na hřišti (ještě nedopadl ⇒ nikdy nic) a bral nejbližšího bez ohledu
        //   na zóny. Volba (AI i za člověka, jako C++): nejlepší chytač — Catch, pak AG, pak nejblíž; No Hands ne.
        if ($this->scatterCalc->isInReceivingHalf($landing, $receivingTeam) === false || $state->getPlayerAtPosition($landing) !== null) {
            return [
                'state' => $state,
                'events' => [GameEvent::kickoffTableEvent($roll, 'High Kick', 'The ball will not land on a free square in the receiving half')],
            ];
        }

        $kandidati = array_filter(
            $state->getPlayersOnPitch($receivingTeam),
            fn(MatchPlayerDTO $p): bool => $p->getState() === PlayerState::STANDING && $p->hasSkill(SkillName::NoHands) === false
                && $this->tzCalc->countTacklezones($state, $p->requirePosition(), $receivingTeam) === 0,
        );
        // nejlepší chytač: Catch, pak AG, pak blíž (P357 K2: dřív skóre Catch×1000 + AG×100 + 99−vzdálenost = totéž pořadí)
        $klic = static fn(MatchPlayerDTO $p): array => [$p->hasSkill(SkillName::Catch), $p->getStats()->getAgility(), -$p->requirePosition()->distanceTo($landing)];
        usort($kandidati, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int => $klic($b) <=> $klic($a));
        $bestPlayer = $kandidati[0] ?? null;

        if ($bestPlayer === null) {
            return [
                'state' => $state,
                'events' => [GameEvent::kickoffTableEvent($roll, 'High Kick', 'No player free of tackle zones to move under the ball')],
            ];
        }

        return [
            'state' => $state->withPlayer($bestPlayer->withPosition($landing)),
            'events' => [GameEvent::kickoffTableEvent($roll, 'High Kick', "Player {$bestPlayer->getName()} moved under the ball")],
        ];
    }

    /**
     * Cheering Fans (6), ř. 1309-1314: každý kouč D3 (+ FAME + roztleskávačky — engine nemá, 0); vyšší dostane přehoz
     * na poločas, při shodě OBA. OPRAVENO 10.11.2026 (P290) — bylo D6 a remíza bez účinku; parita s C++
     * kickoff_handler.cpp resolveRerollContest.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveCheering(GameState $state, int $roll): array
    {
        return $this->resolveRerollContest($state, $roll, 'Cheering Fans', false);
    }

    /**
     * Brilliant Coaching (8), ř. 1321-1326: jako Cheering Fans (D3 + FAME + asistenti), shoda = oba. P287: vyhozený
     * hlavní trenér −1 (ř. 1097-1099).
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveBrilliantCoaching(GameState $state, int $roll): array
    {
        return $this->resolveRerollContest($state, $roll, 'Brilliant Coaching', true);
    }

    /**
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveRerollContest(GameState $state, int $roll, string $name, bool $brilliantCoaching): array
    {
        $d3 = fn(TeamSide $side): int => intdiv($this->dice->rollD6() + 1, 2) + $this->fame($state, $side)
            - ($brilliantCoaching && $state->getTeamState($side)->isHeadCoachEjected() ? 1 : 0);
        $homeRoll = $d3(TeamSide::HOME);
        $awayRoll = $d3(TeamSide::AWAY);

        if ($homeRoll >= $awayRoll) {
            $team = $state->getHomeTeam();
            $state = $state->withHomeTeam($team->withRerolls($team->getRerolls() + 1));
        }
        if ($awayRoll >= $homeRoll) {
            $team = $state->getAwayTeam();
            $state = $state->withAwayTeam($team->withRerolls($team->getRerolls() + 1));
        }
        $effect = match (true) {
            $homeRoll > $awayRoll => "Home team gets +1 reroll ({$homeRoll} vs {$awayRoll})",
            $awayRoll > $homeRoll => "Away team gets +1 reroll ({$homeRoll} vs {$awayRoll})",
            default => "Tie ({$homeRoll} vs {$awayRoll}) — both teams get +1 reroll",
        };

        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, $name, $effect)],
        ];
    }

    /**
     * Changing Weather (7): Roll 2D6 for new weather.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveChangingWeather(GameState $state, int $roll): array
    {
        $oldWeather = $state->getWeather();
        $weatherRoll = $this->dice->rollD6() + $this->dice->rollD6();
        $newWeather = Weather::fromRoll($weatherRoll);
        $state = $state->withWeather($newWeather);

        $events = [
            GameEvent::kickoffTableEvent($roll, 'Changing Weather', "Weather changes from {$oldWeather->label()} to {$newWeather->label()}"),
            GameEvent::weatherChange($oldWeather->label(), $newWeather->label()),
        ];

        return ['state' => $state, 'events' => $events];
    }

    /**
     * Quick Snap! (9), ř. 1327-1333: „All of the players on the receiving team are allowed to move one square. This is a
     * free move and may be made into any adjacent empty square, ignoring tackle zones. It may be used to enter the
     * opposing half of the pitch.“ OPRAVENO 10. 12. 2026 (P357, převod C++ Ž6) -- dřív všichni o pole „dopředu“, i hráči
     * na lajně. Volba (AI i za člověka, jako C++): hráči mimo lajnu krok k místu dopadu (nejbližší napřed, ať si
     * nepřekážejí); lajna drží.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveQuickSnap(GameState $state, int $roll, TeamSide $receivingTeam, Position $landing): array
    {
        $lajna = $receivingTeam->lajna();
        $hraci = array_filter(
            $state->getPlayersOnPitch($receivingTeam),
            static fn(MatchPlayerDTO $p): bool => $p->getState() === PlayerState::STANDING && $p->requirePosition()->getX() !== $lajna,
        );
        usort($hraci, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int
            => $a->requirePosition()->distanceTo($landing) <=> $b->requirePosition()->distanceTo($landing));

        $movedCount = 0;
        foreach ($hraci as $hrac) {
            $odkud = $hrac->requirePosition();
            $kam = $odkud;
            foreach ($odkud->getAdjacentPositions() as $pole) {
                if ($state->getPlayerAtPosition($pole) === null && $pole->distanceTo($landing) < $kam->distanceTo($landing)) {
                    $kam = $pole;
                }
            }
            if ($kam->equals($odkud) === false) {
                $state = $state->withPlayer($state->requirePlayer($hrac->getId())->withPosition($kam));
                $movedCount++;
            }
        }

        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, 'Quick Snap!', "Receiving team moves {$movedCount} players one square towards the ball")],
        ];
    }

    /**
     * Blitz! (10), ř. 1334-1341: „The kicking team receives a free 'bonus' turn: however, players that are in an
     * enemy tackle zone at the beginning of this free turn may not perform an Action. The kicking team may use team
     * re-rolls during a Blitz. If any player suffers a turnover then the bonus turn ends immediately.“ Míč je ve vzduchu a dopadne
     * po bonusovém kole (`EndTurnHandler` → `dopadVykopu`); ukazatel kol se nehýbe. OPRAVENO 12. 12. 2026 (P358,
     * převod C++ Ž1 z 2. 10.) — dřív se kopající jen šoupli o pole dopředu.
     *
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveBlitz(GameState $state, int $roll, TeamSide $kickingTeam, Position $landing): array
    {
        $state = $state->withKickoffLanding($landing)
            ->withBall(BallState::offPitch())
            ->withActiveTeam($kickingTeam)
            ->withTeamState($kickingTeam, $state->getTeamState($kickingTeam)->resetForBonusTurn())
            ->resetPlayersForNewTurn($kickingTeam);
        $vZone = 0;
        foreach ($state->getPlayersOnPitch($kickingTeam) as $player) {
            if ($this->vZone($state, $player->requirePosition(), $kickingTeam) === true) {
                // OPRAVENO 13. 12. 2026 (review L7) — dřív jen `hasActed`; pohyb hlídá `hasMoved` (`canMove`), takže
                //   hráč v zóně směl jít. „may not perform an Action“ (ř. 1336-1338) zakazuje i pohyb.
                $state = $state->withPlayer($player->withHasActed(true)->withHasMoved(true));
                $vZone++;
            }
        }

        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, 'Blitz!', "Kicking team gets a free bonus turn ({$vZone} player(s) in enemy tackle zones may not act)")],
        ];
    }

    /**
     * Throw a Rock! (11). `rules_bb2016.txt` ř. 1342-1350: "Each coach rolls a D6 and adds
     * their FAME to the roll. The fans of the team that rolls higher are the ones that threw
     * the rock. In the case of a tie a rock is thrown at each team! Decide randomly which
     * player in the other team was hit (only players on the pitch are eligible) and roll for
     * the effects of the injury straight away. No Armour roll is required."
     *
     * OPRAVENO 09.10.2026 (review P186) -- do té doby dostaly kámen VŽDY oba týmy, jen
     * STOJÍCÍ hráč vybraný jednou D6 (sedmý a další nemohl být zasažen nikdy), a byl rovnou
     * omráčen bez hodu na zranění.
     *
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveThrowARock(GameState $state, int $roll, TeamSide $kickingTeam): array
    {
        // P321: + FAME (jen Fan Favourite, ř. 8107-8112)
        $home = $this->dice->rollD6() + $this->fame($state, TeamSide::HOME);
        $away = $this->dice->rollD6() + $this->fame($state, TeamSide::AWAY);

        $events = [];
        $results = [];
        foreach ([TeamSide::HOME, TeamSide::AWAY] as $targetSide) {
            // Kamen hazeji fanousci tymu s VYSSIM hodem na druhy tym; pri remize na oba.
            $ownRoll = $targetSide === TeamSide::HOME ? $home : $away;
            $otherRoll = $targetSide === TeamSide::HOME ? $away : $home;
            $targets = $state->getPlayersOnPitch($targetSide);
            if ($ownRoll > $otherRoll || $targets === []) {
                continue;
            }

            $victim = $this->randomPlayer($targets);
            $injResult = $this->injuryResolver->resolveInjuryOnly($victim, $this->dice);
            // Vykop neni kolo zadneho tymu: omraceny se otaci na konci PRVNIHO kola sveho
            //   tymu (r. 704-707), priznak "omracen v tomto kole" sem nepatri.
            $state = $state->withPlayer($injResult['player']->withStunnedThisTurn(false));
            $events = array_merge($events, $injResult['events']);
            $results[] = $victim->getName();
        }

        $effect = $results === [] ? 'No one was hit' : implode(' and ', $results) . ' hit by a rock from the crowd';

        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, 'Throw a Rock!', $effect), ...$events],
        ];
    }

    /**
     * Rovnomerny los hrace kostkami: dve D6 = cislo 0-35, hodnoty nad nejvyssi nasobek
     * poctu hracu se hazi znovu (jinak by prvni hraci v seznamu padali casteji).
     *
     * @param non-empty-list<MatchPlayerDTO> $players
     */
    private function randomPlayer(array $players): MatchPlayerDTO
    {
        $count = count($players);
        $limit = intdiv(36, $count) * $count;
        do {
            $index = ($this->dice->rollD6() - 1) * 6 + $this->dice->rollD6() - 1;
        } while ($index >= $limit);

        return $players[$index % $count];
    }

    /**
     * Pitch Invasion! (12), ř. 1351-1356: D6 (+ FAME, engine nevede = 0) za každého soupeřova hráče NA HŘIŠTI;
     * 6+ ⇒ Stunned, Ball & Chain ⇒ KO; 1 nikdy. Omráčený při výkopu se otočí na konci prvního kola svého týmu
     * (příznak `stunnedThisTurn` se nenastavuje, jako u Throw a Rock).
     * OPRAVENO 19.11.2026 (review P186; parita s C++ `kickoff_handler.cpp`, tam 02.10.) -- házelo se jen za
     *   stojící a Ball & Chain byl omráčen jako ostatní.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolvePitchInvasion(GameState $state, int $roll, TeamSide $kickingTeam): array
    {
        $stunnedCount = 0;

        // Both teams are affected
        foreach ([TeamSide::HOME, TeamSide::AWAY] as $side) {
            // P321: hází kouč SOUPEŘE a přičte svou FAME (ř. 1351-1355); „a roll of 1 before adding FAME will always
            //   have no effect“
            $fame = $this->fame($state, $side->opponent());
            foreach ($state->getPlayersOnPitch($side) as $player) {
                $invasionRoll = $this->dice->rollD6();
                if ($invasionRoll !== 1 && $invasionRoll + $fame >= 6) {
                    $state = $state->withPlayer($player->hasSkill(SkillName::BallAndChain)
                        ? $player->withState(PlayerState::KO)->withPosition(null)
                        : $player->withState(PlayerState::STUNNED));
                    $stunnedCount++;
                }
            }
        }

        $effect = $stunnedCount === 0
            ? 'Fans invade the pitch but no one is hurt'
            : "{$stunnedCount} player(s) stunned by pitch invasion";

        return [
            'state' => $state,
            'events' => [GameEvent::kickoffTableEvent($roll, 'Pitch Invasion!', $effect)],
        ];
    }

    /**
     * Touchback, ř. 280-282: „the receiving coach is awarded a 'touchback' and must give the ball to any player in his
     * team“. OPRAVENO 12. 12. 2026 (P360, převod C++ review #9 z 2. 10.) -- míč dostal hráč nejblíž středu poloviny
     * z VŠECH na hřišti, i ležící, omráčený nebo No Hands, který míč nést nesmí (ř. 8318-8320). Teď stojící s rukama;
     * volba (AI i za člověka, jako C++): přednostně Sure Hands, pak nejhlubší od lajny kopajících. Nikdo takový ⇒ míč
     * na zem doprostřed přijímající poloviny, leží-li tam hráč, odrazí se (ř. 857-858).
     * OPRAVENO 14. 12. 2026 (review 12. 12. M3, uživatel „1 ano“): komu míč dát, volí kouč přijímajících („the receiving
     * coach … must give the ball to any player“) — kouče-člověka se ptá (`touchback`, volba AI doporučená, „nedat“ nejde);
     * jediný kandidát ⇒ bez otázky.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function resolveTouchback(GameState $state, TeamSide $receivingTeam): array
    {
        $lajnaKopajicich = $receivingTeam->opponent()->lajna();
        $kandidati = array_filter(
            $state->getPlayersOnPitch($receivingTeam),
            static fn(MatchPlayerDTO $p): bool => $p->getState() === PlayerState::STANDING && $p->hasSkill(SkillName::NoHands) === false,
        );
        $klic = static fn(MatchPlayerDTO $p): array => [$p->hasSkill(SkillName::SureHands), abs($p->requirePosition()->getX() - $lajnaKopajicich)];
        usort($kandidati, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int => $klic($b) <=> $klic($a));
        $hrac = $kandidati[0] ?? null;
        if (count($kandidati) > 1) {
            $nabidka = array_map(static fn(MatchPlayerDTO $p): array => ['playerId' => $p->getId()], $kandidati);
            $volba = $this->coach->volba($receivingTeam, 'touchback', $nabidka, $nabidka[0], false, $state);
            $hrac = $state->requirePlayer(($volba ?? $nabidka[0])['playerId']);
        }

        if ($hrac === null) {
            $stred = new Position($receivingTeam === TeamSide::HOME ? 6 : 19, self::STRED_Y);
            $state = $state->withBall(BallState::onGround($stred));

            return $state->getPlayerAtPosition($stred) === null
                ? ['state' => $state, 'events' => []]
                : $this->ballResolver->resolveBounce($state, $stred);
        }

        return [
            'state' => $state->withBall(BallState::carried($hrac->requirePosition(), $hrac->getId())),
            'events' => [GameEvent::touchback($hrac->getId(), $state->getTeamState($receivingTeam)->getName())],
        ];
    }

    /**
     * Kick-Off Return (ř. 8249-8256, P359 převod C++ P122): hráč přijímajících, který NENÍ na lajně ani v soupeřově tackle
     * zóně, se posune až o 3 pole; jen jeden hráč za výkop; nesmí přejít do soupeřovy poloviny; do zóny soupeře vstoupit
     * smí, dál z ní ne. Kouče-člověka se ptá kdo a kam (uživatel 12. 12. 2026 „2 ano“, jako C++ P200 z 14. 10. —
     * „MAY use“); AI: nejbližší kandidát na nejlepší pole, jen když je lepší než stát (to se kouči i doporučí).
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function resolveKickOffReturn(GameState $state, Position $ballPos, TeamSide $receivingTeam): array
    {
        $lajna = $receivingTeam->lajna();
        $kandidati = [];
        foreach ($state->getPlayersOnPitch($receivingTeam) as $p) {
            if ($p->getState() !== PlayerState::STANDING || $p->smiPouzit(SkillName::KickOffReturn) === false
                || $p->requirePosition()->getX() === $lajna || $this->vZone($state, $p->requirePosition(), $receivingTeam) === true) {
                continue;
            }
            $pole = $this->kickOffReturnPole($state, $p, $ballPos);
            if ($pole !== []) {
                $kandidati[] = ['hrac' => $p, 'pole' => $pole];
            }
        }
        if ($kandidati === []) {
            return ['state' => $state, 'events' => []];
        }
        usort($kandidati, static fn(array $a, array $b): int
            => $a['hrac']->requirePosition()->distanceTo($ballPos) <=> $b['hrac']->requirePosition()->distanceTo($ballPos));

        $nej = $kandidati[0];
        $doporuceni = $this->korKlic($state, $nej['pole'][0], $ballPos, $receivingTeam) < $this->korKlic($state, $nej['hrac']->requirePosition(), $ballPos, $receivingTeam)
            ? ['playerId' => $nej['hrac']->getId(), 'x' => $nej['pole'][0]->getX(), 'y' => $nej['pole'][0]->getY()]
            : null;
        $nabidka = [];
        foreach ($kandidati as ['hrac' => $h, 'pole' => $pole]) {
            foreach ($pole as $q) {
                $nabidka[] = ['playerId' => $h->getId(), 'x' => $q->getX(), 'y' => $q->getY()];
            }
        }
        $volba = $this->coach->volba($receivingTeam, 'kick_off_return', $nabidka, $doporuceni, true, $state);
        if ($volba === null) {
            return ['state' => $state, 'events' => []];
        }

        $hrac = $state->requirePlayer($volba['playerId']);
        $kam = new Position($volba['x'], $volba['y']);

        return [
            'state' => $state->withPlayer($hrac->withPosition($kam)),
            'events' => [GameEvent::kickOffReturn($hrac->getId(), (string) $hrac->requirePosition(), (string) $kam)],
        ];
    }

    /**
     * Pole, kam hráč Kick-Off Returnem dojde (do šířky, nejvýš 3 kroky): volná, na hřišti, ve vlastní polovině
     * (ř. 8255-8256); do zóny soupeře vstoupit smí, dál z ní ne. Výchozí pole v zóně není (kandidáti), obsazené je jím
     * samým. Seřazená: blíž míči, pak mimo zóny; při shodě méně kroků (dřív nalezené). Jako C++ `kickoffReturnSquares`.
     *
     * @return list<Position>
     */
    private function kickOffReturnPole(GameState $state, MatchPlayerDTO $hrac, Position $ballPos): array
    {
        $strana = $hrac->getTeamSide();
        $videno = [];
        $okraj = [$hrac->requirePosition()];
        $nalezeno = [];
        for ($krok = 0; $krok < 3; $krok++) {
            $dalsi = [];
            foreach ($okraj as $pole) {
                if ($this->vZone($state, $pole, $strana) === true) {
                    continue;
                }
                foreach ($pole->getAdjacentPositions() as $q) {
                    if (in_array((string) $q, $videno, true) || $this->scatterCalc->isInReceivingHalf($q, $strana) === false
                        || $state->getPlayerAtPosition($q) !== null) {
                        continue;
                    }
                    $videno[] = (string) $q;
                    $dalsi[] = $q;
                    $nalezeno[] = $q;
                }
            }
            $okraj = $dalsi;
        }
        usort($nalezeno, fn(Position $a, Position $b): int => $this->korKlic($state, $a, $ballPos, $strana) <=> $this->korKlic($state, $b, $ballPos, $strana));

        return $nalezeno;
    }

    /** @return array{int, bool} vzdálenost k míči, pak v zóně soupeře (porovnání po složkách: blíž, pak mimo zónu) */
    private function korKlic(GameState $state, Position $q, Position $ballPos, TeamSide $strana): array
    {
        return [$q->distanceTo($ballPos), $this->vZone($state, $q, $strana)];
    }

    private function vZone(GameState $state, Position $pole, TeamSide $strana): bool
    {
        return $this->tzCalc->countTacklezones($state, $pole, $strana) > 0;
    }

    /** Hráč, který smí použít Kick (ř. 8205-8210): stojí na hřišti, ne v křídle ani na lajně; null = nikdo. */
    private function kopac(GameState $state, TeamSide $side): ?MatchPlayerDTO
    {
        foreach ($state->getPlayersOnPitch($side) as $player) {
            if ($player->hasSkill(SkillName::Kick) === false || $player->getState() !== PlayerState::STANDING) {
                continue;
            }

            // r. 8207-8210: ani v sirokem pasu, ani na lajne.
            $pos = $player->requirePosition();
            if ($pos->isInWideZone() === true) {
                continue;
            }
            if ($pos->getX() === $side->lajna()) {
                continue;
            }

            return $player;
        }
        return null;
    }

    /**
     * ⭐⭐⭐ PHP31 (14.09.2026): KAM SE KOPE.
     *
     * ⛔ Do dneska se kopalo na JEDNO natvrdo zadane pole bez ohledu na
     *   cokoli. Ukazalo se, ze to pole je nahodou spravne -- ale nikde
     *   nezduvodnene, a Kick se pri vyberu nepouzival vubec.
     *
     * ## (1) TVRDA PODMINKA: ZADNY TOUCHBACK Z ROZPTYLU (P407c: s Kick i z poryvu a jednoho odrazu; retez odrazu
     *   z obsazenych poli zbyva, ≈ 3·10⁻⁵ na vykop)
     * `rules_bb2016.txt` r. 280-282: "If the ball scatters or bounces off
     * the pitch **or into the kicking team's half**, the receiving coach is
     * awarded a 'touchback'". ⇒ Cil musi byt od okraje hriste i od pulici
     * cary dal, nez kam az muze mic odskakat.
     *
     * Rozptyl je D6 poli, se skillem `Kick` polovina zaokrouhlena dolu,
     * tedy nejvys 3 (r. 8211-8213). ⇒ **Bezpecne pasmo:**
     *   bez Kick (<=6): x je JEDINE pole (6 resp. 19), y 6..8
     *   s Kick  (<=3): x 3..9 (resp. 16..22), y 3..11  => 63 poli (do P407c)
     *   P407c (23. 12. 2026): s Kick navíc poryv (+1) a odraz (+1) ⇒ okraj 5: x 5..7 (resp. 18..20); zbývá jen řetěz
     *   odrazů z obsazených polí (≈ 3·10⁻⁵ na výkop, kontrola P407c)
     * ⭐ Bez Kicku tedy zadna volba neexistuje. **Kick tu volbu teprve
     *   otevira** -- a o to presne slo v zadani.
     *
     * ## (2) VOLBA UVNITR PASMA: HLUBOKO, NEBO KRATKO
     * Doktrina (bbtactics.com/kick): **hluboko proti POMALYM tymum**, ktere
     * stavi klec -- ztizi jim to sebrani mice a donuti je stavet klec hloub
     * nebo riskovat prihravku. **Kratko k lajne proti RYCHLYM prihravkovym
     * tymum** -- donuti je na vic hodu, nez dostanou mic dozadu k throwerovi,
     * a kdyz zvednuti nevyjde, nasi pomali hraci jsou bliz.
     *
     * ⚠️ PRAH JE HERNI ROZHODNUTI, NE MERENI. Prumerne MA rosteru:
     *   trpaslik 4,38 | ork 5,00 || clovek 6,33 | wood elf 6,95 | skaven 7,40
     * Nejvetsi mezera je mezi orkem a clovekem, proto 6,0. **Zmenit se smi
     * jedinym cislem nize.**
     */
    private const float RYCHLY_TYM_MA = 6.0;

    /** Prostřední řada hřiště (y 0-14) — cíl výkopu i touchback bez nositele. */
    private const int STRED_Y = 7;

    /**
     * Pole, kam kopající míč umístí. P376 (uživatel 15. 12. 2026 „2 ano“): ř. 261-264 „the coach of the kicking team places
     * the ball in any square in the opponent's half of the pitch, including the opponent's End Zone“ — dřív pole volil
     * engine i za kouče-člověka. Kouč dostane otázku `kick_target` (všechna pole půlky přijímajících, doporučení =
     * `chooseKickTarget`), odmítnout nejde; AI dál volí `chooseKickTarget`. C++ `KICK_TARGET` / `setManualKickTarget`.
     */
    public function cilVykopu(GameState $state, TeamSide $kopajici, Position $navrh): Position
    {
        [$lo, $hi] = $kopajici->opponent() === TeamSide::HOME ? [0, 12] : [13, 25];
        $pole = [];
        for ($x = $lo; $x <= $hi; ++$x) {
            for ($y = 0; $y < Position::PITCH_HEIGHT; ++$y) {
                $pole[] = ['x' => $x, 'y' => $y];
            }
        }
        $v = $this->coach->volba($kopajici, 'kick_target', $pole, ['x' => $navrh->getX(), 'y' => $navrh->getY()], false, $state);

        return $v === null ? $navrh : new Position($v['x'], $v['y']);
    }

    public function chooseKickTarget(GameState $state, TeamSide $receivingTeam): Position
    {
        $kickingTeam = $receivingTeam->opponent();
        // P407c (T5.13c, uživatel 24.08.: „kopat tak, ať není touchback“): s Kick rozptyl nejvýš 3 + poryv Changing Weather 1
        //   + odraz 1 ⇒ okraj 5 (dřív 3: po rozptylu 3 a odrazu ven touchback); zbývá řetěz odrazů (≈ 3·10⁻⁵). Bez Kick dál 6.
        //   C++ resolveKickoff totéž.
        $rozptyl = $this->kopac($state, $kickingTeam) !== null ? 5 : 6;

        // Pulka prijimajiciho tymu. HOME brani x 0..12, AWAY x 13..25.
        [$lo, $hi] = $receivingTeam === TeamSide::HOME ? [0, 12] : [13, 25];

        $xOd = $lo + $rozptyl;
        $xDo = $hi - $rozptyl;
        $y = self::STRED_Y;

        // Rychlost prijimajiciho tymu rozhoduje hloubku.
        $hraci = $state->getPlayersOnPitch($receivingTeam);
        $prumerneMa = $hraci === []
            ? 0.0
            : array_sum(array_map(static fn($p) => $p->getStats()->getMovement(), $hraci)) / count($hraci);

        $rychly = $prumerneMa >= self::RYCHLY_TYM_MA;

        // "Hluboko" = k JEJICH koncove zone, "kratko" = k lajne.
        // HOME brani x 0..12, takze jeho koncova zona je x=0 => hluboko je MALE x.
        if ($receivingTeam === TeamSide::HOME) {
            $x = $rychly ? $xDo : $xOd;
        } else {
            $x = $rychly ? $xOd : $xDo;
        }

        return new Position($x, $y);
    }

    /**
     * FAME (ř. 1228-1236). Fanoušky a jejich počet engine nevede ⇒ základ 0; P321 — Fan Favourite (ř. 8107-8112):
     * „for each player with Fan Favourite on the pitch your team receives an additional +1 FAME modifier for any
     * Kick-Off table results, but not for the Winnings roll“.
     */
    private function fame(GameState $state, TeamSide $side): int
    {
        $fame = 0;
        foreach ($state->getPlayersOnPitch($side) as $player) {
            if ($player->hasSkill(SkillName::FanFavourite) === true) {
                $fame++;
            }
        }

        return $fame;
    }

}
