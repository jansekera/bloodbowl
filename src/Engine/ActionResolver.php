<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\ActionResult;
use App\ValueObject\Raw;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\PendingApothecaryDTO;
use App\DTO\ReplayContext;
use App\DTO\BallState;
use App\Engine\Action\BallAndChainHandler;
use App\Engine\Action\BlitzHandler;
use App\Engine\Action\BlockHandler;
use App\Engine\Action\BombThrowHandler;
use App\Engine\Action\EndTurnHandler;
use App\Engine\Action\FoulHandler;
use App\Engine\Action\HandOffHandler;
use App\Engine\Action\HypnoticGazeHandler;
use App\Engine\Action\MoveHandler;
use App\Engine\Action\SetupHandler;
use App\Engine\Action\ThrowTeamMateHandler;
use App\Enum\ActionType;
use App\Enum\CasualtyResult;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use App\ValueObject\Position;

final class ActionResolver
{
    private bool $interactiveBlocks = false;
    private readonly InjuryResolver $injuryResolver;
    private readonly MoveHandler $moveHandler;
    private readonly BlockHandler $blockHandler;
    private readonly BlitzHandler $blitzHandler;
    private readonly FoulHandler $foulHandler;
    /** P292: otázky kouči na přehoz hodu (sdílí PassResolver, TTM, bomba) */
    private readonly Coach $coach;
    private readonly HandOffHandler $handOffHandler;
    private readonly SetupHandler $setupHandler;
    private readonly EndTurnHandler $endTurnHandler;
    private readonly ThrowTeamMateHandler $ttmHandler;
    private readonly BombThrowHandler $bombThrowHandler;
    private readonly HypnoticGazeHandler $hypnoticGazeHandler;
    private readonly BallAndChainHandler $ballAndChainHandler;
    private ?PassResolver $passResolver = null;
    private readonly DiceRollerInterface $dice;
    private readonly ReplayDiceRoller $replayDice;
    private readonly TacklezoneCalculator $tzCalc;
    private readonly ScatterCalculator $scatterCalc;
    private readonly BallResolver $ballResolver;
    private readonly GameFlowResolver $gameFlowResolver;
    private readonly BigGuyCheckResolver $bigGuyCheckResolver;

    public function __construct(DiceRollerInterface $dice)
    {
        // 30.10.2026: všechny hody akce jdou přes záznam, aby šla po otázce Diving Catch přehrát (viz `resolve`).
        // OPRAVENO 30.10.2026 (recenze C/1) — konstruktor dřív bral i hotové BallResolver/PassResolver/
        //   KickoffResolver/GameFlowResolver s vlastními kostkami mimo záznam (tak je předával kontejner) ⇒ po
        //   odpovědi se akce přehrála s novými hody. Proto se všechny resolvery staví tady nad `$replayDice`.
        $this->replayDice = new ReplayDiceRoller($dice);
        $dice = $this->replayDice;
        $this->coach = new Coach();
        $this->dice = $dice;
        $this->tzCalc = new TacklezoneCalculator();
        $this->scatterCalc = new ScatterCalculator();
        $pathfinder = new Pathfinder($this->tzCalc);
        $strCalc = new StrengthCalculator();
        $injuryResolver = new InjuryResolver();
        $this->injuryResolver = $injuryResolver;
        $this->ballResolver = new BallResolver($dice, $this->tzCalc, $this->scatterCalc, $this->coach);
        $kickoffResolver = new KickoffResolver($dice, $this->scatterCalc, $this->ballResolver, $injuryResolver, $this->tzCalc, $this->coach);
        $this->gameFlowResolver = new GameFlowResolver($dice, coach: $this->coach);
        // ⭐ 11.09.2026 (PHP22): Bloodlust potrebuje hod na zraneni a odraz
        //   mice, takze uz to neni bezzavisla trida.
        $this->bigGuyCheckResolver = new BigGuyCheckResolver($injuryResolver, $this->ballResolver, $this->coach);

        $this->moveHandler = new MoveHandler($dice, $this->tzCalc, $pathfinder, $this->ballResolver, $injuryResolver, coach: $this->coach);
        $this->blockHandler = new BlockHandler($dice, $strCalc, $this->tzCalc, $injuryResolver, $this->ballResolver, $this->moveHandler, $this->getPassResolver(), coach: $this->coach);
        $this->blitzHandler = new BlitzHandler($this->moveHandler, $this->blockHandler, $pathfinder);
        $this->foulHandler = new FoulHandler($dice, $injuryResolver, $this->ballResolver, coach: $this->coach);
        $this->handOffHandler = new HandOffHandler($this->ballResolver, $dice);
        $this->ttmHandler = new ThrowTeamMateHandler($dice, $this->tzCalc, $this->scatterCalc, $injuryResolver, $this->ballResolver, $this->getPassResolver(), coach: $this->coach);
        $this->bombThrowHandler = new BombThrowHandler($dice, $this->scatterCalc, $injuryResolver, $this->ballResolver, $this->getPassResolver(), coach: $this->coach);
        // P294 krok 3: jeden kouč-člověk pro všechny otázky uprostřed akce
        $this->hypnoticGazeHandler = new HypnoticGazeHandler($dice, $this->tzCalc);
        $this->ballAndChainHandler = new BallAndChainHandler($dice, $injuryResolver, $this->ballResolver, $this->scatterCalc, $this->blockHandler, $this->coach);
        $this->setupHandler = new SetupHandler($kickoffResolver);
        $this->endTurnHandler = new EndTurnHandler($kickoffResolver);
    }

    public function getPassResolver(): PassResolver
    {
        if ($this->passResolver === null) {
            $this->passResolver = new PassResolver($this->dice, $this->tzCalc, $this->scatterCalc, $this->ballResolver, $this->moveHandler, $this->coach);
        }
        return $this->passResolver;
    }

    public function setInteractiveBlocks(bool $interactive): void
    {
        $this->interactiveBlocks = $interactive;
        // P224: kouč-člověk se při odtlačení ptá na Grab; AI (neinteraktivní blok) se neptá
        $this->blockHandler->setAskGrab($interactive);
    }

