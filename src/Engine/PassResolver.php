<?php

declare(strict_types=1);

namespace App\Engine;

use App\Engine\Action\MoveHandler;
use App\Enum\RollType;
use App\ValueObject\Raw;
use App\DTO\ActionResult;
use App\DTO\BallState;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\PassRange;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Enum\Weather;
use App\ValueObject\Position;

final class PassResolver
{
    public function __construct(
        private readonly DiceRollerInterface $dice,
        private readonly TacklezoneCalculator $tzCalc,
        private readonly ScatterCalculator $scatterCalc,
        private readonly BallResolver $ballResolver,
        // P363: pohyb Pass Block s úhyby (`MoveHandler::uhyb`). Povinný (review 12. 12. 2026, L6): dřív záložní vlastní
        //   MoveHandler s holým InjuryResolverem bez háčků lékárníka.
        MoveHandler $moveHandler,
        // P294 review nález 5: kouč-člověk (strany + odpovědi z přehrání) z ActionResolveru; výchozí = nikdo (testy)
        private readonly Coach $coach = new Coach(),
    ) {
        $this->passBlock = new PassBlockResolver($tzCalc, $moveHandler, $coach);
    }

    private readonly PassBlockResolver $passBlock;

    /**
     * @param array<string, mixed> $params {playerId, targetX, targetY}
     */
    public function resolve(GameState $state, array $params): ActionResult
    {
        $playerId = Raw::int($params, 'playerId');
        $targetX = Raw::int($params, 'targetX');
        $targetY = Raw::int($params, 'targetY');
        $target = new Position($targetX, $targetY);

        $thrower = $state->requirePlayer($playerId);
        $from = $thrower->requirePosition();

        // Pásmo, vánice a Hail Mary (r. 8164-8171) — jedno místo pro přihrávku, bombu i validátor (P265).
        ['range' => $range, 'hailMary' => $isHailMary, 'chyba' => $chyba] = ThrowTarget::posud($state, $thrower, $from, $target);
        if ($chyba !== null) {
            throw new \InvalidArgumentException($chyba);
        }

        // Animosity (ř. 7796-7811): přihrávka spoluhráči jiné rasy. Na 1 míč zůstane (akce propadla, turnover není), nebo
        //   kouč přesměruje na spoluhráče téže rasy (legální cíl z `Animosity::kandidati`). ZMĚNĚNO 25. 12. 2026 — dřív
        //   hod PŘED kontrolou cíle a bez přesměrování; C++ to nemělo vůbec.
        $animosityEvents = [];
        $receiver = $state->getPlayerAtPosition($target);
        if ($receiver !== null && $receiver->getTeamSide() === $thrower->getTeamSide()) {
            ['state' => $state, 'komu' => $komu] = Animosity::hod($this->dice, $this->coach, $state, $thrower, $receiver, false, $animosityEvents);
            $thrower = $state->requirePlayer($thrower->getId());   // P427a: přehoz Pro mění házeče
            if ($komu === null) {
                $activeSide = $thrower->getTeamSide();
                $state = $state->withTeamState($activeSide, $state->getTeamState($activeSide)->withPassUsed());
                $state = $state->withPlayer($thrower->withHasActed(true)->withHasMoved(true));

                return ActionResult::success($state, $animosityEvents);
            }
            if ($komu->getId() !== $receiver->getId()) {
                $target = $komu->requirePosition();
                ['range' => $range, 'hailMary' => $isHailMary] = ThrowTarget::posud($state, $thrower, $from, $target);
            }
        }

        // Strong Arm: reduce effective range by one band (not for HMP)
        if ($range !== null && $thrower->hasSkill(SkillName::StrongArm)) {
            $range = $range->reduced();
        }

        // Mark pass used this turn
        $activeSide = $thrower->getTeamSide();
        $teamState = $state->getTeamState($activeSide);
        $state = $state->withTeamState($activeSide, $teamState->withPassUsed());

        // Mark thrower as acted
        $state = $state->withPlayer($thrower->withHasActed(true)->withHasMoved(true));

        // Hail Mary Pass: special handling
        if ($isHailMary === true) {
            return $this->resolveHailMaryPass($state, $thrower, $from, $target, $animosityEvents);
        }

        // After HMP early return, range is guaranteed non-null
        assert($range !== null);

        // Pass Block (ř. 8338-8360, P363): po změření, před zachycením
        $passBlockResult = $this->passBlock->resolve($state, $thrower, $from, $target, $this->getInterceptionTarget(...), null);
        $state = $passBlockResult['state'];
        $passBlockEvents = $passBlockResult['events'];

        $interceptResult = $this->checkInterceptions($state, $from, $target, $thrower);
        if ($interceptResult['intercepted'] === true) {
            $interceptEvents = array_merge($animosityEvents, $passBlockEvents, $interceptResult['events'], [GameEvent::turnover('Pass intercepted')]);
            return ActionResult::turnover($interceptResult['state'], $interceptEvents);
        }

        // Accuracy roll with reroll support
        $accuracyTarget = $this->getAccuracyTarget($state, $thrower, $range);
        $passModifier = self::passRollModifier($this->tzCalc, $state, $thrower, $range);
        $events = array_merge($animosityEvents, $passBlockEvents, $interceptResult['events']);
        ['roll' => $roll, 'fumble' => $fumble, 'accurate' => $accurate] = $this->hodSPrehozem($state, $thrower, $from, $target, $range, $accuracyTarget, $passModifier, $activeSide, true, $events);

        // ⭐ PRIDANO 15.09.2026 -- Safe Throw (r. 8440-8443): "if this player
        //   fumbles a pass on any roll other than a natural 1 then he manages to
        //   keep hold of the ball instead of suffering a fumble and the team
        //   does not suffer a turnover." Pred opravou fumble jinak nez 1 neexistoval.
        if ($this->safeThrowKeeps($thrower, $roll, $fumble) === true) {
            $events[] = GameEvent::safeThrow($playerId, $roll, true);
            return ActionResult::success($state, $events);
        }

        // Handle fumble
        if ($fumble === true) {
            $events[] = GameEvent::turnover('Fumbled pass');

            // Ball bounces from thrower position
            $state = $state->withBall(BallState::onGround($from));
            $bounceResult = $this->ballResolver->resolveBounce($state, $from);
            $events = array_merge($events, $bounceResult['events']);

            return ActionResult::turnover(
                $bounceResult['state'],
                $events,
            );
        }

        // Kam míč dopadne: přesná přihrávka na cílové pole, nepřesná se třikrát rozptýlí (ř. 735-740).
        $landingPos = $target;
        if ($accurate === false) {
            ['state' => $state, 'events' => $events, 'landing' => $landingPos] = $this->scatterFrom($state, $target, $events);
        }
        if ($landingPos !== null) {
            $landingResult = $this->ballResolver->resolveLanding($state, $landingPos, accuratePass: $accurate, rerollSide: $activeSide);
            $events = array_merge($events, $landingResult['events']);
            $state = $landingResult['state'];
        }

        // Check if own team ended up with the ball
        if ($this->ballCaughtByTeam($state, $activeSide) === false) {
            $events[] = GameEvent::turnover('Pass not caught');
            return ActionResult::turnover($state, $events);
        }

        return ActionResult::success($state, $events);
    }

