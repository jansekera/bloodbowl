<?php

declare(strict_types=1);

namespace App\Engine\Action;

use App\Engine\Coach;
use App\DTO\ActionResult;
use App\ValueObject\Raw;
use App\DTO\BallState;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\PendingGrabDTO;
use App\DTO\PendingStandFirmDTO;
use App\Enum\BlockDiceFace;
use App\Enum\GameEventType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\ValueObject\Position;
use App\Engine\BallResolver;
use App\Engine\GfiRoll;
use App\Engine\Pathfinder;
use App\Enum\RollType;
use App\Engine\DiceRollerInterface;
use App\Engine\InjuryResolver;
use App\Engine\ScatterCalculator;
use App\Engine\StrengthCalculator;

final class BallAndChainHandler implements ActionHandlerInterface
{
    private readonly StrengthCalculator $strCalc;

    public function __construct(
        private readonly DiceRollerInterface $dice,
        private readonly InjuryResolver $injuryResolver,
        private readonly BallResolver $ballResolver,
        private readonly ScatterCalculator $scatterCalc,
        private readonly BlockHandler $blockHandler,
        // 12.12.2026 (uživatel „1 ano“): natočení šablony volí kouč-člověk (ř. 7810-7812)
        private readonly Coach $coach = new Coach(),
    ) {
        $this->strCalc = new StrengthCalculator();
    }

    /**
     * @param array<string, mixed> $params {playerId}
     */
    public function resolve(GameState $state, array $params): ActionResult
    {
        $playerId = Raw::int($params, 'playerId');
        $player = $state->actionPlayer($playerId);
        if ($player->hasSkill(SkillName::BallAndChain) === false) {
            throw new \InvalidArgumentException('Player must have Ball & Chain skill');
        }

        return $this->kroky($state, $playerId, 0, [], null);
    }

    /**
     * P224: odpověď kouče na otázku o Grabu uprostřed pohybu B&C -- dokončí rozpracovaný blok
     * (odtlačení podle odpovědi) a pokračuje dalšími kroky. `$volba`: zvolené pole, nebo false.
     */
    public function resumeGrab(GameState $state, PendingGrabDTO $pending, Position|false $volba): ActionResult
    {
        $face = $pending->getFace();
        if ($face === null) {
            throw new \InvalidArgumentException('Pending Grab question has no block face');
        }

        return $this->kroky(
            $state->withPendingGrab(null),
            $pending->getAttackerId(),
            $pending->getStep(),
            [],
            ['target' => $pending->getDefenderId(), 'face' => $face, 'volba' => $volba, 'standFirm' => $pending->getStandFirm()],
        );
    }

    /**
     * P226: odpověď kouče-člověka na Stand Firm uprostřed pohybu B&C -- dokončí rozpracovaný blok
     * nebo odtlačení ležícího (`face` null; s odpověďmi `$odpovedi`) a pokračuje dalšími kroky. Drží-li hráč pole, B&C zůstane
     * na svém poli a krok ho stál (oficiální FAQ 05/2020; povinný follow-up jen na uvolněné pole).
     *
     * @param array<int, bool> $odpovedi
     */
    public function resumeStandFirm(GameState $state, PendingStandFirmDTO $pending, array $odpovedi): ActionResult
    {
        return $this->kroky(
            $state->withPendingStandFirm(null),
            $pending->getAttackerId(),
            $pending->getStep(),
            [],
            ['target' => $pending->getDefenderId(), 'face' => $pending->getFace(), 'volba' => $pending->getGrab(), 'standFirm' => $odpovedi],
        );
    }