    /**
     * Strany kouče-člověka: ptá se jich na všechno, na co se ptá i v tahu soupeře — lékárník (P206 b), Stand Firm (P226),
     * Diving Catch, kam hodit bombu, rozhodčí, přehoz hodu (P294). (Volba kostky bloku a Grab zvlášť:
     * `setInteractiveBlocks` — jen na tahu člověka.) P306 R7 (18.11.2026): strany drží jen `Coach` — dřív ještě
     * kopie pro lékárníka (`setInteractiveApothecary`) a Stand Firm (`setInteractiveStandFirm`) a třetí setter
     * `setCoachSides`; testy, které zapínaly jen část, tím dostaly realitu produkce.
     *
     * @param list<TeamSide> $sides
     */
    public function setHumanSides(array $sides): void
    {
        $this->coach->setSides($sides);
    }

    public function getBlockHandler(): Action\BlockHandler
    {
        return $this->blockHandler;
    }

    public function getBallResolver(): BallResolver
    {
        return $this->ballResolver;
    }

    public function getGameFlowResolver(): GameFlowResolver
    {
        return $this->gameFlowResolver;
    }

    /**
     * Co následuje po akci (P355, 10. 12. 2026): turnover ukončí tah, touchdown připíše skóre, posune ukazatele kol
     * (`GameFlowResolver::ukazatelPriTouchdownu`) a připraví další výkop. Jedno místo pro hru člověka
     * (`GameOrchestrator`) i tah AI (`AITurnService`) — dřív dvě kopie a tah AI po turnoveru touchdown nekontroloval.
     *
     * @param GameState $pred stav před akcí (kdo byl na tahu)
     * @return array{state: GameState, events: list<GameEvent>, turnover: bool, touchdown: bool}
     */
    public function dohratAkci(GameState $pred, ActionType $akce, ActionResult $vysledek): array
    {
        // Review 12. 12. 2026 (M1): odpověď kouči přehrála původní akci (`ReplayContext`) — kdo byl na tahu a zda šlo
        //   o dopad výkopu (Blitz! má v `base` místo dopadu, snímek otázky už ne) se čte z ní, ne ze snímku otázky.
        $prehrani = $pred->cekajiciPrehrani();
        if ($prehrani?->base !== null) {
            $akce = $prehrani->action;
            $pred = $prehrani->base;
        }
        $state = $vysledek->getNewState();
        $events = $vysledek->getEvents();
        $turnover = $vysledek->isTurnover();
        // P363: hráč s Pass Block srážen ve vlastním tahu (proti Dump-Off) — tah končí po dohrání akce (ř. 8357-8360)
        if ($state->isTurnoverPoAkci() === true) {
            $state = $state->withTurnoverPoAkci(false);
            if ($turnover === false) {
                $turnover = true;
                $events[] = GameEvent::turnover('Pass Block player knocked down');
            }
        }
        if ($turnover === true) {
            $konec = $this->resolve($state, ActionType::END_TURN, []);
            $state = $konec->getNewState();
            $events = [...$events, ...$konec->getEvents()];
        }

        $skoruje = $this->gameFlowResolver->checkTouchdown($state);
        if ($skoruje === null) {
            return ['state' => $state, 'events' => $events, 'turnover' => $turnover, 'touchdown' => false];
        }
        // dopad výkopu: hned po rozestavení, nebo po bonusovém kole Blitz! (P358 — míč byl před akcí ve vzduchu)
        $priVykopu = $akce === ActionType::END_SETUP || $pred->getKickoffLanding() !== null;
        $state = $this->gameFlowResolver->ukazatelPriTouchdownu($state, $skoruje, $pred->getActiveTeam(), $priVykopu, $turnover);
        $td = $this->gameFlowResolver->resolveTouchdown($state, $skoruje);
        $po = $this->gameFlowResolver->resolvePostTouchdown($td['state'], $skoruje);

        return ['state' => $po['state'], 'events' => [...$events, ...$td['events'], ...$po['events']], 'turnover' => $turnover, 'touchdown' => true];
    }

    /**
     * Odecte TYMOVY limit u akce, ktera propadla pred svym provedenim.
     *
     * ⭐ MOVE a BLOCK zadny tymovy limit nemaji -- ty se neodecitaji.
     *   Seznam je uzavreny, stejne jako v C++ `consumeDeclaredTeamAction`
     *   (`engine/src/action_resolver.cpp:27-37`).
     */
    /**
     * ⭐ PHP25: hrac se vedome neaktivuje. Zadne kostky, zadna udalost na
     *    hristi -- jen se pro tenhle tah odepise, aby kouc mohl pokracovat
     *    dalsim hracem misto toho, aby musel ukoncit kolo celemu tymu.
     *
     * ⛔ Nesmi tu vzniknout turnover ani zadny hod: viz vyjimka z kontroly
     *    pred akci v `resolve()`.
     *
     * @param array<string, mixed> $params
     */
    private function resolveStandPat(GameState $state, array $params): ActionResult
    {
        $playerId = Raw::intOr($params, 'playerId', 0);
        $player = $state->actionPlayer($playerId);

        $newState = $state->withPlayer(
            $player->withHasActed(true)->withHasMoved(true),
        );

        return ActionResult::success($newState, [
            GameEvent::standPat($playerId, $player->getName()),
        ]);
    }

    private function consumeDeclaredTeamAction(
        GameState $state,
        \App\Enum\TeamSide $side,
        ActionType $type,
    ): GameState {
        $team = $state->getTeamState($side);

        $team = match ($type) {
            ActionType::BLITZ => $team->withBlitzUsed(),
            // OPRAVENO 3.12.2026 (měsíční review M7) -- tady byl i `BOMB_THROW` (PHP23 „sdílí pass slot“, zastaralé:
            //   `BombThrowHandler` pass od E10 25.09. nebere). Ř. 7949-7951: bomba „does not use the team's Pass
            //   Action for the turn“ ⇒ propadlý Big Guy na bombě pass nebere (default). Parita s C++ action_resolver.cpp:35-45.
            ActionType::PASS,
            ActionType::THROW_TEAM_MATE => $team->withPassUsed(),
            ActionType::HAND_OFF => $team->withHandOffUsed(),
            ActionType::FOUL => $team->withFoulUsed(),
            default => $team,
        };

        return $state->withTeamState($side, $team);
    }