    /**
     * P256 (review dávky 7.11.2026): modifikátory hodu pro bombu a hod spoluhráčem z pásma pravítka — Strong Arm
     * posune pásmo (r. 8522-8524), zbytek jako přihrávka (passRollModifier: zóny/NoS, DP, Very Sunny, Accurate).
     * Bomba „using the rules for throwing the ball“ (r. 7952-7958), TTM „exactly the same … except subtract 1“
     * (r. 8605-8607, −1 přičte volající). Přihrávka si Strong Arm posouvá sama v resolve(). Parita s C++ throwRollMods.
     */
    public function getThrowRollModifierForRulerBand(GameState $state, MatchPlayerDTO $thrower, PassRange $rulerBand): int
    {
        return self::modifikatorHoduZPasma($this->tzCalc, $state, $thrower, $rulerBand);
    }

    /** Totéž bez instance resolveru — pro odhad AI (P418i-1, BombTarget::odhad). */
    public static function modifikatorHoduZPasma(TacklezoneCalculator $tzCalc, GameState $state, MatchPlayerDTO $thrower, PassRange $rulerBand): int
    {
        $band = $thrower->hasSkill(SkillName::StrongArm) ? $rulerBand->reduced() : $rulerBand;
        return self::passRollModifier($tzCalc, $state, $thrower, $band);
    }

