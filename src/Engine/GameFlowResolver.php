<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\BallState;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\PendingRefereeDTO;
use App\DTO\MatchPlayerDTO;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\Weather;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;

final class GameFlowResolver
{
    public function __construct(
        private readonly DiceRollerInterface $dice,
        // P294 review nález 5: kouč-člověk (strany + odpovědi z přehrání) z ActionResolveru; výchozí = nikdo (testy)
        private readonly Coach $coach = new Coach(),
    ) {}

    /**
     * P291: odpověď kouče na otázku rozhodčího u tajné zbraně na konci drive; pak otázka na dalšího z fronty.
     *
     * @param array{bribe: bool, argue: bool} $volba
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function resolveRefereeAnswer(GameState $state, array $volba): array
    {
        $pending = $state->getPendingReferee() ?? throw new \InvalidArgumentException('No pending referee question');
        $events = [];
        $state = $this->vyloucitTajnouZbran($state->withPendingReferee(null), $pending->getPlayerId(), $volba, $events);
        $state = $this->dalsiOtazkaRozhodciho($state, $pending->getQueue(), $events);

        return ['state' => $state, 'events' => $events];
    }

    /**
     * Check if a touchdown has occurred.
     * Standing player carrying ball in opponent's end zone.
     */
    public function checkTouchdown(GameState $state): ?TeamSide
    {
        $ball = $state->getBall();
        if ($ball->isHeld() === false) {
            return null;
        }

        $carrierId = $ball->getCarrierId();
        if ($carrierId === null) {
            return null;
        }

        $carrier = $state->getPlayer($carrierId);
        if ($carrier === null || $carrier->getState() !== PlayerState::STANDING) {
            return null;
        }

        $pos = $carrier->getPosition();
        if ($pos === null) {
            return null;
        }

        // Home team scores in away end zone (x=25), away team scores in home end zone (x=0)
        if ($carrier->getTeamSide() === TeamSide::HOME && $pos->getX() === Position::PITCH_WIDTH - 1) {
            return TeamSide::HOME;
        }
        if ($carrier->getTeamSide() === TeamSide::AWAY && $pos->getX() === 0) {
            return TeamSide::AWAY;
        }

        return null;
    }

    /**
     * Apply touchdown: increment score, transition to TOUCHDOWN phase.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function resolveTouchdown(GameState $state, TeamSide $scoringTeam): array
    {
        $teamState = $state->getTeamState($scoringTeam);
        $newTeamState = $teamState->withScore($teamState->getScore() + 1);
        $state = $state->withTeamState($scoringTeam, $newTeamState);

        $carrierId = $state->getBall()->getCarrierId();
        $events = [GameEvent::touchdown($carrierId ?? 0, $teamState->getName())];

        return ['state' => $state, 'events' => $events];
    }

    /**
     * Ukazatele kol při touchdownu (P355, 10. 12. 2026; převod C++ `action_resolver.cpp` a `finishKickoff`, review V1
     * 2. 10.). Dřív PHP neposouval nic.
     * - Skóruje soupeř týmu na tahu a tah nepřešel turnoverem (nosič zatlačený do zóny): ř. 997-1004 „Scoring in the
     *   opponent's turn … must move their Turn marker one space along the Turn track“ ⇒ skórující +1.
     * - Skóruje tým na tahu po turnoveru (míč odskočil spoluhráči v zóně): `END_TURN` už soupeři připsal kolo, které
     *   nezačne (začne až výkopem) ⇒ soupeř −1.
     * - Soupeř skóruje po turnoveru: `END_TURN` mu kolo připsal = posunutá značka, nic navíc.
     * - Dopad výkopu (`$priVykopu`: po Blitz! chytí kopající v koncové zóně přijímajících, i když bonusové kolo skončilo
     *   turnoverem): kopající skóruje mimo své kolo ⇒ +1; přijímajícím výkop připsal kolo, které nezačne ⇒ −1.
     */
    public function ukazatelPriTouchdownu(GameState $state, TeamSide $skoruje, TeamSide $naTahu, bool $priVykopu, bool $poTurnoveru): GameState
    {
        $posun = static fn(GameState $s, TeamSide $kdo, int $o): GameState
            => $s->withTeamState($kdo, $s->getTeamState($kdo)->withTurnNumber($s->getTeamState($kdo)->getTurnNumber() + $o));

        if ($priVykopu === true) {
            return $posun($posun($state, $skoruje, 1), $skoruje->opponent(), -1);
        }
        if ($skoruje !== $naTahu && $poTurnoveru === false) {
            return $posun($state, $skoruje, 1);
        }
        if ($skoruje === $naTahu && $poTurnoveru === true) {
            return $posun($state, $skoruje->opponent(), -1);
        }

        return $state;
    }

