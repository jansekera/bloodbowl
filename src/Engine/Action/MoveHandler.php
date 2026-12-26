<?php

declare(strict_types=1);

namespace App\Engine\Action;

use App\Enum\RollType;
use App\ValueObject\Raw;
use App\DTO\ActionResult;
use App\DTO\BallState;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\ValueObject\Position;
use App\Engine\BallResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\Coach;
use App\Engine\ThrowReroll;
use App\Engine\GfiRoll;
use App\Engine\Pathfinder;
use App\Engine\InjuryResolver;
use App\Engine\TacklezoneCalculator;

final class MoveHandler implements ActionHandlerInterface
{
    public function __construct(
        private readonly DiceRollerInterface $dice,
        private readonly TacklezoneCalculator $tzCalc,
        private readonly Pathfinder $pathfinder,
        private readonly BallResolver $ballResolver,
        // Povinny (review P186, L7): dokud byl `?InjuryResolver = null`, `knockDownAt` bez
        //   nej tise vynechal hod na brneni a zraneni (r. 498-499, 1702-1703).
        private readonly InjuryResolver $injuryResolver,
        // P294 review nález 5: kouč-člověk (strany + odpovědi z přehrání) z ActionResolveru; výchozí = nikdo (testy)
        private readonly Coach $coach = new Coach(),
    ) {}


    /**
     * Hrac byl SRAZEN (Knocked Down) pri pohybu -- neuspesny dodge, GFI nebo leap.
     *
     * PRAVIDLA r. 496-500: "...then the player is Knocked Down in the square he
     * was dodging to AND A ROLL MUST BE MADE TO SEE IF HE WAS INJURED (See Knock
     * Downs & Injuries). If the player is Knocked Down then his team suffers a
     * turnover and their turn ends immediately."
     *
     * VADA PHP27 (nalezena 11.09.2026): do te doby se tady hazelo POUZE na dodge/GFI
     * a hrac si lehl BEZ hodu na brneni a bez zraneni -- `MoveHandler` dokonce
     * `InjuryResolver` vubec nedostaval (`ActionResolver.php:73`). Uzivatel:
     * "po turnover se samozrejme musi vyhodnotit brneni a tak."
     *
     * Poradi je stejne jako v `BlockHandler`: nejdriv zraneni, teprve pak mic.
     *
     * OPRAVENO 08.10.2026 (audit parity, nalezy 4a a 4b):
     *   4a -- po neuspesnem uhybu zustaval hrac lezet na VYCHOZIM poli (u GFI a Leapu
     *         se `withPosition($to)` delalo, u uhybu chybelo). Pravidla r. 497-498:
     *         "Knocked Down in the square he was dodging to"; GFI r. 1702-1703: "in the
     *         square that they moved to"; Leap r. 8280-8281: "in the square that he was
     *         leaping to".
     *   4b -- `RerollHandler` (pad po dialogu prehozu) mel vlastni kopii padu BEZ hodu na
     *         brneni a zraneni (r. 498-499, 1703).
     *   Proto je pad pri pohybu JEDNA funkce: polozi hrace na pole `$pole`, hodi brneni
     *   a zraneni a pusti mic. Volaji ji vsechny tri pady zde (dialog `RerollHandler` smazan P294 5f).
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    public function knockDownAt(
        GameState $state,
        MatchPlayerDTO $player,
        Position $pole,
        array $events,
    ): array {
        $fallenPlayer = $player
            ->withState(PlayerState::PRONE)
            ->withPosition($pole)
            ->withHasMoved(true)
            ->withHasActed(true)
            ->withMovementRemaining(0);
        $state = $state->withPlayer($fallenPlayer);

        // Nosic pousti mic "in the square where they fall" (r. 678-679) -- mic se s nim
        //   presouva na pole padu driv, nez ho zraneni pripadne odnese ze hriste.
        $wasBallCarrier = $state->getBall()->getCarrierId() === $fallenPlayer->getId();
        if ($wasBallCarrier === true) {
            $state = $state->withBall(BallState::carried($pole, $fallenPlayer->getId()));
        }

        $injResult = $this->injuryResolver->resolve($fallenPlayer, $this->dice);
        $fallenPlayer = $injResult['player'];
        $state = $state->withPlayer($fallenPlayer);
        $events = array_merge($events, $injResult['events']);

        if ($wasBallCarrier === true) {
            [$state, $events] = $this->ballResolver->handleBallOnPlayerDown($state, $fallenPlayer, $events);
        } else {
            // Spadl na pole, kde lezi volny mic (sel si pro nej a neuhnul / nedobehl):
            //   mic odskoci (r. 896-900) -- i kdyz hrace zraneni vzapeti odnese ze hriste.
            [$state, $events] = $this->ballResolver->bounceLooseBallUnderPlayer($state, $pole, $events);
        }

        return [$state, $events];
    }

    /**
     * @param array<string, mixed> $params
     */
    public function resolve(GameState $state, array $params): ActionResult
    {
        $playerId = Raw::int($params, 'playerId');
        $targetX = Raw::int($params, 'x');
        $targetY = Raw::int($params, 'y');
        $destination = new Position($targetX, $targetY);
        $partial = (bool) ($params['partial'] ?? false);

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            throw new \InvalidArgumentException("Player {$playerId} not found");
        }