    public function getAccuracyTarget(GameState $state, MatchPlayerDTO $thrower, PassRange $range): int
    {
        $ag = $thrower->getStats()->getAgility();

        return AgilityRoll::cil($ag, self::passRollModifier($this->tzCalc, $state, $thrower, $range));
    }

    /**
     * Soucet modifikatoru K HODU na prihravku (kladny = pomaha).
     *
     * ⭐ ROZDELENO 15.09.2026 z `getAccuracyTarget()`: cil hodu staci na
     *   "presne / nepresne", ale FUMBLE podle pravidel nezavisi na cili --
     *   r. 1740-1745: "if the D6 roll for a pass is 1 or less before OR AFTER
     *   MODIFICATION". Na to je potreba modifikator samotny.
     */
    private static function passRollModifier(TacklezoneCalculator $tzCalc, GameState $state, MatchPlayerDTO $thrower, PassRange $range): int
    {
        $pos = $thrower->getPosition();
        $tz = 0;
        if ($pos !== null && $thrower->hasSkill(SkillName::NervesOfSteel) === false) {
            $tz = $tzCalc->countTacklezones($state, $pos, $thrower->getTeamSide());
        }

        $modifier = $range->modifier() - $tz;
        // Disturbing Presence: +1 per DP enemy within 3 squares
        if ($pos !== null) {
            $modifier -= $tzCalc->countDisturbingPresence($state, $pos, $thrower->getTeamSide());
        }

        // Weather modifier: +1 for Very Sunny
        // ⛔⛔ OPRAVENO 15.09.2026 -- do dneska tu byl i Pouring Rain a Blizzard.
        //   `rules_bb2016.txt` r. 1482-1494: -1 k PRIHRAVCE dava JEN Very Sunny.
        //   Pouring Rain patri k chytani, zvedani a intercepci; Blizzard nema
        //   modifikator vubec, jen povoluje pouze quick a short prihravky.
        if ($state->getWeather() === Weather::VERY_SUNNY) {
            $modifier--;
        }

        // OPRAVENO 10.11.2026 (P275, audit goblinů) — Stunty se tu nečetl. Ř. 8533-8534: „must subtract 1 from the
        //   roll when they pass“; bomba se hází jako míč (ř. 7952-7953) ⇒ přihrávka, bomba i odhad AI. C++ throwRollMods.
        if ($thrower->hasSkill(SkillName::Stunty) === true) {
            $modifier--;
        }

        // ⛔⛔ ODEBRANO 14.09.2026 -- SKILL `Pass` SE POCITAL DVAKRAT.
        //   `rules_bb2016.txt` r. 8335-8337: "A player with the Pass skill is
        //   allowed to RE-ROLL the D6 if he throws an inaccurate pass or
        //   fumbles." Je to opakovani hodu, NE modifikator.
        //   Ten re-roll engine UZ MA a ma ho spravne -- `PassResolver:127`.
        //   Zdejsi `-1` byla druha porce tehoz skillu.
        //   ⭐ TRETI VYSKYT TEHOZ VZORCE ZA JEDEN DEN (po `Dodge` a po
        //   dvojici u Mighty Blow): skill, ktery dava RE-ROLL, byl zapsany
        //   jako modifikator, a opakovani hodu se pridalo pozdeji vedle nej.
        //   ⚠️ Provereny i ostatni: `Catch` a `Sure Hands` maji jen re-roll
        //   (spravne), `Accurate` je modifikator a tim i ma byt.

        // Accurate: -1 to target
        if ($thrower->hasSkill(SkillName::Accurate) === true) {
            $modifier++;
        }

        return $modifier;
    }