    /**
     * @param array<string, mixed> $params
     */
    public function resolve(GameState $state, ActionType $action, array $params): ActionResult
    {
        // 30.10.2026: Diving Catch jako otázka kouči (ř. 8065 "can attempt"). Otázka přijde uprostřed
        //   akce, až po hodech; akce se přeruší (`DivingCatchQuestion`), vrátí se stav v okamžiku otázky
        //   (P294 5a, jen k zobrazení) a po odpovědi se přehraje z výchozího stavu se zapsanými hody a všemi dosavadními odpověďmi (`ReplayDiceRoller`).
        if ($action === ActionType::RESOLVE_DIVING_CATCH) {
            $pending = $state->getPendingDivingCatch() ?? throw new \InvalidArgumentException('No pending Diving Catch question');
            $r = $pending->getReplay();

            return $this->resolveSPrehranim(
                $state->withPendingDivingCatch(null),
                $r->withAnswers($r->answers->withDivingCatch((bool) ($params['use'] ?? false))),
            );
        }
        // P309: Juggernaut v blitzu (ř. 8191-8195 "may choose") — stejné přehrání jako u Diving Catch.
        if ($action === ActionType::RESOLVE_JUGGERNAUT) {
            $pending = $state->getPendingJuggernaut() ?? throw new \InvalidArgumentException('No pending Juggernaut question');
            $r = $pending->getReplay();

            return $this->resolveSPrehranim(
                $state->withPendingJuggernaut(null),
                $r->withAnswers($r->answers->withJuggernaut((bool) ($params['use'] ?? false))),
            );
        }
        // P312: Wrestle (ř. 8670-8676 "may use") a pole Side Step (ř. 8474-8478 "may choose") — stejné přehrání.
        if ($action === ActionType::RESOLVE_WRESTLE) {
            $pending = $state->getPendingWrestle() ?? throw new \InvalidArgumentException('No pending Wrestle question');
            $r = $pending->getReplay();

            return $this->resolveSPrehranim(
                $state->withPendingWrestle(null),
                $r->withAnswers($r->answers->withWrestle((bool) ($params['use'] ?? false))),
            );
        }
        if ($action === ActionType::RESOLVE_SIDE_STEP) {
            $pending = $state->getPendingSideStep() ?? throw new \InvalidArgumentException('No pending Side Step question');
            $r = $pending->getReplay();
            $pole = ($params['use'] ?? false) === true ? ['x' => Raw::int($params, 'x'), 'y' => Raw::int($params, 'y')] : null;

            return $this->resolveSPrehranim($state->withPendingSideStep(null), $r->withAnswers($r->answers->withSideStep($pole)));
        }
        if ($action === ActionType::RESOLVE_VOLBA) {
            $pending = $state->getPendingVolba() ?? throw new \InvalidArgumentException('No pending choice question');
            $r = $pending->getReplay();
            $volba = ($params['use'] ?? false) === true
                ? $pending->volbaZParametru($params) ?? throw new \InvalidArgumentException('Choice not offered')
                : ($pending->smiOdmitnout() ? null : throw new \InvalidArgumentException('This choice cannot be declined'));

            return $this->resolveSPrehranim($state->withPendingVolba(null), $r->withAnswers($r->answers->withVolba($volba)));
        }
        // P310: Piling On (ř. 8361-8371 "may use") — stejné přehrání jako u Diving Catch.
        if ($action === ActionType::RESOLVE_PILING_ON) {
            $pending = $state->getPendingPilingOn() ?? throw new \InvalidArgumentException('No pending Piling On question');
            $r = $pending->getReplay();

            return $this->resolveSPrehranim(
                $state->withPendingPilingOn(null),
                $r->withAnswers($r->answers->withPilingOn((bool) ($params['use'] ?? false))),
            );
        }
        // P272 (10.11.2026): kam hodit chycenou bombu — stejné přehrání jako u Diving Catch.
        if ($action === ActionType::RESOLVE_BOMB_RETHROW) {
            $pending = $state->getPendingBombRethrow() ?? throw new \InvalidArgumentException('No pending bomb rethrow question');
            $r = $pending->getReplay();

            return $this->resolveSPrehranim(
                $state->withPendingBombRethrow(null),
                $r->withAnswers($r->answers->withBombTarget(['x' => Raw::intOr($params, 'targetX', -1), 'y' => Raw::intOr($params, 'targetY', -1)])),
            );
        }

        // P291: rozhodčí — u faulu přehrání jako výše, u tajné zbraně na konci drive odpověď hned
        if ($action === ActionType::RESOLVE_REFEREE) {
            $pending = $state->getPendingReferee() ?? throw new \InvalidArgumentException('No pending referee question');
            $volba = ['bribe' => (bool) ($params['bribe'] ?? false), 'argue' => (bool) ($params['argue'] ?? false)];
            $r = $pending->getReplay();
            if ($r === null) {
                $vyrok = $this->gameFlowResolver->resolveRefereeAnswer($state, $volba);

                return ActionResult::success($vyrok['state'], $vyrok['events']);
            }

            return $this->resolveSPrehranim($state->withPendingReferee(null), $r->withAnswers($r->answers->withReferee($volba)));
        }

        // P292: přehoz hodu přes ThrowReroll (přihrávka, bomba, hod spoluhráčem) — přehrání jako výše
        //   P294 krok 5f: jediný způsob — dialog uprostřed akce (`RerollHandler`, `resume*`) smazán
        if ($action === ActionType::RESOLVE_REROLL) {
            $prehoz = $state->getPendingReroll() ?? throw new \InvalidArgumentException('No pending reroll to resolve');
            $volba = Raw::stringOr($params, 'choice', 'decline');
            $prehoz->assertChoice($volba);
            $r = $prehoz->getReplay();

            return $this->resolveSPrehranim($state->withPendingReroll(null), $r->withAnswers($r->answers->withReroll($volba)));
        }

        // P308: kostka bloku, kterou v tahu AI vybírá obránce-člověk (ř. 633-634) — přehrání jako výše
        if ($action === ActionType::RESOLVE_BLOCK_DIE) {
            $pending = $state->getPendingBlockDie() ?? throw new \InvalidArgumentException('No pending block die question');
            $r = $pending->getReplay();

            return $this->resolveSPrehranim(
                $state->withPendingBlockDie(null),
                $r->withAnswers($r->answers->withBlockDie(Raw::intOr($params, 'faceIndex', -1))),
            );
        }

        return $this->resolveSPrehranim($state, new ReplayContext($action, $params));
    }