    /**
     * Kroky pohybu B&C od kroku `$odKroku`. `$obnoveno`: pokračování po otázce na Grab nebo na
     * Stand Firm (P226) -- krok už je hozený a blok vybraný, zbývá odtlačení.
     *
     * @param list<GameEvent> $events
     * @param array{target: int, face: ?BlockDiceFace, volba: Position|false|null, standFirm: array<int, bool>}|null $obnoveno
     */
    private function kroky(GameState $state, int $playerId, int $odKroku, array $events, ?array $obnoveno): ActionResult
    {
        $player = $state->requirePlayer($playerId);
        $srazenPriBloku = false;
        $ma = $player->getStats()->getMovement();

        // OPRAVENO 14. 12. 2026 (P366a, uživatel „2 a ano“): po krocích MA smí B&C GFI (ř. 7817-7819 „You may then GFI
        //   using the same process if you wish“) — dřív jen MA kroků. Kroky `$ma` a dál jsou GFI (`gfiKrok`).
        for ($step = $odKroku; $step < $ma + Pathfinder::maxGfi($player); $step++) {
            $currentPos = $player->requirePosition();   // vyřazený (dav, sražený) už nejde dál — viz break níž

            if ($obnoveno === null && $step >= $ma) {
                $gfi = $this->gfiKrok($state, $player, $events);
                if ($gfi === 'ne') {
                    break;
                }
                if ($gfi === 'padl') {
                    $events[] = GameEvent::turnover('Ball & Chain failed to Go For It');

                    return ActionResult::turnover($state, $events);
                }
            }

            if ($obnoveno !== null) {   // po otázce kouči se pohyb už neopakuje (kostka padla)
                $occupant = $state->requirePlayer($obnoveno['target']);
                $newPos = $occupant->requirePosition();
            } else {
                // Sablona vhazovani natocena podle volby kouce + D6 (`rules_bb2016.txt`
                //   r. 7829-7833); volba viz `zvolNatoceni`.
                $smer = $this->natoceni($state, $player, $currentPos);
                $direction = $this->dice->rollD6();
                [$dx, $dy] = $this->scatterCalc->templateOffset($smer, $direction);
                $newPos = new Position($currentPos->getX() + $dx, $currentPos->getY() + $dy);

                // Mimo hriste: dav ho zbije jako vytlaceneho (r. 7835-7837) -- hod na
                //   zraneni, ne automaticke KO; turnover to neni (r. 369-370).
                if ($newPos->isOnPitch() === false) {
                    $events[] = GameEvent::ballAndChainMove($playerId, (string) $currentPos, 'off-pitch', $direction);
                    $events[] = GameEvent::crowdSurf($playerId);
                    [$state, $events] = $this->zranitBnc($state, $player, $events, true);
                    $player = $state->getPlayer($playerId);
                    break;
                }

                $occupant = $state->getPlayerAtPosition($newPos);
                $events[] = GameEvent::ballAndChainMove($playerId, (string) $currentPos, (string) $newPos, $direction);
                if ($occupant !== null) {
                    $events[] = GameEvent::ballAndChainBlock($playerId, $occupant->getId());
                }
            }
            if ($occupant !== null) {

                // B&C zustava na svem poli a blokuje odtud (r. 7840-7842); lezici
                //   nebo omraceny v ceste se misto bloku odtlaci a hazi na brneni (r. 7843-7845).
                if ($occupant->getState()->canAct() === true) {
                    $predBlokem = count($events);
                    [$state, $events, $player] = $this->resolveAutoBlock($state, $player, $occupant, $events, $step, $obnoveno);
                    if ($state->getPendingGrab() !== null || $state->getPendingStandFirm() !== null) {
                        return ActionResult::success($state, $events); // P224/P226: čeká otázka kouči
                    }
                    // OPRAVENO 10.11.2026 (P281) — sražený spoluhráč nebyl turnover. B&C blokuje „friend or foe“
                    //   (ř. 7820-7822) a sražený hráč týmu na tahu = turnover (ř. 366-367; vytlačený do davu sražen není).
                    $srazenPriBloku = $occupant->getTeamSide() === $player->getTeamSide() && array_any(
                        array_slice($events, $predBlokem),
                        static fn(GameEvent $e): bool => $e->getType() === GameEventType::PLAYER_FELL->value && $e->getData()['playerId'] === $occupant->getId(),
                    );
                    if ($srazenPriBloku === true) {
                        break;
                    }
                } else {
                    // OPRAVENO 26.10.2026 (review P226, LOW 2) -- odtlačení ležícího běželo bez otázky:
                    //   člověk se Stand Firm v řetězu držel, aniž se ho kdo zeptal (`drziPole` → AI).
                    //   Stand Firm je volba (ř. 8510-8516); ležící sám ho nepoužije (`holdsGround`).
                    //   Do odpovědi se nic nehodí (brnění až po odtlačení), stav je čistý.
                    $obet = $occupant;
                    $odpovedi = $obnoveno['standFirm'] ?? [];
                    [$odtlaceno, $kdo] = $this->blockHandler->sOtazkouNaStandFirm(
                        $odpovedi,
                        fn(): array => $this->odtlacitLeziciho($state, $player, $obet, $events),
                    );
                    if ($kdo !== null) {
                        return ActionResult::success($state->withPendingStandFirm(new PendingStandFirmDTO(
                            $kdo,
                            $playerId,
                            $obet->getId(),
                            null,
                            ...$this->blockHandler->otazkaNaStandFirm($state, $player, $obet, true, $odpovedi, null, false, $kdo),
                            kind: 'bnc',
                            answers: $odpovedi,
                            step: $step,
                        )), $events);
                    }
                    assert($odtlaceno !== null);
                    [$state, $events] = $odtlaceno;
                }
                $obnoveno = null;

                // If player was knocked down during auto-block, stop movement
                $player = $state->getPlayer($playerId);
                if ($player === null || $player->getState() !== PlayerState::STANDING) {
                    $srazenPriBloku = true;
                    break;
                }

                // Povinny follow-up (r. 7845-7847): uvolnilo-li se pole, B&C postoupi.
                if ($state->getPlayerAtPosition($newPos) === null) {
                    $player = $player->withPosition($newPos);
                    $state = $state->withPlayer($player);
                }
            } else {
                $player = $player->withPosition($newPos);
                $state = $state->withPlayer($player);

                // OPRAVENO 10.11.2026 (P280) — míč jen odskočil a B&C šel dál. Vstup na pole s míčem = pokus o zvednutí
                //   (ř. 436-438); No Hands ⇒ „will bounce, and will cause a turnover if it is his team's turn“ (ř. 8320-8322).
                $ball = $state->getBall();
                if ($ball->isHeld() === false && $ball->getPosition() !== null && $ball->getPosition()->equals($newPos)) {
                    $bounceResult = $this->ballResolver->resolveBounce($state, $newPos);
                    $events = array_merge($events, $bounceResult['events']);
                    $state = $bounceResult['state'];
                    $events[] = GameEvent::turnover('Ball & Chain moved onto the ball (No Hands)');

                    return ActionResult::turnover($state, $events);   // příznaky kola vynuluje konec tahu
                }
            }
        }

        // Mark as acted
        $player = $state->getPlayer($playerId);
        if ($player !== null) {
            $state = $state->withPlayer($player->withHasActed(true)->withHasMoved(true));
        }

        // Srazeny pri bloku = hrac tymu na tahu Knocked Down = turnover (r. 368);
        //   dav turnover neni (r. 369-370).
        return $srazenPriBloku
            ? ActionResult::turnover($state, $events)
            : ActionResult::success($state, $events);
    }