    /**
     * Hod přihrávky a přehoz nepřesného hodu: Pass zdarma, jinak Pro → týmový přehoz (`$tymovy`; ThrowReroll::reroll, společné
     * s bombou a hodem hráčem; ⛔ OPRAVA 18.09.2026, ř. 8381-8387, 926: Pro jen na nepřehozenou kostku, po Pro týmový přehoz jen
     * hodu Pro). OPRAVENO 6.11.2026 (P252, review P247) — přehazoval se i fumble, který Safe Throw podrží (ř. 8440-8443); nový
     * hod mohl dát přirozenou 1 = skutečný fumble a turnover. Parita s C++ P78 (`inaccurateFirst`). Běžná přihrávka i Dump-Off.
     * `$state` a `$thrower` se po přehozu aktualizují (utracený přehoz).
     *
     * @param list<GameEvent> $events
     * @return array{roll: int, fumble: bool, accurate: bool}
     */
    private function hodSPrehozem(GameState &$state, MatchPlayerDTO &$thrower, Position $from, Position $target, PassRange $range, int $cil, int $modifikator, TeamSide $strana, bool $tymovy, array &$events): array
    {
        $hod = $this->hodPrihravky($thrower, $from, $target, $range, $cil, $modifikator, $events);
        if ($hod['accurate'] === true || $this->safeThrowKeeps($thrower, $hod['roll'], $hod['fumble']) === true) {
            return $hod;
        }
        $res = ThrowReroll::reroll($this->dice, $state, $thrower, $strana, $tymovy, $events, $this->coach, RollType::PASS, $hod['roll'], $cil, SkillName::Pass);
        $state = $res['state'];
        $thrower = $res['thrower'];

        return $res['rerolled'] === true ? $this->hodPrihravky($thrower, $from, $target, $range, $cil, $modifikator, $events) : $hod;
    }

    /**
     * Hod na přihrávku a jeho záznam — jedno místo pro první hod, přehoz i Dump-Off (dřív třikrát). OPRAVENO 7.11.2026
     * (P261) — „přesná“ se počítala bez upraveného fumble; fumble i po modifikátorech (r. 1740-1745) není přesná.
     *
     * @param list<GameEvent> $events
     * @return array{roll: int, fumble: bool, accurate: bool}
     */
    private function hodPrihravky(MatchPlayerDTO $thrower, Position $from, Position $target, PassRange $range, int $cil, int $modifikator, array &$events): array
    {
        $roll = $this->dice->rollD6();
        $fumble = $this->jeFumble($roll, $modifikator);
        $accurate = $fumble === false && $roll >= $cil;
        $events[] = GameEvent::passAttempt($thrower->getId(), (string) $from, (string) $target, $range->value, $cil, $roll, $fumble ? 'fumble' : ($accurate ? 'accurate' : 'inaccurate'));

        return ['roll' => $roll, 'fumble' => $fumble, 'accurate' => $accurate];
    }

    /** Safe Throw (r. 8440-8443): fumble jinak než přirozenou 1 hráč podrží — jedno místo pro přehoz i výsledek. */
    private function safeThrowKeeps(MatchPlayerDTO $thrower, int $roll, bool $fumble): bool
    {
        return $fumble && $roll !== 1 && $thrower->hasSkill(SkillName::SafeThrow);
    }

    /**
     * ⛔⛔ OPRAVENO 15.09.2026 -- fumble byl jen prirozena 1.
     *   r. 1740-1745: "1 or less before or after modification".
     */
    private function jeFumble(int $roll, int $modifier): bool
    {
        return $roll === 1 || $roll + $modifier <= 1;
    }

    /**
     * Cil hodu na intercepci: 7 - AG + 2 (pokus) + zony + DP + dest - skilly, 2-6.
     *
     * ⛔⛔ OPRAVENO 15.09.2026 -- do dneska tu bylo jen `7 - AG + 2` a Very Long Legs.
     *   `rules_bb2016.txt`:
     *     r. 1800-1802  -1 za kazdou souperovu zonu na zachycujicim
     *     r. 8315-8317  ... kterou Nerves of Steel ignoruje
     *     r. 8050-8058  -1 za kazdeho souperova Disturbing Presence do 3 poli
     *     r. 1488       Pouring Rain -1
     *     r. 8104-8106  Extra Arms +1 k hodu
     *     r. 8655-8657  Very Long Legs +1 k hodu
     *   Pravidla pisou modifikatory k HODU; tady se pricitaji k CILI s opacnym
     *   znamenkem. Prirozena 1 selze a 6 uspeje (r. 1777-1779) = orez na 2-6.
     *   ⭐ Verejne kvuli kouci (PHP37) -- ten intercepci dosud nepocita vubec.
     */
    public function getInterceptionTarget(GameState $state, MatchPlayerDTO $interceptor): int
    {
        return self::cilZachyceni($this->tzCalc, $state, $interceptor);
    }