    /**
     * Transition from TOUCHDOWN to SETUP.
     * Scoring team kicks off next. Reset players.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function resolvePostTouchdown(GameState $state, TeamSide $scoringTeam): array
    {
        // Check if we have remaining turns
        if ($this->hasRemainingTurns($state) === false) {
            if ($state->getHalf() >= 2) {
                $state = $state->withPhase(GamePhase::GAME_OVER);
                return ['state' => $state, 'events' => [
                    GameEvent::gameOver(
                        $state->getHomeTeam()->getName(),
                        $state->getHomeTeam()->getScore(),
                        $state->getAwayTeam()->getName(),
                        $state->getAwayTeam()->getScore(),
                    ),
                ]];
            }

            // Half time
            return $this->resolveHalfTime($state);
        }

        // Secret Weapon: eject players with Secret Weapon at end of drive
        $swEvents = [];
        $state = $this->ejectSecretWeapons($state, $swEvents);

        // ⛔ DOPLNENO 16.09.2026: hody na navrat KO hracu patri i sem (r. 1007-1012),
        //   engine je delal jen o polocase.
        // ⚠️ Poradi: heat se hazi, DOKUD hraci jeste stoji na hristi -- po
        //   `resetPlayersForSetup` uz je hriste prazdne a hazelo by se za nikoho.
        $state = $this->hodyNaSwelteringHeat($state, $swEvents);
        $state = $this->hodyNaNavratKo($state, $swEvents);

        // Reset for new kickoff - scoring team kicks
        // OPRAVENO 10. 12. 2026 (P354) -- komentář tu sliboval „the scoring team kicks off“, ale kopající se neměnil:
        //   po touchdownu kopal pořád tým z hodu mincí a skórující dostal míč znovu. Ř. 1014-1015: „When play is
        //   restarted after a touchdown, the scoring team is always the one to kick off.“
        $state = $this->resetPlayersForSetup($state)->zacatekRozestaveni($scoringTeam);

        return ['state' => $state, 'events' => $swEvents];
    }

    /**
     * ⭐ BALIK G 24.09.2026 -- SWELTERING HEAT, `rules_bb2016.txt` r. 1477-1481:
     *   "It's so hot and humid that some players collapse from heat exhaustion.
     *   Roll a D6 for each player on the pitch AT THE END OF A DRIVE. On a roll
     *   of 1 the player collapses and MAY NOT BE SET UP for the next kick-off."
     *
     * ⛔ Do 24.09. to `KickoffResolver` delal PRI VYKOPU a jinak: jeden D6 na tym,
     *   nahodne vybrana obet, a poslal ji do KO. Nesedelo ani kdy, ani za koho,
     *   ani kam -- KO ma navratovy hod (4+), heat exhaustion zadny nema.
     *
     * ⭐ Hazi se za KAZDEHO hrace NA HRISTI, tedy i za lezici a omracene --
     *   pravidlo rika "each player on the pitch", ne "each standing player".
     *
     * Vzor: C++ `engine/src/game_simulator.cpp:389-393`.
     *
     * @param list<GameEvent> $events
     */
    private function hodyNaSwelteringHeat(GameState $state, array &$events): GameState
    {
        if ($state->getWeather() !== Weather::SWELTERING_HEAT) {
            return $state;
        }

        foreach ($state->getPlayers() as $player) {
            if ($player->getState()->isOnPitch() === false) {
                continue;
            }
            if ($this->dice->rollD6() !== 1) {
                continue;
            }

            $state = $state->withPlayer($player->withOutNextSetup(true));
            $teamName = $state->getTeamState($player->getTeamSide())->getName();
            $events[] = GameEvent::swelteringHeat($player->getId(), $player->getName(), $teamName);
        }

        return $state;
    }