    /**
     * Natočení šablony pro další krok: „place the throw-in template over the player facing up or down the pitch or
     * towards either sideline“ (ř. 7810-7812) — volba kouče. Kouče-člověka se ptá (uživatel 12. 12. 2026 „1 ano“; dřív
     * volila AI i za něj), AI volbu doporučí; „nepoužít“ není (natočit se musí).
     *
     * @return array{int, int}
     */
    private function natoceni(GameState $state, MatchPlayerDTO $bnc, Position $odkud): array
    {
        $ai = $this->zvolNatoceni($state, $bnc, $odkud);
        $id = $bnc->getId();
        $nabidka = array_map(static fn(array $s): array => ['playerId' => $id, 'dx' => $s[0], 'dy' => $s[1]], self::SMERY);
        $volba = $this->coach->volba($bnc->getTeamSide(), 'bnc_smer', $nabidka, ['playerId' => $id, 'dx' => $ai[0], 'dy' => $ai[1]], false, $state)
            ?? throw new \LogicException('Ball & Chain template direction cannot be declined');

        return [$volba['dx'], $volba['dy']];
    }

    /**
     * GFI B&C (P366a): volba kouče (otázka `bnc_gfi`, smí odmítnout). AI jde, jen když nejlepší natočení míří na
     * stojícího soupeře (`natoceniSkore` ≥ 0,5) a žádný spoluhráč už nemůže jednat — pád je zranění B&C a turnover,
     * který by ostatním vzal tah. Hod GFI (Sure Feet, Pro, týmový
     * přehoz — `GfiRoll`) PŘED krokem šablonou: B&C nejde na pole, které si vybírá kostka, ale „jde dál“, a pád
     * (ř. 7826-7828 „Knocked Down or Placed Prone roll immediately for injury“) je na poli, kde stojí.
     *
     * @param list<GameEvent> $events
     * @return 'ok'|'ne'|'padl'
     */
    private function gfiKrok(GameState &$state, MatchPlayerDTO &$bnc, array &$events): string
    {
        $id = $bnc->getId();
        $nikdoNeceka = array_all(
            $state->getPlayersOnPitch($bnc->getTeamSide()),
            static fn(MatchPlayerDTO $p): bool => $p->getId() === $id || $p->hasActed() || $p->getState()->canAct() === false,
        );
        $ai = $nikdoNeceka && $this->natoceniSkore($state, $bnc, $bnc->requirePosition())[1] >= 0.5 ? ['playerId' => $id] : null;
        if ($this->coach->volba($bnc->getTeamSide(), 'bnc_gfi', [['playerId' => $id]], $ai, true, $state) === null) {
            return 'ne';
        }
        if (GfiRoll::hodit($this->dice, $this->coach, $state, $bnc, RollType::GFI, $bnc->requirePosition(), $events) === true) {
            return 'ok';
        }
        $events[] = GameEvent::playerFell($id);
        [$state, $events] = $this->zranitBnc($state, $bnc, $events, false);
        $bnc = $state->requirePlayer($id);

        return 'padl';
    }