    /** Totéž bez instance resolveru — pro odhad AI (P418i-1, BombTarget::odhad). */
    public static function cilZachyceni(TacklezoneCalculator $tzCalc, GameState $state, MatchPlayerDTO $interceptor): int
    {
        $mod = -2;   // zachycení −2; dál modifikátory hodu (+ pomáhá)
        $pos = $interceptor->getPosition();

        if ($pos !== null) {
            if ($interceptor->hasSkill(SkillName::NervesOfSteel) === false) {
                $mod -= $tzCalc->countTacklezones($state, $pos, $interceptor->getTeamSide());
            }
            $mod -= $tzCalc->countDisturbingPresence($state, $pos, $interceptor->getTeamSide());
        }

        if ($state->getWeather() === Weather::POURING_RAIN) {
            $mod--;
        }
        if ($interceptor->hasSkill(SkillName::ExtraArms) === true) {
            $mod++;
        }
        if ($interceptor->hasSkill(SkillName::VeryLongLegs) === true) {
            $mod++;
        }

        return AgilityRoll::cil($interceptor->getStats()->getAgility(), $mod);
    }

    /**
     * P271 (9.11.2026, nalezeno při P264; parita s C++ pass_handler.cpp pickInterceptor, tam opraveno 10.08.).
     * Kdo smí zachytit (r. 1761-1771): stojí, má zónu, má ruce, přes jeho pole přejde pravítko (má šířku — střed pole
     * nejvýš jedno pole od čáry házeč→cíl) a je blíž k házeči i k cíli, než je házeč od cíle. Zkusí jen jeden — ten
     * s nejvyšší šancí (uživatel 15.09.), při shodě ten s Catch. OPRAVENO: dřív jen pole Bresenhamovy čáry a bez
     * podmínky vzdáleností.
     */
    public function najdiZachycujiciho(GameState $state, MatchPlayerDTO $thrower, Position $from, Position $to): ?MatchPlayerDTO
    {
        return self::zachycujici($this->tzCalc, $state, $thrower, $from, $to);
    }

    /** Totéž bez instance resolveru — pro odhad AI (P418i-1, BombTarget::odhad). */
    public static function zachycujici(TacklezoneCalculator $tzCalc, GameState $state, MatchPlayerDTO $thrower, Position $from, Position $to): ?MatchPlayerDTO
    {
        $kandidati = array_filter(
            $state->getPlayersOnPitch($thrower->getTeamSide()->opponent()),
            static fn(MatchPlayerDTO $p): bool => self::smiZachytit($p, $from, $to),
        );
        // nejnižší cíl hodu; shoda: přednost Catch, pak nižší id (review 9.11.: výslovně, ať nerozhoduje pořadí hráčů
        //   — parita s C++). Pole se porovnávají po složkách. Pole házeče i cíle vyřadí vzdálenost (není blíž než délka).
        $klic = static fn(MatchPlayerDTO $p): array => [self::cilZachyceni($tzCalc, $state, $p), $p->hasSkill(SkillName::Catch) === false, $p->getId()];
        usort($kandidati, static fn(MatchPlayerDTO $a, MatchPlayerDTO $b): int => $klic($a) <=> $klic($b));

        return $kandidati[0] ?? null;
    }

    /**
     * Smí hráč zachytit přihrávku z `$from` na `$to` (r. 1761-1771)? Stojí, má zónu i ruce, je blíž k házeči i k cíli,
     * než je délka přihrávky (tím vypadne i pole házeče a cíle), a přes jeho pole přejde pravítko (střed nejvýš pole od
     * čáry). Jedno místo pro výběr zachycujícího i pro legální cíl Pass Block („in a position to attempt an
     * interception“, r. 8347-8348; P363).
     */
    public static function smiZachytit(MatchPlayerDTO $p, Position $from, Position $to): bool
    {
        $delka = $from->distanceTo($to);

        return $p->getState() === PlayerState::STANDING && $p->hasLostTacklezones() === false
            && $p->hasSkill(SkillName::NoHands) === false
            && $p->requirePosition()->distanceTo($from) < $delka && $p->requirePosition()->distanceTo($to) < $delka
            && self::vzdalenostOdCary4($p->requirePosition(), $from, $to) <= 4;
    }