        // Pohyb (i pouhé vstání) začal: od teď platí zákazy "may not move" -- akce Block
        //   (`rules_bb2016.txt` ř. 674-676), hod bombou (ř. 7953-7954). Nastavuje se HNED,
        //   ne až s `hasMoved` na konci: pohyb přerušený dialogem přehozu se neukončí.
        $player = $player->withMovedThisTurn(true);
        $state = $state->withPlayer($player);

        $events = [];

        // Handle PRONE player stand-up
        if ($player->getState() === PlayerState::PRONE) {
            $standUpResult = $this->resolveStandUp($state, $player, (bool) ($params['aiNeprehazujeVstani'] ?? false));
            $events = array_merge($events, $standUpResult['events']);
            $state = $standUpResult['state'];

            if ($standUpResult['success'] === false) {
                // Failed stand-up: player stays prone, action done (not a turnover)
                return ActionResult::success($state, $events);
            }

            $player = $state->getPlayer($playerId);
            if ($player === null) {
                throw new \InvalidArgumentException("Player {$playerId} not found after stand-up");
            }

            // Stand in place only. Zakořeněný (Take Root při ohlášení pohybu) jen vstane a zůstane: MA 0 a „may not
            //   Go For It“ (ř. 8575-8584). Dřív hledal cestu a akce spadla na „No valid path“ (P182 zbytky, 19.11.).
            if ($player->isRooted() || ($player->getPosition() !== null && $player->getPosition()->equals($destination))) {
                return ActionResult::success($this->ukoncitKrok($state, $player, $partial), $events);
            }
        }

        $path = $this->pathfinder->findPathTo($state, $player, $destination);
        if ($path === null) {
            throw new \InvalidArgumentException("No valid path to ({$targetX},{$targetY})");
        }

        $currentState = $state;
        $currentPlayer = $player;


        foreach ($path->getSteps() as $step) {
            $from = $currentPlayer->getPosition();
            $to = $step->getPosition();

            // Leap (ř. 8264-8277). OPRAVENO 10.11.2026 (P277, audit goblinů; parita s C++ move_handler.cpp resolveLeap):
            //   dřív bez GFI, bez Tentacles / Shadowing, bez přehozu, zóny u cíle v hodu a skok jen v rámci jedné cesty.
            if ($step->isLeap() === true) {
                // Tentacles platí, když soupeř „attempts to dodge OR LEAP out of any of his tackle zones“ (ř. 8586-8587)
                if ($from !== null && $this->chapadlaDrzi($currentState, $currentPlayer, $from, $events)) {
                    return ActionResult::success($currentState->withPlayer($currentPlayer->withHasMoved(true)), $events);
                }
                $currentPlayer = $currentPlayer->withLeapUsedThisTurn(true);
                $currentState = $currentState->withPlayer($currentPlayer);
                // skok stojí 2 pole; každé pole nad zbylý pohyb = jeden GFI (ř. 1701)
                $gfiSkoku = max(0, min(2, 2 - max(0, $currentPlayer->getMovementRemaining())));

                $leapTarget = Pathfinder::cilSkoku($currentPlayer);
                $roll = $this->dice->rollD6();
                $success = $roll >= $leapTarget;
                $events[] = GameEvent::leap($playerId, $leapTarget, $roll, $success);
                if ($success === false) {
                    // P294 krok 5c: Pro → týmový přehoz (ř. 929-931); kouče-člověka se zeptá přehráním (dřív dialog P289)
                    $success = $this->prehoz(
                        $currentState,
                        $currentPlayer,
                        RollType::LEAP,
                        $leapTarget,
                        $roll,
                        $to,
                        $events,
                        static fn(int $r, bool $ok) => GameEvent::leap($playerId, $leapTarget, $r, $ok),
                    );
                }
                if ($success === false) {
                    return $this->skokSelhal($currentState, $currentPlayer, $to, $events);
                }
                $konec = $this->dokoncitSkok($currentState, $currentPlayer, $from, $to, $gfiSkoku, $events);
                if ($konec !== null) {
                    return $konec;
                }

                continue; // skip normal dodge/GFI for this step
            }

            // Úhyb ze zóny (Tentacles, hod, přehozy, Diving Tackle, Shadowing) — jedno místo i pro Pass Block (P363)
            if ($step->requiresDodge() === true && $from !== null) {
                $uhyb = $this->uhyb($currentState, $currentPlayer, $from, $to, $events, true);
                if ($uhyb === 'drzi') {
                    // Movement ends, NOT a turnover
                    return ActionResult::success($currentState->withPlayer($currentPlayer->withHasMoved(true)), $events);
                }
                if ($uhyb === 'padl') {
                    $events[] = GameEvent::playerFell($playerId);
                    $events[] = GameEvent::turnover('Failed dodge');
                    // Pada na poli, KAM uhybal (r. 497-498) -- viz `knockDownAt`.
                    [$currentState, $events] = $this->knockDownAt($currentState, $currentPlayer, $to, $events);

                    return ActionResult::turnover($currentState, $events);
                }
            }

            // GFI roll
            if ($step->isGfi() === true) {
                // Sure Feet 1× za kolo (ř. 8540-8541), po něm nic (ř. 926), jinak Pro → týmový přehoz: `GfiRoll`
                $success = GfiRoll::hodit($this->dice, $this->coach, $currentState, $currentPlayer, RollType::GFI, $to, $events);

                if ($success === false) {
                    // Failed GFI - player falls, turnover
                    $events[] = GameEvent::playerFell($playerId);
                    $events[] = GameEvent::turnover('Failed Going For It');

                    // Pada na poli, kam dosel (r. 1702-1703) -- viz `knockDownAt`.
                    [$currentState, $events] = $this->knockDownAt($currentState, $currentPlayer, $to, $events);

                    return ActionResult::turnover(
                        $currentState,
                        $events,
                    );
                }
            }

            // Move succeeded for this step
            $fromStr = $from !== null ? (string) $from : '?';
            $events[] = GameEvent::playerMove($playerId, $fromStr, (string) $to);

            $currentPlayer = $currentPlayer
                ->withPosition($to)
                ->withMovementRemaining($currentPlayer->getMovementRemaining() - 1);
            $currentState = $currentState->withPlayer($currentPlayer);

            // Move ball with carrier
            if ($currentState->getBall()->getCarrierId() === $playerId) {
                $currentState = $currentState->withBall(BallState::carried($to, $playerId));
            }

            // Check if player moved onto a loose ball
            $konec = $this->zvednoutNaPoli($currentState, $currentPlayer, $to, $events);
            if ($konec !== null) {
                return $konec;
            }
        }