    /** Natočení šablony: dolů / nahoru po hřišti (x), k jedné / druhé postranní čáře (y). */
    private const array SMERY = [[1, 0], [-1, 0], [0, 1], [0, -1]];

    /**
     * Natoceni sablony pro dalsi krok -- rozhodnuti uzivatele 25.09.: k nejblizsimu
     * stojicimu SOUPERI a vyhnout se VSEM NASIM (i lezicim). Kazde natoceni ma tri
     * mozna pole (po 1/3); skore = stojici soupere - 2 x nasi - dav.
     * Pri shode rozhodne blizkost rovneho pole k nejblizsimu stojicimu souperi.
     *
     * @return array{int, int}
     */
    private function zvolNatoceni(GameState $state, MatchPlayerDTO $bnc, Position $odkud): array
    {
        return $this->natoceniSkore($state, $bnc, $odkud)[0];
    }

    /**
     * Nejlepší natočení a jeho skóre (stojící soupeři − 2 × naši − dav na třech polích; shoda: blízkost k soupeři).
     *
     * @return array{0: array{int, int}, 1: float}
     */
    private function natoceniSkore(GameState $state, MatchPlayerDTO $bnc, Position $odkud): array
    {
        $souperi = array_values(array_filter(
            $state->getPlayersOnPitch($bnc->getTeamSide()->opponent()),
            static fn(MatchPlayerDTO $p) => $p->getState() === PlayerState::STANDING,
        ));

        $nejlepsi = [1, 0];
        $nejlepsiSkore = null;
        foreach (self::SMERY as $smer) {
            $skore = 0.0;
            foreach ([1, 3, 5] as $d6) {
                [$dx, $dy] = $this->scatterCalc->templateOffset($smer, $d6);
                $pole = new Position($odkud->getX() + $dx, $odkud->getY() + $dy);
                if ($pole->isOnPitch() === false) {
                    $skore -= 1.0;
                    continue;
                }
                $kdo = $state->getPlayerAtPosition($pole);
                if ($kdo !== null && $kdo->getTeamSide() === $bnc->getTeamSide()) {
                    $skore -= 2.0; // i lezici a omraceny nas (uzivatel 25.09.)
                } elseif ($kdo !== null && $kdo->getState() === PlayerState::STANDING) {
                    $skore += 1.0;
                }
            }
            $rovne = new Position($odkud->getX() + $smer[0], $odkud->getY() + $smer[1]);
            $vzdalenost = PHP_INT_MAX;
            foreach ($souperi as $souper) {
                $vzdalenost = min($vzdalenost, $rovne->distanceTo($souper->requirePosition()));
            }
            // Blizkost je jen rozhodovani shody -- mensi nez rozdil jednoho hrace.
            $skore -= $vzdalenost === PHP_INT_MAX ? 0.0 : $vzdalenost / 100.0;

            if ($nejlepsiSkore === null || $skore > $nejlepsiSkore) {
                $nejlepsiSkore = $skore;
                $nejlepsi = $smer;
            }
        }

        return [$nejlepsi, $nejlepsiSkore];
    }