    /**
     * Hod na zachycení: Catch přehodí neúspěch (r. 7993-7995 „fails to make an interception“, P271 — dřív ne),
     * Safe Throw házeče může úspěch zrušit (r. 8434-8440; ne proti Very Long Legs, r. 8657-8659). Stav nemění.
     *
     * @param list<GameEvent> $events
     */
    public function hodZachyceni(GameState $state, MatchPlayerDTO $thrower, MatchPlayerDTO $player, array &$events): bool
    {
        $target = $this->getInterceptionTarget($state, $player);
        $roll = $this->dice->rollD6();
        $success = $roll >= $target;
        if ($success === false && $player->hasSkill(SkillName::Catch)) {
            $events[] = GameEvent::rerollUsed($player->getId(), 'Catch');
            $roll = $this->dice->rollD6();
            $success = $roll >= $target;
        }
        $events[] = GameEvent::interception($player->getId(), $target, $roll, $success);
        if ($success && $thrower->hasSkill(SkillName::SafeThrow) && $player->hasSkill(SkillName::VeryLongLegs) === false) {
            $cilSafeThrow = AgilityRoll::cil($thrower->getStats()->getAgility(), 0);
            $hod = $this->dice->rollD6();
            $saved = $hod >= $cilSafeThrow;
            $events[] = GameEvent::safeThrow($thrower->getId(), $hod, $saved);
            if ($saved === true) {
                $success = false;
            }
        }
        return $success;
    }

    /**
     * Čtverec vzdálenosti středu pole od přímky a→b, ×4 (celá čísla, dělení dolů); jako C++ distSqToSegment4.
     * Jen kolmá vzdálenost: volající bere jen pole blíž k OBĚMA koncům, než je délka přihrávky — kde průmět padne mimo
     * úsečku, je pole od přímky i od obou konců dál než 1 a vypadne tak jako tak (ověřeno výčtem všech poloh na hřišti
     * 12. 12. 2026; dřív zvláštní větve pro konce úsečky, které výsledek nikdy nezměnily).
     */
    private static function vzdalenostOdCary4(Position $p, Position $a, Position $b): int
    {
        $abx = $b->getX() - $a->getX();
        $aby = $b->getY() - $a->getY();
        $krizeni = ($p->getX() - $a->getX()) * $aby - ($p->getY() - $a->getY()) * $abx;

        return intdiv(4 * $krizeni * $krizeni, $abx * $abx + $aby * $aby);
    }

    /**
     * Zachycení přihrávky: kandidát z najdiZachycujiciho (pás pravítka, jen jeden s nejvyšší šancí), hod
     * hodZachyceni; úspěch = míč u zachycujícího (r. 1761-1785). Turnover přidá volající — u Dump-Off žádný není.
     *
     * @return array{intercepted: bool, state: GameState, events: list<GameEvent>}
     */
    private function checkInterceptions(GameState $state, Position $from, Position $to, MatchPlayerDTO $thrower): array
    {
        // OPRAVENO 9.11.2026 (P271) — výběr a hod jsou v najdiZachycujiciho / hodZachyceni (sdílí je bomba, P264).
        $player = $this->najdiZachycujiciho($state, $thrower, $from, $to);
        if ($player === null) {
            return ['intercepted' => false, 'state' => $state, 'events' => []];
        }
        $events = [];
        if ($this->hodZachyceni($state, $thrower, $player, $events) === false) {
            // jen jeden pokus za přihrávku — přihrávka pokračuje
            return ['intercepted' => false, 'state' => $state, 'events' => $events];
        }

        return ['intercepted' => true, 'state' => $state->withBall(BallState::carried($player->requirePosition(), $player->getId())), 'events' => $events];
    }