        return ActionResult::success($this->ukoncitKrok($currentState, $currentPlayer, $partial), $events);
    }

    /**
     * Úhyb ze soupeřových zón při kroku `$from` → `$to` (ř. 489-500): Tentacles (ř. 8586-8595 — „drzi“: pohyb končí na
     * `$from`, bez turnoveru), hod s modifikátory, Dodge (1× za kolo, ne proti Tackle), Pro / týmový přehoz, Diving
     * Tackle a Shadowing po úspěchu. „padl“ = hráč je srážen na `$to` — pád (`knockDownAt`) a turnover řeší volající.
     * Vyčleněno 12. 12. 2026 z `resolve` pro Pass Block (P363, ř. 8354-8356 „does have to dodge“).
     *
     * @param list<GameEvent> $events
     * @param bool $tymovyPrehoz smí týmový přehoz — jen ve vlastním tahu (ř. 929-933)
     * @return 'ok'|'drzi'|'padl'
     */
    public function uhyb(GameState &$state, MatchPlayerDTO &$hrac, Position $from, Position $to, array &$events, bool $tymovyPrehoz): string
    {
        $hracId = $hrac->getId();
        // Tentacles před úhybem. ⛔ P85 (30.09.2026), vzor C++ f17802d1 (`rules_bb2016.txt` r. 8588-8595): "The
        //   opposing player rolls 2D6 adding their own player's ST and subtracting the Tentacles player's ST ... 5 or
        //   less = held firm" a "only ONE of the opposing players may attempt to grab him" — zkouší nejsilnější.
        if ($this->chapadlaDrzi($state, $hrac, $from, $events) === true) {
            return 'drzi';
        }

        // ⛔ OPRAVA 21.09.2026 (`rules_bb2016.txt` r. 7988-7991): Break Tackle je 1x za kolo, takze cil uhybu se
        //   pocita ze SOUCASNEHO stavu hrace, ne predpocitany z cesty.
        // OPRAVENO 14. 12. 2026 (uživatel „bb nachystej všech 5 bodů … jako volitelné“): Break Tackle je volba (ř. 7987-7991
        //   „MAY use his Strength … only be used once per turn“) — dřív na první úhyb, kde ST > AG, vždy.
        // OPRAVENO 15. 12. 2026 (uživatel „break tackle … can be used after dodge roll is done“): volba až PO hodu (i po
        //   přehozu), jen když hod obrátí (`volbyPoHodu`); AI použije, kouč dostane otázku `break_tackle`. C++ `DodgeChoices`.
        // OPRAVENO 14. 12. 2026 (review 12. 12. L8, uživatel „3 přidej dotaz taky“) — Diving Tackle bral −2 vždy a skokan
        //   si lehl jen po úspěchu, na svém poli. Ř. 8072-8085: „MAY use this skill AFTER an opposing player attempts to
        //   dodge“, „Placed Prone in the square VACATED by the dodging player“ (oba výsledky), „may be used on a re-rolled
        //   dodge if not declared for use on the first Dodge roll“ ⇒ hod napřed proti cíli bez skoku, pak volba
        //   (`skok`); vyhlášený skok platí i pro přehoz.
        // Cíle [bez BT bez skoku, bez BT se skokem, s BT bez skoku, s BT se skokem] — spočtené před spotřebou BT.
        $cile = [
            $this->tzCalc->calculateDodgeTarget($state, $hrac, $to, $from, false, false),
            $this->tzCalc->calculateDodgeTarget($state, $hrac, $to, $from, true, false),
            $this->tzCalc->calculateDodgeTarget($state, $hrac, $to, $from, false, true),
            $this->tzCalc->calculateDodgeTarget($state, $hrac, $to, $from, true, true),
        ];
        $btSmi = $this->tzCalc->breakTackleAvailable($hrac);
        $btPouzit = false;
        $skokan = null;

        $roll = $this->dice->rollD6();
        $target = $this->volbyPoHodu($state, $hrac, $from, $roll, $cile, $btSmi, $btPouzit, $skokan);
        $success = $roll >= $target;
        $events[] = GameEvent::dodgeAttempt($hracId, $target, $roll, $success);

        if ($success === false) {
            // Dodge přehoz — ne proti Tackle. ⛔ OPRAVA 21.09.2026 (`rules_bb2016.txt` r. 960-962, 8089-8090): "the
            //   player may only re-roll one failed Dodge roll per turn".
            $skillRerollUsed = false;
            if ($hrac->hasSkill(SkillName::Dodge) && $hrac->isDodgeUsedThisTurn() === false) {
                if (self::tackleRusiDodge($this->tzCalc, $state, $hrac, $from) === false) {
                    $skillRerollUsed = true;
                    $hrac = $hrac->withDodgeUsedThisTurn(true);
                    $state = $state->withPlayer($hrac);
                    $roll = $this->dice->rollD6();
                    $target = $this->volbyPoHodu($state, $hrac, $from, $roll, $cile, $btSmi, $btPouzit, $skokan);
                    $success = $roll >= $target;
                    $events[] = GameEvent::rerollUsed($hracId, 'Dodge');
                    $events[] = GameEvent::dodgeAttempt($hracId, $target, $roll, $success);
                }
            }

            // P294 krok 5b: Pro → týmový přehoz (Loner) jedním žebříčkem; kouče-člověka se zeptá přehráním. ⛔ 18.09.2026:
            //   r. 926 — po Dodge přehozu už ani Pro, ani týmový (jedna kostka nejvýš jednou).
            if ($success === false && $skillRerollUsed === false) {
                $prehozeno = null;
                $this->prehoz(
                    $state,
                    $hrac,
                    RollType::DODGE,
                    $target,
                    $roll,
                    $to,
                    $events,
                    static function (int $r, bool $ok) use ($hracId, $target, &$prehozeno): GameEvent {
                        $prehozeno = $r;

                        return GameEvent::dodgeAttempt($hracId, $target, $r, $ok);
                    },
                    $tymovyPrehoz,
                );
                // jen po skutečném přehozu: volby po hodu (Break Tackle, skok) na nový hod — odmítnutý Break Tackle se
                //   na týž hod podruhé neptá
                if ($prehozeno !== null) {
                    $target = $this->volbyPoHodu($state, $hrac, $from, $prehozeno, $cile, $btSmi, $btPouzit, $skokan);
                    $success = $prehozeno >= $target;
                }
            }
        }
        // Skokan si lehne do opuštěného pole „once the dodge is resolved but before any armour roll“ (ř. 8083-8085)
        if ($skokan !== null) {
            $this->skokanLehne($state, $hrac, $skokan, $from, $to, $events);
        }
        if ($success === false) {
            return 'padl';
        }

        // Shadowing: soupeř může po úspěšném úhybu následovat
        $state = $this->stin($state, $hrac, $from, $events);

        return 'ok';
    }

    /**
     * Konec pohybu k cíli. P296 (11.11.2026): dílčí krok kouče (`partial`) pohyb neukončí — hráč smí táhnout dál
     * jako táž akce (`GameState::openMovePlayerId`); aktivace se uzavře, až jedná jiný hráč nebo skončí kolo
     * (`rules_bb2016.txt` ř. 423-429, `ActionResolver::resolveAkce`). Jinak je pohyb ukončen (i pokračování P81).
     */
    private function ukoncitKrok(GameState $state, MatchPlayerDTO $hrac, bool $partial): GameState
    {
        // dílčí krok: pohyb zůstává otevřený (aktivní hráč bez `hasMoved`, `GameState::openMovePlayerId`)
        return $state->withPlayer($partial ? $hrac : $hrac->withHasMoved(true));
    }

    /**
     * Volby po hodu úhybu (uživatel 15. 12. 2026; parita s C++ `considerDodgeChoices`): Break Tackle úhybajícího (jen když
     * hod se Sílou projde a bez ní ne; 1× za kolo, ř. 7987-7991), skok soupeře (Diving Tackle, `skok`), znovu Break
     * Tackle (skok ho mohl teprve zachránit). Vrací cíl, který pak platí.
     *
     * @param array{int, int, int, int} $cile [bez BT, bez BT se skokem, s BT, s BT se skokem]
     */
    private function volbyPoHodu(
        GameState &$state,
        MatchPlayerDTO &$hrac,
        Position $from,
        int $hod,
        array $cile,
        bool $btSmi,
        bool &$btPouzit,
        ?MatchPlayerDTO &$skokan,
    ): int {
        $this->breakTackleVolba($state, $hrac, $hod, $cile, $btSmi, $btPouzit, $skokan !== null);
        if ($skokan === null) {
            $skokan = $this->skok($state, $hrac, $from, $hod, $cile[$btPouzit ? 2 : 0], $cile[$btPouzit ? 3 : 1]);
            if ($skokan !== null) {   // skok hod právě obrátil ⇒ Break Tackle znovu (dřív by nepomohl, ptá se poprvé)
                $this->breakTackleVolba($state, $hrac, $hod, $cile, $btSmi, $btPouzit, true);
            }
        }

        return $cile[($btPouzit ? 2 : 0) + ($skokan !== null ? 1 : 0)];
    }

    /** @param array{int, int, int, int} $cile */
    private function breakTackleVolba(GameState &$state, MatchPlayerDTO &$hrac, int $hod, array $cile, bool $btSmi, bool &$btPouzit, bool $seSkokem): void
    {
        $bez = $cile[$seSkokem ? 1 : 0];
        $s = $cile[$seSkokem ? 3 : 2];
        if ($btSmi === false || $btPouzit || $hod >= $bez || $hod < $s) {
            return;
        }
        $id = $hrac->getId();
        if ($this->coach->volba($hrac->getTeamSide(), 'break_tackle', [['playerId' => $id]], ['playerId' => $id], true, $state) === null) {
            return;
        }
        $btPouzit = true;
        $hrac = $hrac->withBreakTackleUsedThisTurn(true);
        $state = $state->withPlayer($hrac);
    }

    /**
     * Diving Tackle po hodu úhybu (ř. 8072-8081): má smysl jen, když hod projde bez skoku a se skokem ne. Volí kouč
     * soupeře úhybajícího (otázka `diving_tackle`, smí odmítnout; víc skokanů ⇒ který, použít smí jen jeden); AI skočí
     * vždy, když skok úhyb obrátí. Vrací skokana, nebo null.
     */
    private function skok(GameState $state, MatchPlayerDTO $hrac, Position $from, int $hod, int $cil, int $sSkokem): ?MatchPlayerDTO
    {
        if ($hod < $cil || $hod >= $sSkokem) {
            return null;
        }
        $nabidka = array_map(static fn(MatchPlayerDTO $p): array => ['playerId' => $p->getId()], $this->tzCalc->skokani($state, $hrac, $from));
        if ($nabidka === []) {
            return null;
        }
        $volba = $this->coach->volba($hrac->getTeamSide()->opponent(), 'diving_tackle', $nabidka, $nabidka[0], true, $state);

        return $volba === null ? null : $state->requirePlayer($volba['playerId']);
    }

    /**
     * Skokan Diving Tackle ležící v poli, které úhybající opustil (ř. 8074-8075, 8083-8085), bez zbroje; úhybající už
     * je na cílovém poli (pád i úspěch). Nesl-li skokan míč, odrazí se.
     *
     * @param list<GameEvent> $events
     */
    private function skokanLehne(GameState &$state, MatchPlayerDTO &$hrac, MatchPlayerDTO $skokan, Position $from, Position $to, array &$events): void
    {
        $hrac = $hrac->withPosition($to);
        $state = $state->withPlayer($hrac);
        if ($state->getBall()->getCarrierId() === $hrac->getId()) {
            $state = $state->withBall(BallState::carried($to, $hrac->getId()));
        }
        $lezi = $skokan->withPosition($from)->withState(PlayerState::PRONE);
        $state = $state->withPlayer($lezi);
        $events[] = GameEvent::divingTackle($lezi->getId());
        [$state, $events] = $this->ballResolver->handleBallOnPlayerDown($state, $lezi, $events);
    }

    /**
     * Soupeř s Tentacles, který zkusí hráče odcházejícího z `$from` chytit, nebo `null`. Zkusit smí jen jeden
     * (ř. 8592-8595, volí kouč soupeře) — zkouší nejsilnější. Jedno místo pro hod (`chapadlaDrzi`) i odhad AI
     * (kontrola P389 č. 5, M1: odhad blitzu do pruhu klece Tentacles nepočítal).
     */
    public static function chapadlak(TacklezoneCalculator $tz, GameState $state, MatchPlayerDTO $hrac, Position $from): ?MatchPlayerDTO
    {
        $grabber = null;
        foreach ($tz->getMarkingPlayers($state, $from, $hrac->getTeamSide()) as $marker) {
            if ($marker->hasSkill(SkillName::Tentacles)
                && ($grabber === null || $marker->getStats()->getStrength() > $grabber->getStats()->getStrength())) {
                $grabber = $marker;
            }
        }

        return $grabber;
    }

    /**
     * Šance (0-1), že hráč z `$from` chapadlům unikne: 2D6 + ST hráče − ST chapadláka, 5 a míň = drží (ř. 8588-8591).
     */
    public static function sanceUnikuChapadlum(TacklezoneCalculator $tz, GameState $state, MatchPlayerDTO $hrac, Position $from): float
    {
        $grabber = self::chapadlak($tz, $state, $hrac, $from);
        if ($grabber === null) {
            return 1.0;
        }
        $potreba = 6 - $hrac->getStats()->getStrength() + $grabber->getStats()->getStrength();
        $cest = 0;
        for ($a = 1; $a <= 6; ++$a) {
            for ($b = 1; $b <= 6; ++$b) {
                $cest += $a + $b >= $potreba ? 1 : 0;
            }
        }

        return $cest / 36;
    }

    /** Soupeř s Tackle u `$from` ruší přehoz úhybu z Dodge (ř. 8566-8571). */
    public static function tackleRusiDodge(TacklezoneCalculator $tz, GameState $state, MatchPlayerDTO $hrac, Position $from): bool
    {
        foreach ($tz->getMarkingPlayers($state, $from, $hrac->getTeamSide()) as $marker) {
            if ($marker->hasSkill(SkillName::Tackle) === true) {
                return true;
            }
        }

        return false;
    }

    /**
     * Tentacles (`rules_bb2016.txt` ř. 8586-8595): úhyb nebo skok z jeho zóny; 2D6 + ST soupeře − ST chapadláře,
     * 5 a míň = drží (pohyb končí, ne turnover). Z víc chapadlářů zkouší nejsilnější. Vrací true = drží.
     *
     * @param list<GameEvent> $events
     */
    private function chapadlaDrzi(GameState $state, MatchPlayerDTO $hrac, Position $from, array &$events): bool
    {
        $grabber = self::chapadlak($this->tzCalc, $state, $hrac, $from);
        if ($grabber === null) {
            return false;
        }
        $roll = $this->dice->rollD6() + $this->dice->rollD6();
        $total = $roll + $hrac->getStats()->getStrength() - $grabber->getStats()->getStrength();
        $escaped = $total > 5;
        $events[] = GameEvent::tentacles($hrac->getId(), $grabber->getId(), $roll, $total, $escaped);
        return $escaped === false;
    }

    /**
     * Shadowing (ř. 8456-8464): po opuštění zóny ze `$from` jeden soupeř se Shadowing hodí 2D6 + MA hráče − své MA,
     * 7 a míň = následuje na `$from`. P85 (30.09.2026), vzor C++ f17802d1.
     *
     * @param list<GameEvent> $events
     */
    private function stin(GameState $state, MatchPlayerDTO $hrac, Position $from, array &$events): GameState
    {
        // OPRAVENO 14. 12. 2026 (uživatel „bb nachystej všech 5 bodů … jako volitelné“): Shadowing je volba (ř. 8455-8469
        //   „MAY use this skill“, „MAY move into the square vacated“, „only one of the opposing players may attempt“) —
        //   dřív zkoušel první nalezený a vždy vstoupil. Kouč stínujících volí, kdo zkusí (jen když jich je víc; AI
        //   nejvyšší MA = nejlepší šance), a po úspěšném hodu, zda vstoupí (AI ano). C++ `checkShadowing` totéž.
        $kandidati = array_values(array_filter(
            $this->tzCalc->getMarkingPlayers($state, $from, $hrac->getTeamSide()),
            static fn(MatchPlayerDTO $p): bool => $p->smiPouzit(SkillName::Shadowing),
        ));
        if ($kandidati === []) {
            return $state;
        }
        usort($kandidati, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int => $b->getStats()->getMovement() <=> $a->getStats()->getMovement());
        $strana = $hrac->getTeamSide()->opponent();
        $marker = $kandidati[0];
        if (count($kandidati) > 1) {
            $nabidka = array_map(static fn(MatchPlayerDTO $p): array => ['playerId' => $p->getId()], $kandidati);
            $volba = $this->coach->volba($strana, 'shadowing_kdo', $nabidka, $nabidka[0], true, $state);
            if ($volba === null) {
                return $state;
            }
            $marker = $state->requirePlayer($volba['playerId']);
        }
        $shadowRoll = $this->dice->rollD6() + $this->dice->rollD6();
        $followed = ($shadowRoll + $hrac->getStats()->getMovement() - $marker->getStats()->getMovement()) <= 7;
        $events[] = GameEvent::shadowing($marker->getId(), $hrac->getId(), $shadowRoll, $followed);
        // OPRAVENO 14. 12. 2026 (s Diving Tackle): v opuštěném poli může ležet skokan ⇒ stín na něj nevstoupí (C++ týž
        //   test); úhybající sám tu ve stavu ještě stojí (přesune ho volající)
        $vPoli = $state->getPlayerAtPosition($from);
        if ($followed === true && ($vPoli === null || $vPoli->getId() === $hrac->getId())
            && $this->coach->volba($strana, 'shadowing', [['playerId' => $marker->getId()]], ['playerId' => $marker->getId()], true, $state) !== null) {
            $state = $state->withPlayer($marker->withPosition($from));
        }

        return $state;
    }

    /**
     * Vstoupil hráč na pole s volným míčem ⇒ musí ho zvednout (`rules_bb2016.txt` ř. 436-438); týmový přehoz smí jen
     * jednou za kolo. Nepovedené zvednutí = turnover (vrací výsledek), jinak `null` a hráč (případně s míčem) ve stavu.
     *
     * @param list<GameEvent> $events
     */
    private function zvednoutNaPoli(GameState &$state, MatchPlayerDTO &$hrac, Position $to, array &$events): ?ActionResult
    {
        $ball = $state->getBall();
        if ($ball->isHeld() || $ball->getPosition() === null || $ball->getPosition()->equals($to) === false) {
            return null;
        }
        $playerId = $hrac->getId();
        $hrac = $state->getPlayer($playerId) ?? $hrac;
        // týmový přehoz jednou za kolo hlídá stav týmu (`GameState::canUseTeamReroll`), P294 /simplify
        $pickupResult = $this->ballResolver->resolvePickup($state, $hrac, true);
        $events = array_merge($events, $pickupResult['events']);
        $state = $pickupResult['state'];
        if ($pickupResult['success'] === false) {
            $events[] = GameEvent::turnover('Failed pickup');
            $state = $state->withPlayer(($state->getPlayer($playerId) ?? $hrac)->withHasMoved(true)->withHasActed(true));

            return ActionResult::turnover($state, $events);
        }
        $hrac = $state->getPlayer($playerId) ?? $hrac;

        return null;
    }

    /**
     * Nepovedený skok nebo jeho GFI: sražen v cílovém poli + brnění (ř. 8274-8276, 1702-1703), turnover.
     *
     * @param list<GameEvent> $events
     */
    private function skokSelhal(GameState $state, MatchPlayerDTO $hrac, Position $to, array $events): ActionResult
    {
        $events[] = GameEvent::playerFell($hrac->getId());
        $events[] = GameEvent::turnover('Failed leap');
        [$state, $events] = $this->knockDownAt($state, $hrac, $to, $events);

        return ActionResult::turnover($state, $events);
    }

    /**
     * GFI skoku a dopad. Vrací výsledek, když tah skončí (pád, nezvednutý míč), jinak `null`
     * a stav s hráčem v cílovém poli.
     *
     * @param list<GameEvent> $events
     */
    private function dokoncitSkok(GameState &$state, MatchPlayerDTO &$hrac, ?Position $from, Position $to, int $gfi, array &$events): ?ActionResult
    {
        $playerId = $hrac->getId();
        for ($g = 0; $g < $gfi; $g++) {
            $success = GfiRoll::hodit($this->dice, $this->coach, $state, $hrac, RollType::LEAP_GFI, $to, $events);
            if ($success === false) {
                return $this->skokSelhal($state, $hrac, $to, $events);
            }
        }

        // Successful leap: move player
        $fromStr = $from !== null ? (string) $from : '?';
        $events[] = GameEvent::playerMove($playerId, $fromStr, (string) $to);

        $hrac = $hrac
            ->withPosition($to)
            ->withMovementRemaining($hrac->getMovementRemaining() - 2);
        $state = $state->withPlayer($hrac);
        // Shadowing platí při opuštění zóny „for any reason“ (ř. 8456-8458), i po skoku
        if ($from !== null) {
            $state = $this->stin($state, $hrac, $from, $events);
        }

        if ($state->getBall()->getCarrierId() === $playerId) {
            $state = $state->withBall(BallState::carried($to, $playerId));
        }

        // Check pickup on landing
        $konec = $this->zvednoutNaPoli($state, $hrac, $to, $events);
        if ($konec !== null) {
            return $konec;
        }

        return null;
    }

    /**
     * P294 krok 5b/5c: přehoz nepovedeného hodu pohybu (úhyb, GFI, Leap a jeho GFI) — Pro → týmový přehoz s Lonerem (`ThrowReroll`); AI
     * rozhoduje sama, kouče-člověka se zeptá (`Coach`, přehrání akce; otázka nese stav s hráčem na poli, odkud hází,
     * a cíl `$kam`). Nový hod a jeho událost (`$udalost`) tady. Vrací, jestli hod nakonec vyšel.
     *
     * @param list<GameEvent> $events
     * @param callable(int, bool): GameEvent $udalost
     */
    private function prehoz(
        GameState &$state,
        MatchPlayerDTO &$hrac,
        RollType $druh,
        int $cil,
        int $hod,
        Position $kam,
        array &$events,
        callable $udalost,
        bool $tymovyPrehoz = true,
    ): bool {
        $res = ThrowReroll::prehoditNaCil($this->dice, $state, $hrac, $tymovyPrehoz, $events, $this->coach, $druh, $hod, $cil, $kam, $udalost);
        $state = $res['state'];
        $hrac = $res['thrower'];

        return $res['ok'];
    }

    /**
     * Vstání ležícího na začátku akce. Na hod (4+) a kolik pohybu zbude, rozhoduje JEDINÉ místo `Pathfinder::sanceVstani`
     * / `pohybPoVstani` (ř. 690-695, Jump Up ř. 8197-8199) -- tentýž rozpočet, ze kterého počítá cesty pathfinder.
     * OPRAVENO 19.11.2026 (P86, review): rozhodoval MA ze statistik (C++ i pravidla: zbývající pohyb, „less than three
     * squares of movement“) a vlastní kopie větví Jump Up / −3 / 0.
     *
     * @return array{state: GameState, events: list<GameEvent>, success: bool}
     */
    private function resolveStandUp(GameState $state, MatchPlayerDTO $player, bool $aiNeprehazuje = false): array
    {
        $playerId = $player->getId();
        $poVstani = Pathfinder::pohybPoVstani($player);

        if (Pathfinder::sanceVstani($player, $state) < 1.0) {
            // P321: Timmm-ber! snižuje cíl o pomocníky (ř. 8625-8636); 1 vždy selže (cíl ≥ 2)
            $cilVstani = Pathfinder::cilVstani($player, $state);
            $roll = $this->dice->rollD6();
            $success = $roll >= $cilVstani;
            $events = [GameEvent::standUp($playerId, $roll, $success)];
            // OPRAVENO 19.11.2026 (P86) -- hod šel holou kostkou bez přehozu. Ř. 929-933: týmový přehoz smí přehodit
            //   „any dice roll (other than Armour, Injury or Casualty rolls)“ ve vlastním kole ⇒ i vstání (ř. 690-695).
            //   Týž žebříček jako úhyb a GFI (Pro → týmový přehoz, Loner; kouče-člověka se zeptá). Vzor: C++ `attemptRoll`.
            // `$aiNeprehazuje` (rozhodnutí uživatele 20.11., P86 otázka 9): blitz na cíl mimo dosah i po vstání -- AI
            //   přehoz neutratí; kouče-člověka se zeptá vždy (ř. 929-933: přehoz je volba kouče).
            if ($success === false && ($aiNeprehazuje && $this->coach->decides($player->getTeamSide()) === false) === false) {
                $success = $this->prehoz(
                    $state,
                    $player,
                    RollType::STAND_UP,
                    $cilVstani,
                    $roll,
                    $player->requirePosition(),
                    $events,
                    static fn(int $r, bool $o): GameEvent => GameEvent::standUp($playerId, $r, $o),
                );
            }
            if ($success === false) {
                // nevstal: leží dál, akce končí, turnover to není (ř. 694-695)
                $state = $state->withPlayer($player->withHasMoved(true)->withHasActed(true));
                return ['state' => $state, 'events' => $events, 'success' => false];
            }
        } else {
            $events = [GameEvent::standUp($playerId)];
        }

        $state = $state->withPlayer($player->withState(PlayerState::STANDING)->withMovementRemaining($poVstani));

        return ['state' => $state, 'events' => $events, 'success' => true];
    }
}