    /**
     * Sražený nebo vyletěný Ball & Chain: rovnou hod na ZRANĚNÍ, bez brnění (ř. 7827-7828); Stunned = KO (ř. 7829-7830,
     * `InjuryResolver` — P276). Dav (ř. 7815-7816 „beaten up by the crowd in the same manner as a player who has been
     * pushed off the pitch“) je táž tabulka bez modifikátorů; výsledek je u B&C vždy KO nebo zranění ⇒ dřív zvláštní
     * větev `resolveCrowdSurf` a převod rezerv na KO výsledek nikdy nezměnily (12. 12. 2026, mutační testy). Z davu je
     * hráč mimo hřiště, i když kouč odloží lékárníka (KO jinak zůstává na poli do jeho rozhodnutí).
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function zranitBnc(GameState $state, MatchPlayerDTO $bnc, array $events, bool $dav): array
    {
        $vysledek = $this->injuryResolver->resolveInjuryOnly($bnc->withState(PlayerState::PRONE), $this->dice);
        $hrac = $dav === true ? $vysledek['player']->withPosition(null) : $vysledek['player'];

        return [$state->withPlayer($hrac), array_merge($events, $vysledek['events'])];
    }

    /**
     * Resolve automatic 1-die block for Ball & Chain.
     *
     * P224: kouč-člověk se před odtlačením ptá na Grab -- vrácený stav pak nese `PendingGrabDTO`
     * a blok se dokončí v `resumeGrab` (`$obnoveno` = už vybraná strana kostky a odpověď).
     * P226: napřed se ptá kouče odtlačovaného hráče (i v řetězu) na Stand Firm -- `PendingStandFirmDTO`,
     * dokončí `resumeStandFirm`. B&C blokuje "following normal blocking rules" (ř. 7829-7831).
     *
     * @param list<GameEvent> $events
     * @param array{target: int, face: ?BlockDiceFace, volba: Position|false|null, standFirm: array<int, bool>}|null $obnoveno
     * @return array{0: GameState, 1: list<GameEvent>, 2: MatchPlayerDTO}
     */
    private function resolveAutoBlock(
        GameState $state,
        MatchPlayerDTO $bncPlayer,
        MatchPlayerDTO $target,
        array $events,
        int $step,
        ?array $obnoveno,
    ): array {
        $bncPos = $bncPlayer->requirePosition();
        $targetPos = $target->requirePosition();

        $odpovedi = [];
        if ($obnoveno !== null) {
            $face = $obnoveno['face'] ?? throw new \LogicException('Ball & Chain block resumed without a block face');
            $grabVolba = $obnoveno['volba'];
            $odpovedi = $obnoveno['standFirm'];
        } else {
            $grabVolba = null;
            // Blok podle beznych pravidel (r. 7840-7842): kostky podle sily vc. asistenci.
            $attStr = $this->strCalc->calculateEffectiveStrength($state, $bncPlayer, $targetPos);
            $defStr = $this->strCalc->calculateEffectiveStrength($state, $target, $bncPos);
            $info = $this->strCalc->getBlockDiceInfo($attStr, $defStr);
            $faces = $this->blockHandler->rollBlockDice($info['count']);
            assert($faces !== []); // getBlockDiceInfo vraci vzdy 1-3 kostky
            // OPRAVENO 20.11.2026 (P320) -- stranu volil engine i za kouče-člověka. B&C blokuje "following normal
            //   blocking rules" (ř. 7819-7822) ⇒ ř. 633-634: volí kouč silnějšího (proti vlastnímu kouč B&C).
            $vlastni = $target->getTeamSide() === $bncPlayer->getTeamSide();
            $vybiraBnc = $vlastni || $info['attackerChooses'];
            $face = $faces[$this->blockHandler->kostkaKouce($state, $bncPlayer, $target, $faces, $vybiraBnc, $this->vyberStranu($faces, $vlastni, $info['attackerChooses']))];

            $events[] = GameEvent::blockAttempt(
                $bncPlayer->getId(),
                $target->getId(),
                $info['count'],
                $info['attackerChooses'],
                array_map(static fn(BlockDiceFace $f) => $f->value, $faces),
                $face->value,
            );
        }

        // Odtlačení (Pushed, Stumbles, Down) s otázkami kouči: Stand Firm napřed (bez odtlačení není
        //   co volit), pak Grab (P224). Do odpovědí se nic nehodí ani nepohne.
        $odtlaceno = null;
        if (in_array($face, [BlockDiceFace::PUSHED, BlockDiceFace::DEFENDER_STUMBLES, BlockDiceFace::DEFENDER_DOWN], true) === true) {
            [$odtlaceno, $kdo] = $this->blockHandler->sOtazkouNaStandFirm($odpovedi, function () use ($state, $bncPlayer, $target, $face, $events, $grabVolba): ?array {
                if ($grabVolba === null && $this->blockHandler->grabQuestionSquares($state, $bncPlayer, $target, $face, false) !== []) {
                    return null;   // čeká otázka na Grab
                }

                return $this->resolvePush($state, $bncPlayer, $target, $events, grabVolba: $grabVolba);
            });
            if ($kdo !== null) {
                return [$state->withPendingStandFirm(new PendingStandFirmDTO(
                    $kdo,
                    $bncPlayer->getId(),
                    $target->getId(),
                    $face,
                    ...$this->blockHandler->otazkaNaStandFirm($state, $bncPlayer, $target, false, $odpovedi, $grabVolba, true, $kdo),
                    kind: 'bnc',
                    answers: $odpovedi,
                    grab: $grabVolba,
                    step: $step,
                )), $events, $bncPlayer];
            }
            if ($odtlaceno === null) {
                return [$state->withPendingGrab(new PendingGrabDTO(
                    'bnc',
                    $bncPlayer->getId(),
                    $target->getId(),
                    $this->blockHandler->grabQuestionSquares($state, $bncPlayer, $target, $face, false),
                    face: $face,
                    step: $step,
                    standFirm: $odpovedi,
                )), $events, $bncPlayer];
            }
        }

        // Simplified block resolution for auto-block
        switch ($face) {
            case BlockDiceFace::ATTACKER_DOWN:
                // B&C player knocked down
                $events[] = GameEvent::playerFell($bncPlayer->getId());
                [$state, $events] = $this->zranitBnc($state, $bncPlayer, $events, false);
                $bncPlayer = $state->requirePlayer($bncPlayer->getId());
                break;

            case BlockDiceFace::BOTH_DOWN:
                // Both go down unless they have Block
                if ($bncPlayer->hasSkill(SkillName::Block) === false) {
                    $events[] = GameEvent::playerFell($bncPlayer->getId());
                    [$state, $events] = $this->zranitBnc($state, $bncPlayer, $events, false);
                    $bncPlayer = $state->requirePlayer($bncPlayer->getId());
                }
                if ($target->hasSkill(SkillName::Block) === false) {
                    [$state, $events] = $this->srazitCil($state, $bncPlayer, $target, $events);
                }
                break;

            case BlockDiceFace::PUSHED:
                // Push target away (simple: find first empty adjacent or crowd surf)
                assert($odtlaceno !== null);
                [$state, $events] = $odtlaceno;
                break;

            case BlockDiceFace::DEFENDER_STUMBLES:
                // Push + knockdown (unless Dodge without Tackle)
                $knockdown = $target->hasSkill(SkillName::Dodge) === false || $bncPlayer->hasSkill(SkillName::Tackle);
                assert($odtlaceno !== null);
                [$state, $events] = $odtlaceno;
                $target = $state->requirePlayer($target->getId());
                if ($knockdown === true && $target->getPosition() !== null) {   // z davu už sražen není
                    [$state, $events] = $this->srazitCil($state, $bncPlayer, $target, $events);
                }
                break;

            case BlockDiceFace::DEFENDER_DOWN:
                // Push + knockdown
                assert($odtlaceno !== null);
                [$state, $events] = $odtlaceno;
                $target = $state->requirePlayer($target->getId());
                if ($target->getPosition() !== null) {   // z davu už sražen není
                    [$state, $events] = $this->srazitCil($state, $bncPlayer, $target, $events);
                }
                break;
        }

        return [$state, $events, $bncPlayer];
    }