    /**
     * Akce s otázkami kouči uprostřed (Diving Catch, kam hodit bombu, rozhodčí u faulu, přehoz hodu): hody
     * a odpovědi z dřívějších přerušení (`ReplayContext`) se přehrají, nová otázka akci přeruší a vrátí stav v okamžiku
     * otázky (jen k zobrazení; přehrává se z `ReplayContext::$base`) s čekající otázkou. Odpovědi všech druhů jdou spolu (`ReplayAnswers`, P292).
     */
    private function resolveSPrehranim(GameState $state, ReplayContext $replay): ActionResult
    {
        // P294 krok 5a: zobrazený stav může být okamžik otázky ⇒ přehrává se z výchozího stavu akce
        $zaklad = $replay->base ?? $state;
        GameEvent::zacitLog();   // napřed: když selže (vnoření), kouč ani kostky ještě nejsou v režimu přehrání (review P306)
        $this->replayDice->begin($replay->dice);
        $this->coach->begin($replay->answers);
        try {
            $r = $this->resolveJednou($zaklad, $replay->action, $replay->params);
            $r = $this->sOdpovedmiKouce($r);
            if (self::$hlidatLog && ($zahozene = self::bez(GameEvent::log(), $r->getEvents())) !== []) {
                throw new \LogicException('Log akce obsahuje události, které ve výsledku nejsou (výpočet nanečisto mimo GameEvent::bezLogu?): '
                    . implode(', ', array_map(static fn(GameEvent $e): string => $e->getType(), $zahozene)));
            }
            // P306 A1: kouč už viděl prvních `shown` vzniklých (přehrání je deterministické ⇒ tytéž události v témže
            // pořadí); podle vzniku, ne podle pořadí ve výsledku (Throw a Rock dává hlavičku před dřívější zranění)
            $videl = array_slice(GameEvent::log(), 0, $replay->shown);

            return new ActionResult($r->getNewState(), $r->isSuccess(), $r->isTurnover(), self::bez($r->getEvents(), $videl));
        } catch (CoachQuestion $q) {
            // P306 A1: kouč vidí log akce, jak stojí (i události volající akce), bez toho, co už viděl u dřívějších otázek
            $log = GameEvent::log();
            $kontext = new ReplayContext($replay->action, $replay->params, $this->replayDice->getLog(), $replay->answers, $zaklad, count($log));

            return ActionResult::success($q->pending($q->snapshot ?? $zaklad, $kontext), array_slice($log, $replay->shown));
        } finally {
            GameEvent::ukoncitLog();
            $this->coach->end();
        }
    }

    /**
     * P312: akce skončila otázkou Stand Firm / Grab (ty se nepřehrávají, blok se po odpovědi vyhodnotí znovu jinou akcí)
     * ⇒ ať nese odpovědi kouče, které akce už spotřebovala (Juggernaut, Wrestle, Side Step…); pokračování je předřadí.
     */
    private function sOdpovedmiKouce(ActionResult $r): ActionResult
    {
        $s = $r->getNewState();
        $pouzite = $this->coach->pouzite();
        if ($s->getPendingStandFirm() !== null) {
            $s = $s->withPendingStandFirm($s->getPendingStandFirm()->withCoach($pouzite));
        } elseif ($s->getPendingGrab() !== null) {
            $s = $s->withPendingGrab($s->getPendingGrab()->withCoach($pouzite));
        } else {
            return $r;
        }

        return new ActionResult($s, $r->isSuccess(), $r->isTurnover(), $r->getEvents());
    }

    /**
     * Review P306 — pojistka logu akce: otázka kouči ukazuje log podle vzniku, takže výpočet nanečisto mimo
     * `GameEvent::bezLogu` (nebo přerušený vlastní otázkou mimo `zahoditPri`) by kouči ukázal událost, která se nestala. Testy ji
     * zapínají pro každou akci celé sady (`tests/bootstrap.php`); ve hře a simulacích se nepočítá.
     */
    private static bool $hlidatLog = false;

    /** @internal jen pro testy */
    public static function hlidatLog(bool $zapnout): void
    {
        self::$hlidatLog = $zapnout;
    }

    /**
     * Události z `$udalosti` bez těch v `$odebrat` (podle identity objektu).
     *
     * @param list<GameEvent> $udalosti
     * @param list<GameEvent> $odebrat
     * @return list<GameEvent>
     */
    private static function bez(array $udalosti, array $odebrat): array
    {
        if ($odebrat === []) {
            return $udalosti;
        }
        $pryc = [];
        foreach ($odebrat as $e) {
            $pryc[spl_object_id($e)] = true;
        }

        return array_values(array_filter($udalosti, static fn(GameEvent $e): bool => isset($pryc[spl_object_id($e)]) === false));
    }