    /**
     * Resolve Hail Mary Pass: always inaccurate, no interception, scatter 3x from target.
     * Fumble on natural 1.
     *
     * @param list<GameEvent> $predtim události před hodem (Animosity)
     */
    private function resolveHailMaryPass(GameState $state, MatchPlayerDTO $thrower, Position $from, Position $target, array $predtim): ActionResult
    {
        $activeSide = $thrower->getTeamSide();
        $events = [...$predtim, GameEvent::hailMaryPass($thrower->getId(), (string) $from, (string) $target)];

        // Roll D6 for fumble check
        $roll = $this->dice->rollD6();
        if ($roll === 1) {
            // Fumble
            $events[] = GameEvent::passAttempt($thrower->getId(), (string) $from, (string) $target, 'hail_mary', 2, $roll, 'fumble');
            $events[] = GameEvent::turnover('Fumbled Hail Mary pass');
            $state = $state->withBall(BallState::onGround($from));
            $bounceResult = $this->ballResolver->resolveBounce($state, $from);
            $events = array_merge($events, $bounceResult['events']);
            return ActionResult::turnover($bounceResult['state'], $events);
        }

        $events[] = GameEvent::passAttempt($thrower->getId(), (string) $from, (string) $target, 'hail_mary', 2, $roll, 'inaccurate');

        // Always inaccurate: scatter 3 times from target
        ['state' => $state, 'events' => $events, 'landing' => $landingPos] = $this->scatterFrom($state, $target, $events);

        if ($landingPos !== null) {
            $landingResult = $this->ballResolver->resolveLanding($state, $landingPos, rerollSide: $activeSide);
            $events = array_merge($events, $landingResult['events']);
            $state = $landingResult['state'];
        }

        if ($this->ballCaughtByTeam($state, $activeSide) === false) {
            $events[] = GameEvent::turnover('Hail Mary pass not caught');
            return ActionResult::turnover($state, $events);
        }

        return ActionResult::success($state, $events);
    }