    /**
     * Cíl bloku B&C je sražen: pád, brnění a zranění, míč. P284 (10.11.2026) — Mighty Blow blokujícího se počítá, když
     * je cíl soupeř (ř. 8293-8295 „when an opponent is Knocked Down by this player during a block“); dřív nikdy.
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function srazitCil(GameState $state, MatchPlayerDTO $bnc, MatchPlayerDTO $cil, array $events): array
    {
        $events[] = GameEvent::playerFell($cil->getId());
        $mb = $bnc->hasSkill(SkillName::MightyBlow) && $cil->getTeamSide() !== $bnc->getTeamSide();
        return $this->ballResolver->srazit($state, $cil, $this->injuryResolver, $events, $mb);
    }

    /**
     * Volba strany kostky. Proti VLASTNIMU hraci voli nas kouc za obe strany a bere,
     * co mu nejmene ublizi (rozhodnuti uzivatele 25.09.); proti souperi voli silnejsi
     * -- nejlepsi pro B&C, nebo nejhorsi, kdyz voli souper. Vraci index v `$faces`.
     *
     * @param non-empty-list<BlockDiceFace> $faces
     */
    private function vyberStranu(array $faces, bool $vlastni, bool $attackerChooses): int
    {
        $poradi = $vlastni
            ? [BlockDiceFace::PUSHED, BlockDiceFace::DEFENDER_STUMBLES, BlockDiceFace::BOTH_DOWN, BlockDiceFace::ATTACKER_DOWN, BlockDiceFace::DEFENDER_DOWN]
            : [BlockDiceFace::DEFENDER_DOWN, BlockDiceFace::DEFENDER_STUMBLES, BlockDiceFace::PUSHED, BlockDiceFace::BOTH_DOWN, BlockDiceFace::ATTACKER_DOWN];
        if ($vlastni === false && $attackerChooses === false) {
            $poradi = array_reverse($poradi);
        }
        foreach ($poradi as $f) {
            $i = array_search($f, $faces, true);
            if ($i !== false) {
                return $i;
            }
        }

        return 0;
    }