    /**
     * @param array<string, mixed> $params
     */
    private function resolveJednou(GameState $state, ActionType $action, array $params): ActionResult
    {
        // P206 (14.10.2026): lékárník pro všechna zranění akce (i výkopu přes SetupHandler) na jednom
        //   místě. Rozhodnutí AI = C++ `injury.cpp`: jen na Badly Hurt nebo smrt a jen hráče, kterého
        //   nenahradí stejný hráč z lavičky. ⏰ Volba kouče ve webové hře zatím není -- P206 (b).
        $pouzit = [];
        $this->injuryResolver->setLekarnik(function (MatchPlayerDTO $hrac, CasualtyResult $prvni) use ($state, &$pouzit): bool {
            $strana = $hrac->getTeamSide();
            if (isset($pouzit[$strana->value]) || $state->getTeamState($strana)->canUseApothecary() === false) {
                return false;
            }
            if (in_array($prvni, [CasualtyResult::BADLY_HURT, CasualtyResult::DEAD], true) === false) {
                return false;   // střední pásmo: lékárník se šetří
            }
            foreach ($state->getPlayers() as $p) {
                if ($p->getId() !== $hrac->getId() && $p->getTeamSide() === $strana
                    && $p->getState() === PlayerState::OFF_PITCH && $p->getPositionalName() === $hrac->getPositionalName()) {
                    return false;   // lavička ho nahradí
                }
            }
            $pouzit[$strana->value] = true;

            return true;
        });
        // P206 (b), 16.10.2026 (uživatel: „lékárník se má ptát hráče na vše“): zranění hráče kouče-člověka
        //   (KO i Casualty) se zapíše jako nabídka; akce doběhne celá a pak se kouč zeptá (PendingApothecary).
        /** @var list<array{playerId: int, kind: string, result: ?string, x: ?int, y: ?int, regeneration: bool, stakes: bool}> $nabidky */
        $nabidky = [];
        $kouc = $this->coach;
        $this->injuryResolver->setOdlozitLekarnika(function (MatchPlayerDTO $hrac, string $druh, ?CasualtyResult $vysledek, bool $stakes = false) use ($state, $kouc, &$nabidky): bool {
            $strana = $hrac->getTeamSide();
            if ($kouc->decides($strana) === false || $state->getTeamState($strana)->canUseApothecary() === false) {
                return false;
            }
            $pos = $hrac->getPosition();
            $nabidky[] = [
                'playerId' => $hrac->getId(),
                'kind' => $druh,
                'result' => $vysledek?->value,
                'x' => $pos?->getX(),
                'y' => $pos?->getY(),
                'regeneration' => $hrac->hasSkill(\App\Enum\SkillName::Regeneration),
                'stakes' => $stakes,   // review 16.10.: Stakes ruší Regeneraci i po odložené volbě
            ];

            return true;
        });
        try {
            $r = $this->resolveAkce($state, $action, $params);
        } finally {
            $this->injuryResolver->setLekarnik(null);
            $this->injuryResolver->setOdlozitLekarnika(null);
        }
        $st = $r->getNewState();
        foreach (array_keys($pouzit) as $strana) {
            $side = TeamSide::from($strana);
            $st = $st->withTeamState($side, $st->getTeamState($side)->withApothecaryUsed());
        }
        // Review 16.10.: až PO zápisu lékárníka AI — dřív návrat napřed a AI mohla lékárníka použít znovu
        if ($nabidky !== []) {
            $st = $st->withPendingApothecary(new PendingApothecaryDTO($nabidky, $r->isTurnover()));

            return new ActionResult($st, $r->isSuccess(), false, $r->getEvents());
        }

        return new ActionResult($st, $r->isSuccess(), $r->isTurnover(), $r->getEvents());
    }

    /** Aktivace hráče skončila: už se nehne ani nejedná (r. 423-429). */
    private function uzavritAktivaci(GameState $state, int $playerId): GameState
    {
        $hrac = $state->getPlayer($playerId);

        return $hrac === null ? $state : $state->withPlayer($hrac->withHasMoved(true)->withHasActed(true));
    }