    /**
     * Resolve Dump-Off: quick pass before block (Pass / Pro reroll, no team reroll — ř. 8097-8098, 929-933).
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function resolveDumpOff(GameState $state, MatchPlayerDTO $thrower, Position $target, int $blokujici): array
    {
        $from = $thrower->requirePosition();
        $events = [GameEvent::dumpOff($thrower->getId())];

        // OPRAVENO 12. 12. 2026 (P362) — Dump-Off je rychlá přihrávka (ř. 8094 „make a Quick Pass“), dřív šel na
        //   jakoukoli vzdálenost pravítka; a „the normal throwing rules apply“ (ř. 8097-8098) ⇒ i zachycení
        //   (ř. 1761-1785), dřív se nezkoušelo. Turnover nebývá („neither team's turn ends“).
        $range = PassRange::fromOffset($target->getX() - $from->getX(), $target->getY() - $from->getY());
        if ($range !== PassRange::QUICK_PASS) {
            return ['state' => $state, 'events' => $events];
        }
        // P363: „Players with Pass Block may use this skill against a Dump Off pass“ (ř. 8356-8357); hráč blokujícího
        //   týmu srážen ve vlastním tahu ⇒ turnover, až se dohraje přihrávka i blok (`GameState::turnoverPoAkci`)
        $pb = $this->passBlock->resolve($state, $thrower, $from, $target, $this->getInterceptionTarget(...), $blokujici);
        $state = $pb['srazenVeSvemTahu'] === true ? $pb['state']->withTurnoverPoAkci(true) : $pb['state'];
        $events = array_merge($events, $pb['events']);
        $zachyceni = $this->checkInterceptions($state, $from, $target, $thrower);
        $events = array_merge($events, $zachyceni['events']);
        if ($zachyceni['intercepted'] === true) {
            return ['state' => $zachyceni['state'], 'events' => $events];
        }

        $accuracyTarget = $this->getAccuracyTarget($state, $thrower, $range);
        $passModifier = self::passRollModifier($this->tzCalc, $state, $thrower, $range);
        // OPRAVENO 19. 12. 2026 (audit parity, nález 2) — Dump-Off se házel jen jednou („no rerolls“). „The normal throwing
        //   rules apply“ (ř. 8097-8098) ⇒ nepřesný hod smí přehodit Pass (ř. 8335-8337), jinak Pro (ř. 8378), jako běžná
        //   přihrávka; týmový přehoz ne: házející tým není na tahu (ř. 929-933). C++ `resolveDumpOff` (pass_handler.cpp).
        ['roll' => $roll, 'fumble' => $fumble, 'accurate' => $accurate] = $this->hodSPrehozem($state, $thrower, $from, $target, $range, $accuracyTarget, $passModifier, $thrower->getTeamSide(), false, $events);

        // Safe Throw plati i pro dump-off -- je to prihravka (r. 8440-8443).
        if ($this->safeThrowKeeps($thrower, $roll, $fumble) === true) {
            $events[] = GameEvent::safeThrow($thrower->getId(), $roll, true);
            return ['state' => $state, 'events' => $events];
        }

        if ($fumble === true) {
            // Ball bounces from thrower
            $state = $state->withBall(BallState::onGround($from));
            $bounceResult = $this->ballResolver->resolveBounce($state, $from);
            $events = array_merge($events, $bounceResult['events']);
            return ['state' => $bounceResult['state'], 'events' => $events];
        }

        $landingPos = $target;
        if ($accurate === false) {
            ['state' => $state, 'events' => $events, 'landing' => $landingPos] = $this->scatterFrom($state, $target, $events);
            if ($landingPos === null) {
                return ['state' => $state, 'events' => $events];
            }
        }

        // OPRAVENO 2. 11. 2026 (recenze P239 LOW-1) — tady nebyl týmový přehoz pro nikoho („Dump-Off se hází
        //   v soupeřově tahu“). Pravidla ř. 929-933: přehoz smí hráč týmu na tahu "during their own turn" — házející
        //   tým ho nemá, ale hráč BLOKUJÍCÍHO týmu (na tahu), který rozptýlený Dump-Off chytá skokem (Diving Catch),
        //   ano. ⇒ přehoz smí jen tým na tahu.
        // Přesný Dump-Off = přesná přihrávka ("the normal throwing rules apply", ř. 8097-8098):
        //   chytání +1 (ř. 891) a Diving Catch na cílovém poli +1 (ř. 8063-8064). Do P223 jen +1
        //   bez Diving Catch.
        $landingResult = $this->ballResolver->resolveLanding($state, $landingPos, accuratePass: $accurate, rerollSide: $state->getActiveTeam());
        return ['state' => $landingResult['state'], 'events' => array_merge($events, $landingResult['events'])];
    }

    /**
     * Nepřesná přihrávka: trojí rozptyl od cíle; míč mimo hřiště ⇒ vhazování (ř. 735-740) a `landing` null.
     * R37 (8.12.2026): dřív třikrát (přihrávka, Hail Mary, Dump-Off).
     *
     * @param list<GameEvent> $events
     * @return array{state: GameState, events: list<GameEvent>, landing: ?Position}
     */
    private function scatterFrom(GameState $state, Position $target, array $events): array
    {
        [$landingPos, $lastOnPitch] = $this->scatterMissedPass($target);
        if ($landingPos->isOnPitch() === true) {
            return ['state' => $state, 'events' => $events, 'landing' => $landingPos];
        }
        $state = $state->withBall(BallState::onGround($lastOnPitch));
        $throwIn = $this->ballResolver->resolveThrowIn($state, $lastOnPitch, $landingPos);

        return ['state' => $throwIn['state'], 'events' => array_merge($events, $throwIn['events']), 'landing' => null];
    }

    /**
     * Nepresna prihravka: trikrat rozptyl po jednom poli (rules_bb2016 r. 735-740, 271-273).
     * Jakmile mic opusti hriste, dalsi rozptyly se nehazi -- jde „immediately" do throw-inu
     * od posledniho pole na hristi (r. 868-871).
     *
     * @return array{Position, Position} [kam mic doletel, posledni pole na hristi]
     */
    private function scatterMissedPass(Position $target): array
    {
        $pos = $target;
        for ($i = 0; $i < 3; $i++) {
            $next = $this->scatterCalc->scatterOnce($pos, $this->dice->rollD8());
            if ($next->isOnPitch() === false) {
                return [$next, $pos];
            }
            $pos = $next;
        }

        return [$pos, $pos];
    }

    /** ⭐ 11.09.2026: telo presunuto na `GameState::isBallHeldBy` -- mel to
     *  i `HandOffHandler`, dve kopie jednoho vzorce. */
    private function ballCaughtByTeam(GameState $state, \App\Enum\TeamSide $side): bool
    {
        return $state->isBallHeldBy($side);
    }
}