    /**
     * Hody na navrat KO hracu: 1 D6 za kazdeho KO hrace, na 4+ jde do rezerv.
     *
     * ⭐ 16.09.2026: `rules_bb2016.txt` r. 1007-1012 -- "After a touchdown has been
     *   scored, AND at the start of the second half ... each coach should roll one D6
     *   for each KO'd player ... On a roll of 4, 5 or 6 the player is fit enough to
     *   return to play." ⇒ NEJEN o polocase, ale i po KAZDEM touchdownu.
     *
     * @param list<GameEvent> $events
     */
    private function hodyNaNavratKo(GameState $state, array &$events): GameState
    {
        foreach ($state->getPlayers() as $player) {
            if ($player->getState() !== PlayerState::KO) {
                continue;
            }
            $roll = $this->dice->rollD6();
            $success = $roll >= 4;
            $events[] = GameEvent::koRecovery($player->getId(), $roll, $success);

            if ($success === true) {
                // Hrac se vraci do rezerv (OFF_PITCH, pripraven k rozestaveni)
                $state = $state->withPlayer(
                    $player->withState(PlayerState::OFF_PITCH)->withPosition(null),
                );
            }
        }

        return $state;
    }

    /**
     * Resolve half-time: KO recovery, reset, swap sides.
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function resolveHalfTime(GameState $state): array
    {
        $events = [GameEvent::halfTime($state->getHalf())];

        // Secret Weapon: eject players at end of drive
        $state = $this->ejectSecretWeapons($state, $events);

        // ⭐ Polocas je take konec drivu, takze heat patri i sem (viz vyse).
        $state = $this->hodyNaSwelteringHeat($state, $events);
        $state = $this->hodyNaNavratKo($state, $events);

        // Reset all players for new setup
        $state = $this->resetPlayersForSetup($state);

        // Advance to second half
        $state = $state->withHalf(2);

        // Ve druhém poločase kope ten, kdo nekopal úvodní výkop zápasu (ř. 1015-1017), a rozestavuje se první (ř. 314).
        //   OPRAVENO 13. 12. 2026 (review M4) — dřív se rozestavoval napřed přijímající a kopající se odvozoval
        //   z `kickingTeam`, který od P354 po touchdownu patří poslednímu skórujícímu (C++ `openingKickingTeam`).
        $state = $state->zacatekRozestaveni(($state->getUvodniKopajici() ?? throw new \LogicException('Poločas bez úvodního výkopu'))->opponent());

        // Reset turn counters for both teams — P353: 0 začatých kol (dřív 1 ⇒ kopající jen 7 kol, ř. 1034)
        $homeTeam = $state->getHomeTeam()->withTurnNumber(0);
        $awayTeam = $state->getAwayTeam()->withTurnNumber(0);
        $state = $state->withHomeTeam($homeTeam)->withAwayTeam($awayTeam);

        // ⭐ DOPLNENO 16.09.2026: tymove prehozy se o polocase vraci na vychozi pocet
        //   (`rules_bb2016.txt` r. 941-943: "At half time ... their team re-rolls are
        //   restored to their starting level"). Engine je neobnovoval vubec.
        foreach ([TeamSide::HOME, TeamSide::AWAY] as $strana) {
            $tym = $state->getTeamState($strana);
            $state = $state->withTeamState($strana, $tym->withRerolls($tym->getRerollsStart()));
        }

        // Kuchař a po něm Leader (`zacatekPolocasu`) až po návratu přehozů (zisky z 1. poločasu propadly, odebrané se
        //   vrátily; ř. 8259-8262 „at half time after any Master Chef rolls“).
        $state = $this->zacatekPolocasu($state, $events);

        return ['state' => $state, 'events' => $events];
    }

    /**
     * Strip all players from pitch for setup reset.
     */
    public function resetPlayersForSetup(GameState $state): GameState
    {
        // OPRAVENO 11.11.2026 (review P296) -- „pohnul se v tomto kole“ (`movedThisTurn`, P186), otevřený pohyb a ohlášený
        //   blitz přežily konec drivu: po touchdownu hráč, který se v posledním tahu pohnul, v prvním tahu nové série
        //   neblokoval (ř. 674-676 platí jen pro kolo, ve kterém se pohnul), neohlásil Blitz a jeho akce se brala
        //   jako pokračování. Nový drive začíná bez nich.
        $state = $state->withActivePlayer(null);   // i ohlášený blitz (P305)
        foreach ($state->getPlayers() as $player) {
            // Novy drive: "hral v drivu" plati jen pro ten, ktery prave skoncil; "pohnul se v kole" taky.
            if ($player->hasMovedThisTurn() || $player->isPlayedThisDrive()) {
                $player = $player->withMovedThisTurn(false)->withPlayedThisDrive(false);
                $state = $state->withPlayer($player);
            }
            if ($player->getState()->isOnPitch() === true) {
                $state = $state->withPlayer(
                    $player
                        ->withState(PlayerState::OFF_PITCH)
                        ->withPosition(null)
                        ->withHasMoved(false)
                        ->withHasActed(false)
                        // ⭐ „**or the drive ends**" (r. 7986, r. 8575) --
                        //   konec drivu oba pretrvavajici stavy RUSI.
                        ->withRooted(false)
                        ->withBigGuyStupefied(false)
                        ->withLostTacklezones(false)
                        ->withMovementRemaining($player->getStats()->getMovement()),
                );
            }
        }

        return $state;
    }