    /**
     * Lezici nebo omraceny v ceste B&C: misto bloku odtlaceni a hod na brneni
     * (`rules_bb2016.txt` r. 7843-7845). Omraceny zustava omraceny.
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function odtlacitLeziciho(GameState $state, MatchPlayerDTO $bnc, MatchPlayerDTO $obet, array $events): array
    {
        // OPRAVENO 20.10.2026 (P222, parita s C++) -- i tady platil Grab. Pravidla ř. 7829-7831: Grab
        //   jen "with his blocks"; na ležícího se neblokuje (ř. 7843-7845 "instead of the block").
        [$state, $events] = $this->resolvePush($state, $bnc, $obet, $events, grabNeplati: true);
        $obet = $state->requirePlayer($obet->getId());
        if ($obet->getPosition() === null) {
            return [$state, $events]; // vytlacen do davu -- tam uz se hazelo
        }
        $injResult = $this->injuryResolver->resolve($obet, $this->dice);
        $events = array_merge($events, $injResult['events']);

        return [$state->withPlayer($injResult['player']), $events];
    }

    /**
     * Odtlaceni od B&C = bezne odtlaceni (`rules_bb2016.txt` r. 7840-7847):
     * retez, dav, Grab i Side Step resi `BlockHandler::resolvePushback`. Grab jen u bloku
     * (r. 7829-7831 "as if a Block Action was being used with his blocks").
     * Kdo drzi pole (zakoreneny; stojici Stand Firm soupere), se neodtlaci;
     * lezici Stand Firm nepouzije (r. 1824-1825).
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function resolvePush(
        GameState $state,
        MatchPlayerDTO $pusher,
        MatchPlayerDTO $target,
        array $events,
        bool $grabNeplati = false,
        Position|false|null $grabVolba = null,
    ): array {
        $targetPos = $target->requirePosition();
        if ($this->blockHandler->obranceDrziPole($state, $pusher, $target, false, null) === true) {
            return [$state, $this->blockHandler->udalostStandFirm($pusher, $target, $events)];
        }

        // B&C follow-up nemá ⇒ dav a odraz hned (P339: dřív výchozí hodnota, hlídá BallAndChainGrabTest)
        return $this->blockHandler->resolvePushback($state, $pusher, $target, $targetPos, $events, odlozitPoFollowUp: false, grabNeplati: $grabNeplati, grabVolba: $grabVolba);
    }
}