    /**
     * @param array<string, mixed> $params
     */
    private function resolveAkce(GameState $state, ActionType $action, array $params): ActionResult
    {
        // ⛔ P301 (11.11.2026): jedna aktivace najednou — „a player must finish his Action before another player can
        //   take one“ (`rules_bb2016.txt` r. 423-429). Akce hrace otevre jeho aktivaci (`GameState::activePlayerId`);
        //   akce JINEHO hrace nebo konec kola ji uzavre (pohyb i akce ukonceny, ohlaseny blitz propadne). Dalsi akce
        //   TEHOZ hrace je tataz akce (pohyb po krocich P296, prihravka / predani po pohybu P297, pohyb po rane
        //   v blitzu P81, rana ohlaseneho blitzu P210) -- kontrola pred akci (Bone Head …, r. 7980-7986) se znovu
        //   nehazi. STAND_PAT („hrac se vedome neaktivuje“) aktivaci neotevira, jen uzavre tu probihajici.
        //   Akce, ktere jen dohravaji odlozenou volbu (RESOLVE_*), nic neuzaviraji.
        //   Nahrazuje tri odvozovani (pokracovani P81, uzavirani P210, smycka P297 pres `movedThisTurn`).
        $actorId = Raw::nullableInt($params, 'playerId');
        $activeId = $state->getActivePlayerId();
        $opensActivation = $action->requiresPlayer() && $action !== ActionType::SETUP_PLAYER && $action !== ActionType::STAND_PAT;
        $isContinuation = $opensActivation && $actorId !== null && $actorId === $activeId;
        if ($isContinuation === false && $activeId !== null && ($action === ActionType::END_TURN || $action->requiresPlayer())) {
            $state = $this->uzavritAktivaci($state, $activeId)->withActivePlayer(null);   // i ohlášený blitz (P305)
        }
        if ($opensActivation && $actorId !== null) {
            $state = $state->withActivePlayer($actorId);
        }

        // Big Guy pre-action check for player actions
        /** @var list<\App\DTO\GameEvent> $preEvents */
        $preEvents = [];
        // ⛔⛔⛔ STAND_PAT SE Z KONTROLY PRED AKCI VYJIMA (PHP25, 11.09.2026).
        //   Uzivatel: "pro big guye to navic znamena se neaktivovat -- tak
        //   nemusi hazet po aktivaci." Kontrola pred akci je dusledek
        //   AKTIVACE hrace; kdyz hrac zustava stat, zadna aktivace neprobehla,
        //   takze se NEHAZI Bone Head, Really Stupid, Wild Animal, Bloodlust
        //   ani Take Root. Kdyby se sem STAND_PAT pustil, stalo by "nic
        //   nedelat" tolik co akce -- a big guy by se mohl omracit tim, ze
        //   se rozhodl nehrat.
        if ($action !== ActionType::STAND_PAT && $isContinuation === false
            && $action->requiresPlayer() && isset($params['playerId'])) {
            $player = $state->getPlayer(Raw::int($params, 'playerId'));
            // Ztracene zony (Hypnotic Gaze, Bone Head, Really Stupid) plati "until the
            //   start of his next action" (`rules_bb2016.txt` r. 8187-8188) -- zacatkem
            //   akce se vraci; kontrola pred akci je pripadne vezme znovu.
            if ($player !== null && $player->hasLostTacklezones()) {
                $player = $player->withLostTacklezones(false);
                $state = $state->withPlayer($player);
            }
            if ($player !== null) {
                $checkResult = $this->bigGuyCheckResolver->resolvePreActionCheck(
                    $state,
                    $player,
                    $action,
                    $this->dice,
                );
                if ($checkResult !== null) {
                    // ⛔ PHP22: kontrola pred akci umi skoncit i TURNOVEREM --
                    //   Bloodlust, kdyz upir nema koho kousnout (r. 7942-7943),
                    //   nebo kdyz kousnuty Thrall drzel mic (r. 7941-7942).
                    //   Do 11.09. tahle vetev neexistovala a kolo beželo dal.
                    if (($checkResult['turnover'] ?? false) === true) {
                        return ActionResult::turnover(
                            $checkResult['state'],
                            $checkResult['events'],
                        );
                    }
                    if (($checkResult['proceed'] ?? false) === true) {
                        // Bloodlust bite: state modified but action continues
                        $state = $checkResult['state'];
                        $preEvents = $checkResult['events'];
                    } else {
                        return $this->akcePropadla($checkResult, $player, $action, $checkResult['events']);
                    }
                }
            }
        }

        // Blood Lust: pred PRIHRAVKOU a PREDANIM se hladovy upir krmi hned
        //   ("before actually passing, handing off", r. 7935-7936).
        if (($action === ActionType::PASS || $action === ActionType::HAND_OFF) && isset($params['playerId'])) {
            $hladovy = $state->getPlayer(Raw::int($params, 'playerId'));
            if ($hladovy !== null && $hladovy->isBloodlustHungry()) {
                $krmeni = $this->bigGuyCheckResolver->nakrmitUpira($state, $hladovy, $this->dice);
                $state = $krmeni['state'];
                $preEvents = array_merge($preEvents, $krmeni['events']);
                if ($krmeni['turnover'] === true) {
                    return ActionResult::turnover($state, $preEvents);
                }
            }
        }

        // P316 (uživatel 24.11.: „1 vše, 2 ano“): ležící „may take any Action other than a Block Action“ (ř. 670-676)
        //   ⇒ napřed vstane (ř. 690-695) týmž `MoveHandler` jako MOVE a blitz (P86). OPRAVENO 24.11.2026 -- dřív
        //   validace pustila jen stojícího. Nevstal ⇒ akce propadá (ne turnover), týmový limit spotřebovalo ohlášení.
        //   Parita s C++ `standsUpFirst`. Bomba ne (ř. 7953-7954), Block jen s Jump Up (BlockHandler).
        if (in_array($action, [ActionType::PASS, ActionType::HAND_OFF, ActionType::FOUL, ActionType::THROW_TEAM_MATE, ActionType::HYPNOTIC_GAZE], true)
            && isset($params['playerId'])) {
            $lezici = $state->getPlayer(Raw::int($params, 'playerId'));
            $pole = $lezici?->getPosition();
            if ($lezici !== null && $pole !== null && $lezici->getState() === PlayerState::PRONE) {
                $vstani = $this->moveHandler->resolve($state, ['playerId' => $lezici->getId(), 'x' => $pole->getX(), 'y' => $pole->getY(), 'partial' => true]);
                $state = $vstani->getNewState();
                $preEvents = array_merge($preEvents, $vstani->getEvents());
                $po = $state->requirePlayer($lezici->getId());
                if ($po->getState() !== PlayerState::STANDING) {
                    $state = $this->consumeDeclaredTeamAction($state, $po->getTeamSide(), $action)
                        ->withPlayer($po->withHasActed(true)->withHasMoved(true));

                    return ActionResult::success($state, $preEvents);
                }
            }
        }

        // otázka položená v handleru ukáže i události kontroly před akcí (Bone Head …, Bloodlust) — log akce (P306 A1)
        $result = match ($action) {
            ActionType::MOVE => $this->moveHandler->resolve($state, $params),
            ActionType::BLOCK => $this->blockHandler->resolve($state, $params),
            ActionType::BLITZ => $this->blitzHandler->resolve($state, $params),
            ActionType::PASS => $this->getPassResolver()->resolve($state, $params),
            ActionType::HAND_OFF => $this->handOffHandler->resolve($state, $params),
            ActionType::THROW_TEAM_MATE => $this->ttmHandler->resolve($state, $params),
            ActionType::BOMB_THROW => $this->bombThrowHandler->resolve($state, $params),
            ActionType::HYPNOTIC_GAZE => $this->hypnoticGazeHandler->resolve($state, $params),
            ActionType::BALL_AND_CHAIN => $this->ballAndChainHandler->resolve($state, $params),
            ActionType::MULTIPLE_BLOCK => $this->blockHandler->resolveMultipleBlock($state, $params),
            ActionType::FOUL => $this->foulHandler->resolve($state, $params),
            ActionType::STAND_PAT => $this->resolveStandPat($state, $params),
            ActionType::END_TURN => $this->endTurnHandler->resolve($state, $params),
            ActionType::SETUP_PLAYER => $this->setupHandler->resolve($state, $params),
            ActionType::END_SETUP => $this->setupHandler->resolveEndSetup($state, $this->coach->decides($state->getActiveTeam()->opponent())),
            ActionType::AUTO_SETUP => $this->setupHandler->resolveAutoSetup($state, $params),
            ActionType::CHOOSE_BLOCK_DIE => $this->blockHandler->resolveBlockChoice($state, $params),
            ActionType::REROLL_BLOCK => $this->blockHandler->resolveBlockReroll($state, $params),
            ActionType::RESOLVE_APOTHECARY => $this->resolveApothecary($state, $params),
            ActionType::RESOLVE_GRAB => $this->resolveGrab($state, $params),
            ActionType::RESOLVE_STAND_FIRM => $this->resolveStandFirm($state, $params),
            // odpovědi na otázky kouče se přehrávají v `resolve()` (P294)
            ActionType::RESOLVE_REROLL, ActionType::RESOLVE_DIVING_CATCH, ActionType::RESOLVE_BOMB_RETHROW,
            ActionType::RESOLVE_REFEREE, ActionType::RESOLVE_BLOCK_DIE, ActionType::RESOLVE_JUGGERNAUT, ActionType::RESOLVE_PILING_ON, ActionType::RESOLVE_WRESTLE, ActionType::RESOLVE_SIDE_STEP, ActionType::RESOLVE_VOLBA => throw new \LogicException("{$action->value} se vyřizuje v resolve()"),
        };

        // Prepend pre-action events (e.g. Bloodlust bite)
        if ($preEvents !== []) {
            $allEvents = array_merge($preEvents, $result->getEvents());
            if ($result->isTurnover() === true) {
                $result = ActionResult::turnover($result->getNewState(), $allEvents);
            } else {
                $result = ActionResult::success($result->getNewState(), $allEvents);
            }
        }

        // Auto-resolve pending blocks (unless interactive mode for human players)
        if ($this->interactiveBlocks === false) {
            // P226: čeká-li kouč-člověk na otázku o Stand Firm, blok (pendingBlock) dál čeká na odpověď
            while ($result->getNewState()->getPendingBlock() !== null && $result->getNewState()->getPendingStandFirm() === null) {
                $autoResult = $this->blockHandler->autoResolvePendingBlock($result->getNewState());
                $mergedEvents = array_merge($result->getEvents(), $autoResult->getEvents());
                if ($autoResult->isTurnover() === true) {
                    $result = ActionResult::turnover($autoResult->getNewState(), $mergedEvents);
                    break;
                }
                $result = ActionResult::success($autoResult->getNewState(), $mergedEvents);
            }
        }

        // Blood Lust: hladovy upir se krmi na KONCI akce -- pred prihravkou, predanim
        //   i TD (TD se vyhodnocuje az po akci). `rules_bb2016.txt` r. 7934-7947.
        $novy = $result->getNewState();
        if ($novy->getPendingBlock() === null && $novy->getPendingReroll() === null && $novy->getPendingGrab() === null
            && $novy->getPendingStandFirm() === null) {
            foreach ($novy->getPlayers() as $upir) {
                if ($upir->isBloodlustHungry() === false
                    || ($upir->hasActed() || $upir->hasMoved() || $action === ActionType::END_TURN) === false) {
                    continue;
                }
                $krmeni = $this->bigGuyCheckResolver->nakrmitUpira($result->getNewState(), $upir, $this->dice);
                $udalosti = array_merge($result->getEvents(), $krmeni['events']);
                $result = ($result->isTurnover() || $krmeni['turnover'])
                    ? ActionResult::turnover($krmeni['state'], $udalosti)
                    : ActionResult::success($krmeni['state'], $udalosti);
            }
        }

        return $result;
    }