    /**
     * Secret Weapon: po drivu jde pryc kazdy, kdo v nem HRAL -- "regardless of
     * whether the player is still on the pitch or not" (`rules_bb2016.txt`
     * r. 8451-8454). Tedy i z KO a z rezerv (vytlaceni do davu); zraneni
     * a mrtvi zustavaji zraneni.
     * @param list<GameEvent> $events
     */
    private function ejectSecretWeapons(GameState $state, array &$events): GameState
    {
        $fronta = [];
        foreach ($state->getPlayers() as $player) {
            $stav = $player->getState();
            $hral = $stav->isOnPitch() || $player->isPlayedThisDrive();
            $jesteVeHre = $stav->isOnPitch() || $stav === PlayerState::KO || $stav === PlayerState::OFF_PITCH;
            if ($player->hasSkill(SkillName::SecretWeapon) && $hral && $jesteVeHre) {
                // P291: hráče kouče-člověka rozhodčí vyřídí až po jeho odpovědi (před setupem dalšího drive)
                if ($this->coach->decides($player->getTeamSide()) === true) {
                    $fronta[] = $player->getId();
                    continue;
                }
                $state = $this->vyloucitTajnouZbran($state, $player->getId(), null, $events);
            }
        }

        return $this->dalsiOtazkaRozhodciho($state, $fronta, $events);
    }

    /**
     * P287: protest, pak úplatek (RefereeCall, parita s C++). Zrušený výrok i protest 6 ⇒ zůstává ve hře.
     *
     * @param array{bribe: bool, argue: bool}|null $volba volba kouče-člověka (P291); null = AI
     * @param list<GameEvent> $events
     */
    private function vyloucitTajnouZbran(GameState $state, int $playerId, ?array $volba, array &$events): GameState
    {
        $hrac = $state->requirePlayer($playerId);
        $vyrok = RefereeCall::sendOff($state, $playerId, $hrac->getTeamSide(), false, $this->dice, $events, $volba);
        $state = $vyrok['state'];
        if ($vyrok['outcome'] !== RefereeCall::SENT_OFF) {
            return $state;
        }
        $events[] = GameEvent::secretWeaponEjection($playerId);

        return $state->withPlayer($state->requirePlayer($playerId)->withState(PlayerState::EJECTED)->withPosition(null));
    }

    /**
     * P291: první hráč z fronty, u kterého je co volit, dostane otázku; kde volit nejde, vyloučí se rovnou.
     *
     * @param list<int> $fronta
     * @param list<GameEvent> $events
     */
    private function dalsiOtazkaRozhodciho(GameState $state, array $fronta, array &$events): GameState
    {
        while ($fronta !== []) {
            $id = array_shift($fronta);
            $strana = $state->requirePlayer($id)->getTeamSide();
            $moznosti = RefereeCall::options($state, $strana);
            if ($moznosti !== null) {
                return $state->withPendingReferee(new PendingRefereeDTO($id, false, $moznosti['bribe'], $moznosti['argue'], queue: $fronta));
            }
            $state = $this->vyloucitTajnouZbran($state, $id, null, $events);
        }

        return $state;
    }