    /**
     * Kontrola před akcí neprošla: hráč nedělá nic a tým přichází o ohlášenou akci.
     *
     * ⛔ PHP15 (11.09.2026): r. 8398-8401 -- „The player
     * can't do anything for the turn, and **the player's
     * team loses the declared Action for that turn**
     * (for example if a Really Stupid player declares
     * a Blitz Action and fails the Really Stupid roll,
     * then the team cannot declare another Blitz Action
     * that turn)." U Wild Animal r. 8668-8669 stejne:
     * „**the Action is wasted**."
     * PHP to nedelalo u ZADNE ze ctyr dovednosti ⇒ Big
     * Guy, ktery sel k zemi na blitzu, tym o blitz
     * NEPRIPRAVIL a ten si ho zahral znovu jinym hracem.
     * Odecita se TADY, protoze do `match` niz (kde se
     * tymovy limit jinak nastavuje) uz se nedostaneme.
     * ⚠️ C++ to ma jako `wastesTeamAction`
     * (`action_resolver.cpp:276-283`); PHP kopie ne.
     *
     * @param array{state: GameState, wastesTeamAction?: bool} $checkResult
     * @param list<\App\DTO\GameEvent> $events
     */
    private function akcePropadla(array $checkResult, MatchPlayerDTO $player, ActionType $action, array $events): ActionResult
    {
        $blockedState = $checkResult['state'];
        if (($checkResult['wastesTeamAction'] ?? false) === true) {
            $blockedState = $this->consumeDeclaredTeamAction($blockedState, $player->getTeamSide(), $action);
        }

        return ActionResult::success($blockedState, $events);
    }

    /**
     * P224 — odpověď kouče na otázku, jestli útočník použije Grab (`rules_bb2016.txt` ř. 8147-8154).
     * params: `use` (bool), při `use` ano `x`,`y` = zvolené volné pole vedle obránce. Rozpracovaný
     * blok (kostka už zvolena) se dokončí s touto volbou.
     *
     * @param array<string, mixed> $params
     */
    private function resolveGrab(GameState $state, array $params): ActionResult
    {
        $pending = $state->getPendingGrab();
        if ($pending === null) {
            throw new \InvalidArgumentException('No pending Grab question');
        }
        $volba = $params['use'] === true
            ? new Position(Raw::int($params, 'x'), Raw::int($params, 'y'))
            : false;
        $this->coach->predradit($pending->getCoach());   // P312: odpovědi z přerušené akce

        if ($pending->getKind() === 'bnc') {
            return $this->ballAndChainHandler->resumeGrab($state, $pending, $volba);
        }

        // follow-up se volí s odpovědí (po odtlačení, `rules_bb2016.txt` ř. 608-611)
        $blockParams = ['faceIndex' => $pending->getFaceIndex()];
        if (isset($params['followUp']) === true) {
            $blockParams['followUp'] = $params['followUp'];
        }

        return $this->blockHandler->resolveBlockChoice($state->withPendingGrab(null), $blockParams, $volba, $pending->getStandFirm());
    }

    /**
     * P226 — odpověď kouče na otázku, jestli jeho hráč použije Stand Firm (`rules_bb2016.txt`
     * ř. 8510-8516). params: `use` (bool). Rozpracovaný blok se vyhodnotí znovu od téže kostky
     * se všemi dosavadními odpověďmi (followUp z volby kostky a odpověď na Grab zůstávají).
     *
     * @param array<string, mixed> $params
     */
    private function resolveStandFirm(GameState $state, array $params): ActionResult
    {
        $pending = $state->getPendingStandFirm();
        if ($pending === null) {
            throw new \InvalidArgumentException('No pending Stand Firm question');
        }
        $odpovedi = $pending->getAnswers();
        $odpovedi[$pending->getPlayerId()] = $params['use'] === true;
        $this->coach->predradit($pending->getCoach());   // P312: odpovědi z přerušené akce
        if ($pending->getKind() === 'bnc') {
            return $this->ballAndChainHandler->resumeStandFirm($state, $pending, $odpovedi);
        }
        if ($pending->getKind() === 'mb') {
            return $this->blockHandler->resumeMultipleBlock($state, $pending, $odpovedi);
        }
        $blockParams = ['faceIndex' => $pending->getFaceIndex()];
        if ($pending->getFollowUp() !== null) {
            $blockParams['followUp'] = $pending->getFollowUp();
        }

        return $this->blockHandler->resolveBlockChoice($state->withPendingStandFirm(null), $blockParams, $pending->getGrab(), $odpovedi);
    }

    /**
     * P206 (b), 16.10.2026 — odpověď kouče na nabídku lékárníka. `rules_bb2016.txt` ř. 1200-1210:
     * KO ⇒ zpět na hřiště omráčený na pole, odkud odešel (byl-li na hřišti), jinak rezervy; Casualty ⇒
     * soupeř hodí znovu na tabulku a kouč vybere jeden z výsledků; Badly Hurt ⇒ rezervy. Jednou za zápas.
     * params: stage 'offer' → `playerId` (0 = nepoužít); stage 'choose' → `result` (hodnota CasualtyResult).
     *
     * @param array<string, mixed> $params
     */
    private function resolveApothecary(GameState $state, array $params): ActionResult
    {
        $pending = $state->getPendingApothecary();
        if ($pending === null) {
            throw new \InvalidArgumentException('No pending apothecary choice');
        }
        $events = [];
        $hotovo = function (GameState $st) use ($pending, &$events): ActionResult {
            $st = $st->withPendingApothecary(null);
            // KO, u nichž se lékárník nepoužil: teprve teď z hřiště (do volby drželi své pole)
            foreach ($pending->getOffers() as $o) {
                $hrac = $st->getPlayer($o['playerId']);
                if ($o['kind'] === 'ko' && $hrac !== null && $hrac->getState() === PlayerState::KO && $hrac->getPosition() !== null) {
                    $st = $st->withPlayer($hrac->withPosition(null));
                }
            }
            // Regenerace hráčů, o kterých se rozhodovalo, až teď (lékárník má přednost, ř. 8406-8411)
            foreach ($pending->getOffers() as $o) {
                $hrac = $st->getPlayer($o['playerId']);
                if ($o['regeneration'] && $hrac !== null
                    && in_array($hrac->getState(), [PlayerState::INJURED, PlayerState::DEAD], true)) {
                    ['player' => $hrac, 'events' => $events] = $this->injuryResolver->resolveRegeneration($hrac, $this->dice, $o['stakes'], $events);
                    $st = $st->withPlayer($hrac);
                }
            }

            return new ActionResult($st, true, $pending->isTurnover(), $events);
        };

        if ($pending->getStage() === 'choose') {
            $volba = CasualtyResult::from(Raw::stringOr($params, 'result', ''));
            if (in_array($volba->value, $pending->getOptions(), true) === false) {
                throw new \InvalidArgumentException('Result not offered');
            }
            $id = (int) $pending->getChosenPlayerId();
            $o = $pending->offerFor($id);
            $hrac = $state->requirePlayer($id);
            $events[] = GameEvent::apothecaryUsed($id, $o['result'] ?? '', $volba->value);
            $hrac = match ($volba) {
                CasualtyResult::BADLY_HURT => $hrac->withState(PlayerState::OFF_PITCH)->withPosition(null),
                CasualtyResult::DEAD => $hrac->withState(PlayerState::DEAD)->withPosition(null),
                default => $hrac->withState(PlayerState::INJURED)->withPosition(null),
            };

            return $hotovo($state->withPlayer($hrac));
        }

        $id = Raw::intOr($params, 'playerId', 0);
        if ($id === 0) {
            return $hotovo($state);   // lékárník se nepoužil
        }
        $o = $pending->offerFor($id);
        if ($o === null) {
            throw new \InvalidArgumentException('Player not offered');
        }
        $hrac = $state->requirePlayer($id);
        $strana = $hrac->getTeamSide();
        $state = $state->withTeamState($strana, $state->getTeamState($strana)->withApothecaryUsed());

        if ($o['kind'] === 'ko') {
            // hráč do volby drží své pole (InjuryResolver) ⇒ omráčený zůstává tam; z davu (bez pole) do rezerv
            $pole = $hrac->getPosition();
            if ($pole !== null) {
                // review 16.10.: withStunned() — omráčený se v tomto kole neotáčí (ř. 703-707)
                $state = $state->withPlayer($hrac->withStunned());
                $events[] = GameEvent::apothecaryUsed($id, 'ko', 'stunned');
                // omráčený položený na volný míč: míč odskočí (ř. 893-898)
                $mic = $state->getBall();
                if ($mic->isHeld() === false && $mic->getPosition()?->equals($pole) === true) {
                    $odraz = $this->ballResolver->resolveBounce($state, $pole);
                    $state = $odraz['state'];
                    $events = array_merge($events, $odraz['events']);
                }
            } else {
                $state = $state->withPlayer($hrac->withState(PlayerState::OFF_PITCH)->withPosition(null));
                $events[] = GameEvent::apothecaryUsed($id, 'ko', 'reserves');
            }

            return $hotovo($state);
        }

        // Casualty: Badly Hurt rovnou do rezerv, jinak druhý hod a volba kouče
        $prvni = CasualtyResult::from((string) $o['result']);
        if ($prvni === CasualtyResult::BADLY_HURT) {
            $events[] = GameEvent::apothecaryUsed($id, $prvni->value, $prvni->value);

            return $hotovo($state->withPlayer($hrac->withState(PlayerState::OFF_PITCH)->withPosition(null)));
        }
        $druhy = $this->injuryResolver->rollCasualty($this->dice)['result'];
        if ($druhy === $prvni) {
            $events[] = GameEvent::apothecaryUsed($id, $prvni->value, $prvni->value);

            return $hotovo($state);
        }

        return new ActionResult(
            $state->withPendingApothecary($pending->withChoice($id, [$prvni->value, $druhy->value])),
            true,
            false,
            $events,
        );
    }
}