    /**
     * Začátek poločasu: Halfling Master Chef (`rules_bb2016.txt` ř. 2883-2891) — tým s kuchařem hodí 3D6, každá 4+
     * ⇒ +1 týmový přehoz a soupeř −1, „only if they have any left to lose“ — a po něm Leader (ř. 8259-8262 „at the
     * start of the game and at half time after any Master Chef rolls“). Volá se na začátku zápasu (po počasí)
     * a o poločase (po návratu přehozů). OPRAVENO 25. 12. 2026 — Leader se dřív na začátku zápasu nepřidával.
     * Oba týmy s kuchařem (rozhodnutí uživatele 25. 12. 2026): kuchař bere jen ze startovních přehozů soupeře, ne
     * z těch, které mu v téže chvíli navařil jeho kuchař ⇒ `nový = start + vlastní − min(soupeřovy, start)`.
     * Pořadí kostek: napřed vykopávající tým poločasu, pak přijímající. Tým bez kuchaře nehází nic.
     * @param list<GameEvent> $events
     */
    public function zacatekPolocasu(GameState $state, array &$events): GameState
    {
        $kopajici = $state->getKickingTeam() ?? throw new \LogicException('Začátek poločasu bez vykopávajícího týmu');
        $poradi = [$kopajici, $kopajici->opponent()];
        $start = [];
        $uspechy = [];
        $hody = [];
        foreach ($poradi as $strana) {
            $start[$strana->value] = $state->getTeamState($strana)->getRerolls();
            $uspechy[$strana->value] = 0;
            if ($state->getTeamState($strana)->hasMasterChef() === true) {
                $hody[$strana->value] = [$this->dice->rollD6(), $this->dice->rollD6(), $this->dice->rollD6()];
                $uspechy[$strana->value] = count(array_filter($hody[$strana->value], static fn(int $h): bool => $h >= 4));
            }
        }
        foreach ($poradi as $strana) {
            $tym = $state->getTeamState($strana);
            $souper = $strana->opponent()->value;
            $odebrano = min($uspechy[$souper], $start[$strana->value]);
            $state = $state->withTeamState($strana, $tym->withRerolls($start[$strana->value] + $uspechy[$strana->value] - $odebrano));
            if (isset($hody[$strana->value]) === true) {
                $events[] = GameEvent::masterChef($tym->getName(), $hody[$strana->value], $uspechy[$strana->value], min($uspechy[$strana->value], $start[$souper]));
            }
        }
        return $this->applyLeaderBonus($state, $events);
    }

    /**
     * Leader (`rules_bb2016.txt` ř. 8259-8268): tým s hráčem s Leader dostane jeden Leader přehoz (i s více Leadery) na
     * začátku zápasu a o poločase po kuchaři. Jen ze `zacatekPolocasu`. Vede se zvlášť (`TeamStateDTO::leaderRerolls`) a
     * nastavuje se znovu (nevyužitý z 1. poločasu nepřibývá — „a single … counter“). Nedává ho Leader zraněný, mrtvý ani
     * vyloučený (do zápasu se nevrátí, použít by ho nešlo); KO ano. Parita s C++ `applyLeaderReroll`.
     * OPRAVENO (LEADER-PHP2) — dřív se přičítal k běžným přehozům (šel použít i bez Leadera na hřišti) a mrtvý ho dával.
     * @param list<GameEvent> $events
     */
    private function applyLeaderBonus(GameState $state, array &$events): GameState
    {
        foreach ([TeamSide::HOME, TeamSide::AWAY] as $side) {
            $hasLeader = false;
            foreach ($state->getPlayers() as $player) {
                if ($player->getTeamSide() === $side && $player->hasSkill(SkillName::Leader)
                    && in_array($player->getState(), [PlayerState::INJURED, PlayerState::DEAD, PlayerState::EJECTED], true) === false) {
                    $hasLeader = true;
                    break;
                }
            }
            $teamState = $state->getTeamState($side);
            $state = $state->withTeamState($side, $teamState->withLeaderRerolls($hasLeader === true ? 1 : 0));
            if ($hasLeader === true) {
                $events[] = GameEvent::leaderBonus($teamState->getName());
            }
        }
        return $state;
    }

    /**
     * Check if the current half has remaining turns for at least one team.
     */
    public function hasRemainingTurns(GameState $state): bool
    {
        $home = $state->getHomeTeam();
        $away = $state->getAwayTeam();

        return $home->getTurnNumber() < 8 || $away->getTurnNumber() < 8;
    }
}
