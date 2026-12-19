<?php

declare(strict_types=1);

namespace App\Engine\Action;

use App\Engine\AgilityRoll;
use App\Engine\GfiRoll;
use App\Enum\RollType;
use App\ValueObject\Raw;
use App\DTO\ActionResult;
use App\DTO\BallState;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\PendingBlockDTO;
use App\DTO\PendingGrabDTO;
use App\DTO\PendingStandFirmDTO;
use App\Enum\BlockDiceFace;
use App\Enum\PassRange;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use App\Engine\BallResolver;
use App\Engine\Coach;
use App\Engine\ProCheck;
use App\Engine\ThrowReroll;
use App\Engine\DiceRollerInterface;
use App\Engine\InjuryResolver;
use App\Engine\PassResolver;
use App\Engine\PilingOn;
use App\Engine\Pathfinder;
use App\Engine\StrengthCalculator;
use App\Engine\TacklezoneCalculator;

final class BlockHandler implements ActionHandlerInterface
{
    /** Stakes ř. 8506-8508: „against any player playing for a Khemri, Necromantic, Undead or Vampire team“ (P374). */
    private const array STAKES_RASY = ['Khemri', 'Necromantic', 'Undead', 'Vampire'];

    /** P198: odložit hody odtlačení za follow-up (nastavuje resolvePushback). */
    private bool $odlozitPoFollowUp = false;

    /**
     * Hody odtlačení odložené za follow-up, v pořadí, jak vznikly (ř. 609-610: o follow-upu se rozhoduje „before any
     * other dice rolls are made“): odraz míče (Strip Ball, odtlačený na volný míč) a dav (vhazování, zranění).
     * P198 odkládal jen přímého obránce; P352 (uživatel 9.12.2026: „oprav pořadí podle pravidel“) i hráče v řetězu.
     *
     * @var list<array{co: 'odraz', pole: Position}|array{co: 'dav', kde: Position, odkud: Position, hadBall: bool, kdo: int}>
     */
    private array $odlozene = [];

    public function __construct(
        private readonly DiceRollerInterface $dice,
        private readonly StrengthCalculator $strCalc,
        private readonly TacklezoneCalculator $tzCalc,
        private readonly InjuryResolver $injuryResolver,
        private readonly BallResolver $ballResolver,
        private readonly MoveHandler $moveHandler,
        // Povinny (review P186, L7 -- tyz tvar): s nepovinnym se Dump-Off bez nej tise vynechal.
        private readonly PassResolver $passResolver,
        // P294 review nález 5: kouč-člověk (strany + odpovědi z přehrání) z ActionResolveru; výchozí = nikdo (testy)
        private readonly Coach $coach = new Coach(),
    ) {}

    /**
     * P303 (14.11.2026): Block Action z lehu s Jump Up (`rules_bb2016.txt` ř. 8199-8203) — hod AG s +2; úspěch = vstane
     * zdarma a blokuje, neúspěch = akce Blok propadne a hráč zůstane ležet (není turnover). Přehoz Pro / týmový
     * (ř. 929-931), kouče-člověka se zeptá. OPRAVENO — dřív hráče postavilo zadarmo BEZ hodu.
     * C++ `proneBlockGate` (block_handler.cpp) stejně. P305: jediné místo pro Block i Multiple Block — stojící
     * projde beze změny (`ok`), takže volající nic nepodmiňuje.
     *
     * @param list<GameEvent> $events
     * @return array{state: GameState, attacker: MatchPlayerDTO, ok: bool}
     */
    private function jumpUpZLehu(GameState $state, MatchPlayerDTO $attacker, array &$events): array
    {
        if ($attacker->getState() !== PlayerState::PRONE || $attacker->hasSkill(SkillName::JumpUp) === false) {
            return ['state' => $state, 'attacker' => $attacker, 'ok' => true];
        }
        $cil = AgilityRoll::cil($attacker->getStats()->getAgility(), 2);   // „Agility roll with a +2 modifier“
        $hod = $this->dice->rollD6();
        if ($hod < $cil) {
            $prehoz = ThrowReroll::proThenTeam($this->dice, $state, $attacker, $attacker->getTeamSide(), true, $events, $this->coach, RollType::JUMP_UP, $hod, $cil);
            $state = $prehoz['state'];
            $attacker = $prehoz['thrower'];
            if ($prehoz['rerolled'] === true) {
                $hod = $this->dice->rollD6();
            }
        }
        $ok = $hod >= $cil;
        $events[] = GameEvent::standUp($attacker->getId(), $hod, $ok, $cil);
        if ($ok === true) {
            $attacker = $attacker->withState(PlayerState::STANDING);
        } else {
            $attacker = $attacker->withHasActed(true)->withHasMoved(true);
        }

        return ['state' => $state->withPlayer($attacker), 'attacker' => $attacker, 'ok' => $ok];
    }

    /**
     * P304 (review 16.11.2026): legálnost bloku se ověří DŘÍV, než padne kostka (hod Jump Up, přehoz). Dřív se
     * u bloku z lehu hodilo a teprve pak vyhodilo „adjacent“; Multiple Block sousedství nekontroloval vůbec.
     */
    private function overitSousedstvi(MatchPlayerDTO $attacker, MatchPlayerDTO $defender): void
    {
        $attackerPos = $attacker->getPosition();
        $defenderPos = $defender->getPosition();
        if ($attackerPos === null || $defenderPos === null) {
            throw new \InvalidArgumentException('Players must be on pitch');
        }
        if ($attackerPos->distanceTo($defenderPos) !== 1) {
            throw new \InvalidArgumentException('Players must be adjacent to block');
        }
    }

    /** Tah kouče-člověka s dialogy (`ActionResolver::setInteractiveBlocks`): ptá se ho na Grab (P224) a na kostku (P319) */
    private bool $interaktivniTah = false;

    public function setAskGrab(bool $ptatSe): void
    {
        $this->interaktivniTah = $ptatSe;
    }

    /**
     * @var array<int, bool>|null P226: odpovědi kouče v právě vyhodnocovaném bloku (id => použije
     *   Stand Firm). null = neptat se (Ball & Chain, Multiple Block, odtlačení nanečisto).
     */
    private ?array $standFirmOdpovedi = null;

    /** P225: odtlačení nanečisto -- jen pozice, bez kostek (zranění v davu, odrazy míče). */
    private bool $nanecisto = false;

    /**
     * @var array<int, int> review P226 (LOW 4): lidé v řetězu, kteří při přehrání nanečisto ještě
     *   neodpověděli (přehrání je bere jako držící) -- na jejich odpovědi pole v otázce závisí. Id => id (bez duplicit).
     */
    private array $neodpovezeni = [];

    /**
     * P226: odpověď kouče-člověka na Stand Firm hráče `$hrac`; null = rozhoduje AI (kouč se neptá).
     * Bez odpovědi přeruší vyhodnocení bloku otázkou (`StandFirmQuestion`, chytá `resolveBlockChoice`);
     * při odtlačení nanečisto se neptá -- kdo ještě neodpověděl, drží (a zapíše se do `neodpovezeni`).
     */
    private function odpovedKouce(MatchPlayerDTO $hrac): ?bool
    {
        // P306 R7: strany kouče-člověka jen v `Coach` (dřív vlastní kopie `ptatSeNaStandFirm`)
        if ($this->standFirmOdpovedi === null || $this->coach->decides($hrac->getTeamSide()) === false) {
            return null;
        }

        $odpoved = $this->standFirmOdpovedi[$hrac->getId()] ?? null;
        if ($odpoved !== null) {
            return $odpoved;
        }
        if ($this->nanecisto === false) {
            throw new StandFirmQuestion($hrac->getId());
        }
        $this->neodpovezeni[$hrac->getId()] = $hrac->getId();

        return true;
    }

    /**
     * Drží hráč v ŘETĚZU odtlačení pole? (`rules_bb2016.txt` ř. 8514-8516: "pushed back into a player
     * using Stand Firm then neither player moves".) Zakořeněný vždy (ř. 8578-8579); Stand Firm podle
     * `holdsGround` a volby kouče-člověka (P226), AI ho v řetězu použije vždy (P225: past na Frenzy
     * míří jen na přímo blokovaného obránce, ř. 8139-8141 "against the same opponent").
     */
    private function drziPole(MatchPlayerDTO $hrac, TeamSide $blockingSide): bool
    {
        if ($hrac->holdsGround($blockingSide) === false) {
            return false;
        }

        return $hrac->isRooted() || ($this->odpovedKouce($hrac) ?? true);
    }

    /**
     * Drží PŘÍMO BLOKOVANÝ (nebo Ball & Chainem odtlačovaný) hráč pole? Jediné místo pro blok, blok
     * Ball & Chain, otázku na Grab i past na Frenzy. Zakořeněný vždy (ř. 8578-8579 "for any reason");
     * Stand Firm jen stojící soupeř (`holdsGround`); Juggernaut v blitzu Stand Firm ruší (ř. 8193-8196);
     * jinak volí kouč-člověk (P226), AI podle P225 (`pastNaFrenzy`).
     * `$pastFace`: zvolená strana kostky, smí-li po ráně přijít druhá rána Frenzy; null = nesmí
     * (sama druhá rána, Multiple Block, Ball & Chain, otázka na Grab -- Grab a Frenzy se vylučují).
     */
    public function obranceDrziPole(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        bool $isBlitz,
        ?BlockDiceFace $pastFace,
    ): bool {
        if ($defender->isRooted() === true) {
            return true;
        }
        if ($defender->holdsGround($attacker->getTeamSide()) === false || ($isBlitz && $attacker->hasSkill(SkillName::Juggernaut))) {
            return false;
        }

        return $this->odpovedKouce($defender)
            ?? ($pastFace !== null && $this->pastNaFrenzy($state, $attacker, $defender, $pastFace, $isBlitz)) === false;
    }

    /**
     * Review P226 (LOW 7, parita s C++ P201 (4) `SKILL_USED` StandFirm): obránce, který podle
     * `obranceDrziPole` drží pole, použil Stand Firm -- ledaže je zakořeněný (to Stand Firm není,
     * ř. 8578-8579). Dřív záznam partie neříkal, proč obránce odtlačen nebyl.
     *
     * @param list<GameEvent> $events
     * @return list<GameEvent>
     */
    public function udalostStandFirm(MatchPlayerDTO $attacker, MatchPlayerDTO $defender, array $events): array
    {
        if ($defender->isRooted() === false) {
            $events[] = GameEvent::standFirm($defender->getId(), $attacker->getId());
        }

        return $events;
    }

    /** Fend obránce zakazuje follow-up (ř. 8113-8118); Juggernaut v blitzu ho ruší (ř. 8193-8196). */
    private function fendBrani(MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz): bool
    {
        return $defender->hasSkill(SkillName::Fend) && ($isBlitz && $attacker->hasSkill(SkillName::Juggernaut)) === false;
    }

    /**
     * P225 (uživatel 21.10.2026, parita s C++ `frenzyTrapReady`): nachystaná past na Frenzy -- AI
     * obránce Stand Firm nepoužije. Frenzy (ř. 8134-8145) po Pushed / Defender Stumbles musí
     * následovat a hodit druhý blok, "so long as they are both still standing and adjacent"; v blitzu
     * jen se zbytkem pohybu nebo GFI. Se Stand Firm hází ze STEJNÉHO pole, bez něj z NOVÉHO po
     * odtlačení a follow-upu. Past = (a) druhý blok z nového pole je pro útočníka horší (podepsané
     * kostky), (b) odtlačení nevede do davu, (c) obránce nenese míč. Kam bude obránce odtlačen, se
     * přehraje nanečisto TÝMŽ `odtlacit` jako skutečné odtlačení. Jen tato akce, žádný výhled dál.
     *
     * NOVÉ PRAVIDLO (uživatel 21.10.2026, „1 ano“, i pro C++): NEMŮŽE-li útočník následovat (Fend
     * obránce bez Juggernautu v blitzu, ř. 8113-8118; zakořeněný útočník, ř. 8580-8583) a obránce
     * po odtlačení s ním nesousedí, druhá rána odpadne (ř. 8139-8141) ⇒ Stand Firm také nepoužije
     * (za podmínek (b), (c) a strany kostky výš). Sousedí-li dál, platí srovnání kostek (a).
     *
     * PROČ I V ŽIVÉ PARTII (review P226, LOW 5; rozhodnutí uživatele „1 a“): C++ v živé partii počítá
     * s nejhorším přípustným polem odtlačení, protože tam pole volí kouč. V PHP je pole odtlačení
     * deterministické -- kouč ho nevolí (`odtlacit` bere nejhorší pole sám), follow-up Frenzy je
     * povinný, Grab se s Frenzy vylučuje (`maGrab`) a Side Step volí obránce-AI týmž pravidlem ⇒
     * přehrání nanečisto je přesné a past platí i v živé partii.
     */
    private function pastNaFrenzy(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        BlockDiceFace $face,
        bool $isBlitz,
    ): bool {
        $obranceStoji = $face === BlockDiceFace::PUSHED || ($face === BlockDiceFace::DEFENDER_STUMBLES
            && $defender->hasSkill(SkillName::Dodge) && $attacker->hasSkill(SkillName::Tackle) === false);
        if ($attacker->hasSkill(SkillName::Frenzy) === false || $obranceStoji === false
            || ($isBlitz && $this->ranaVBlitzuZaplatitelna($attacker) === false)
            || $state->getBall()->getCarrierId() === $defender->getId()) {            // (c)
            return false;
        }

        $defenderPos = $defender->requirePosition();
        $po = $this->odtlacitNanecisto($state, $attacker, $defender, $isBlitz, null, false);
        $obrancePo = $po->requirePlayer($defender->getId());
        $novePole = $obrancePo->getPosition();
        if ($novePole === null || $novePole->equals($defenderPos)) {
            return false;   // (b) dav; nebo řetěz zaseknutý -- nikdo se nehne, tentýž blok
        }
        // follow-up Frenzy je povinný, "if they can" (ř. 8137-8138)
        $nasleduje = $attacker->isRooted() === false && $this->fendBrani($attacker, $defender, $isBlitz) === false;
        $utocnikPo = $po->requirePlayer($attacker->getId())->withPosition($nasleduje ? $defenderPos : $attacker->requirePosition());
        if ($novePole->distanceTo($utocnikPo->requirePosition()) !== 1) {
            return true;    // nesousedí ⇒ druhá rána odpadne
        }
        $po = $po->withPlayer($utocnikPo);

        // (a) Dauntless (ř. 8023-8033) zvedá sílu útočníka na sílu obránce PŘED asistencemi a kostky jsou
        // poměrové -- jedno srovnání bez něj by lhalo. Hod Dauntless ještě nepadl ⇒ obě větve (jako C++
        // `frenzyTrapReady`): past jen, když je nové pole horší aspoň v jedné a v žádné lepší.
        // OPRAVENO 26.10.2026 (parita s C++, review P226 MEDIUM) -- dřív se srovnávalo jen bez Dauntless.
        $silaNavic = [0];
        // Dauntless se porovnává po Horns (ř. 8034-8035 „after all other modifiers“)
        $rozdil = $defender->getStats()->getStrength() - $attacker->getStats()->getStrength() - $this->hornsBonus($attacker, $isBlitz);
        if ($attacker->hasSkill(SkillName::Dauntless) && $rozdil > 0) {
            $silaNavic[] = $rozdil;
        }
        $horsi = false;
        foreach ($silaNavic as $navic) {
            $nove = $this->kostkyDruheRany($po, $utocnikPo, $obrancePo, $isBlitz, $navic);
            $stejne = $this->kostkyDruheRany($state, $attacker, $defender, $isBlitz, $navic);
            if ($nove > $stejne) {
                return false;
            }
            $horsi = $horsi || $nove < $stejne;
        }

        return $horsi;
    }

    /**
     * P377 (uživatel 15. 12. 2026 k Dodge proti Defender Stumbles: „AI may opt to not use for preventing surf“; doktrína
     * P131 „nestát na kraji hřiště“; parita s C++ `dodgeKeepsSurfRisk`). Dodge je volba (ř. 8090-8092 „IF USED“): s ním
     * obránce jen odtlačen a STOJÍ, bez něj odtlačen a sražen. Ležícího blokovat nelze ⇒ do davu ho ve zbytku tahu
     * nikdo nepošle. Do davu jde odtlačený jen tehdy, když z polí odtlačení je některé mimo hřiště a žádné na hřišti
     * volné (ř. 639, 650-651) — od lajny hlavně rána z pole přímo zevnitř, nebo při obsazených únikových polích.
     * AI Dodge nepoužije, když zároveň: (c) nenese míč; odtlačení nezastaví sám (Stand Firm, Side Step, zakořeněný);
     * (b) odtlačení ho nepošle do davu hned; (a) na poli dopadu ho v tomto tahu ještě někdo zablokuje Z POLE, ODKUD RÁNA
     * POŠLE DO DAVU: Frenzy útočník po povinném follow-upu (ř. 8134-8141), soupeř, který nehrál a na takovém poli stojí,
     * nebo — je-li blitz týmu volný — soupeř, který nehrál a na volné takové pole dojde (vzdálenost ≤ MA + GFI, bez
     * cesty). Follow-up (jiného než Frenzy) volí soupeř ⇒ horší z obou obsazení. Pole odtlačení přehráním
     * `odtlacitNanecisto` (v PHP deterministické). OPRAVENO 15. 12. (situace pro AI): první verze brala každé krajní
     * pole v dosahu — rána z úhlopříčky ale posune podél lajny, odmítnutý Dodge jen přidal hody na brnění.
     */
    private function dodgeNechaDav(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        bool $isBlitz,
        bool $noFollowUp,
        bool $druhaRanaSmi,
    ): bool {
        if ($state->getBall()->getCarrierId() === $defender->getId()
            || self::davZastavi($attacker, $defender, false)) {
            return false;
        }
        $po = $this->odtlacitNanecisto($state, $attacker, $defender, $isBlitz, null, false);
        $puvodni = $defender->requirePosition();
        $pole = $po->requirePlayer($defender->getId())->getPosition();
        if ($pole === null || $pole->equals($puvodni)) {
            return false;   // (b) do davu hned; nebo řetěz zaseknutý — tentýž blok
        }
        $frenzy = $druhaRanaSmi && $attacker->smiPouzit(SkillName::Frenzy)
            && ($isBlitz === false || $this->ranaVBlitzuZaplatitelna($attacker));
        $nasleduje = $noFollowUp === false && $attacker->isRooted() === false && $this->fendBrani($attacker, $defender, $isBlitz) === false;
        $blitzVolny = $state->getTeamState($attacker->getTeamSide())->isBlitzUsedThisTurn() === false;
        if (($frenzy && $nasleduje) === false && $this->hrozbaDavu($po, $attacker, $defender->getId(), $pole, $blitzVolny, null)) {
            return true;
        }
        if ($nasleduje === false) {
            return false;
        }
        $poFollowUpu = $po->withPlayer($po->requirePlayer($attacker->getId())->withPosition($puvodni));

        return $this->hrozbaDavu($poFollowUpu, $attacker, $defender->getId(), $pole, $blitzVolny, $frenzy ? $puvodni : null);
    }

    /**
     * Zastaví obránce ránu do davu sám? Take Root vždy (ř. 8578-8579), stojící Side Step (pole si vybere), stojící Stand
     * Firm (ř. 8508-8511; v blitzu útočníka s Juggernautem ne, ř. 8191-8195). Odhad „může“, ne volba kouče. Jediné místo pro
     * P377 (`dodgeNechaDav`), P379 (`drzetProDav`, `BlitzHandler::findBlitzMoveTarget`) a P379b; C++ `surfStoppedByDefender`.
     */
    public static function davZastavi(MatchPlayerDTO $utocnik, MatchPlayerDTO $obrance, bool $blitz): bool
    {
        if ($obrance->isRooted() === true) {
            return true;
        }
        if ($obrance->getState() !== PlayerState::STANDING) {
            return false;
        }

        return $obrance->hasSkill(SkillName::SideStep)
            || ($obrance->hasSkill(SkillName::StandFirm) && ($blitz && $utocnik->hasSkill(SkillName::Juggernaut)) === false);
    }

    /**
     * Pošle rána z `$odkud` hráče na `$obet` do davu (ř. 639, 650-651: dav jen tehdy, když některé pole odtlačení je mimo
     * hřiště a žádné na hřišti není volné)? `$obsazeni` = obsazení v okamžiku rány. P377, P379; C++ `blockPushesIntoCrowd`.
     */
    public static function ranaPosleDoDavu(GameState $obsazeni, Position $odkud, Position $obet): bool
    {
        $mimo = false;
        foreach (self::getPushbackSquares($odkud, $obet) as $p) {
            if ($p->isOnPitch() === false) {
                $mimo = true;
            } elseif ($obsazeni->getPlayerAtPosition($p) === null) {
                return false;
            }
        }

        return $mimo;
    }

    /** P377: zablokuje obránce na `$pole` v tomto tahu ještě někdo z pole, odkud rána pošle do davu? */
    private function hrozbaDavu(GameState $obsazeni, MatchPlayerDTO $attacker, int $obranceId, Position $pole, bool $blitzVolny, ?Position $frenzyZ): bool
    {
        if ($frenzyZ !== null && $frenzyZ->distanceTo($pole) === 1 && self::ranaPosleDoDavu($obsazeni, $frenzyZ, $pole)) {
            return true;
        }
        $strana = $attacker->getTeamSide();
        for ($dx = -1; $dx <= 1; ++$dx) {
            for ($dy = -1; $dy <= 1; ++$dy) {
                $odkud = new Position($pole->getX() + $dx, $pole->getY() + $dy);
                if (($dx === 0 && $dy === 0) || $odkud->isOnPitch() === false || self::ranaPosleDoDavu($obsazeni, $odkud, $pole) === false) {
                    continue;
                }
                $tam = $obsazeni->getPlayerAtPosition($odkud);
                if ($tam !== null) {
                    if ($tam->getTeamSide() === $strana && $tam->getId() !== $attacker->getId() && $tam->getId() !== $obranceId
                        && $tam->hasActed() === false && $tam->getState() === PlayerState::STANDING) {
                        return true;
                    }
                    continue;
                }
                if ($blitzVolny === false) {
                    continue;
                }
                foreach ($obsazeni->getPlayersOnPitch($strana) as $p) {
                    if ($p->getId() !== $attacker->getId() && $p->hasActed() === false && $p->isRooted() === false
                        && $p->getState() === PlayerState::STANDING
                        && $p->requirePosition()->distanceTo($odkud) <= $p->getStats()->getMovement() + Pathfinder::maxGfi($p)) {
                        return true;
                    }
                }
            }
        }

        return false;
    }

    /**
     * Odtlačení přímého obránce NANEČISTO -- tytéž `resolvePushback`/`odtlacit` jako skutečné
     * odtlačení, jen bez kostek (zranění v davu, odrazy míče) a bez otázek (kdo z lidí ještě
     * neodpověděl, drží). Vrací stav po odtlačení (bez follow-upu). P225 (past) a P226 (pole v otázce).
     *
     * @param array<int, bool>|null $odpovedi odpovědi kouče na Stand Firm (null = jako AI)
     */
    private function odtlacitNanecisto(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        bool $grabNeplati,
        ?array $odpovedi,
        Position|false|null $grabVolba,
    ): GameState {
        // Review P225 (LOW 6): `resolvePushback` ve `finally` nuluje `odlozitPoFollowUp` a odložené
        //   výsledky -- uprostřed skutečného odtlačení by je přehrání zahodilo. Nanečisto se vždy odkládá ⇒ stačí
        //   `odlozitPoFollowUp`. Bez `finally`: otázka na Stand Firm se nanečisto nehází (`odpovedKouce`), jiná
        //   výjimka je vada a akce celá spadne.
        if ($this->odlozitPoFollowUp === true) {
            throw new \LogicException('Push replay must not run inside a push');
        }
        $this->nanecisto = true;
        $this->neodpovezeni = [];
        $puvodni = $this->standFirmOdpovedi;
        $this->standFirmOdpovedi = $odpovedi;
        // P306 A1: události nanečisto se zahodí ⇒ mimo log akce
        [$po] = GameEvent::bezLogu(fn(): array => $this->resolvePushback($state, $attacker, $defender, $defender->requirePosition(), [], odlozitPoFollowUp: true, grabNeplati: $grabNeplati, grabVolba: $grabVolba));
        $this->nanecisto = false;
        $this->standFirmOdpovedi = $puvodni;
        $this->odlozene = [];

        return $po;
    }

    /**
     * P226: vyhodnotí odtlačení (`$fn`) s odpověďmi kouče-člověka na Stand Firm `$odpovedi`. Narazí-li
     * na jeho hráče bez odpovědi, vrátí místo výsledku id toho hráče -- do té chvíle se při odtlačení
     * nic nehodilo ani nepohnulo (stav je neměnný, kostky padají až po rozhodnutí). Jedno místo pro
     * blok, Multiple Block i Ball & Chain.
     *
     * @template T
     * @param array<int, bool> $odpovedi
     * @param callable(): T $fn
     * @return array{0: T|null, 1: int|null}
     */
    public function sOtazkouNaStandFirm(array $odpovedi, callable $fn): array
    {
        // OPRAVENO 26.10.2026 (review P226, LOW 6) -- `finally` nuloval odpovědi (`= null`): vnořené
        //   volání by vnějšímu zahodilo jeho odpovědi a vnější blok by se dál choval jako AI (drží).
        //   Teď se uloží a vrátí jako v `odtlacitNanecisto`. Vnořená cesta dnes není (blok, MB, B&C
        //   blok i B&C na ležícího volají tuhle metodu každý zvlášť).
        $puvodni = $this->standFirmOdpovedi;
        $this->standFirmOdpovedi = $odpovedi;
        try {
            // review P306: rozpracovaný blok se zahodí i z logu akce
            return [GameEvent::zahoditPri(StandFirmQuestion::class, \Closure::fromCallable($fn)), null];
        } catch (StandFirmQuestion $otazka) {
            return [null, $otazka->playerId];
        } finally {
            $this->standFirmOdpovedi = $puvodni;
        }
    }

    /**
     * P226 (review MEDIUM 2): otázka na Stand Firm hráče `$kdo` s polem, kam by šel, kdyby Stand Firm
     * nepoužil -- přehrání odtlačení přímo odtlačovaného `$defender` nanečisto, s týmiž argumenty jako
     * skutečné odtlačení (`$grabNeplati`, `$grabVolba`). Vrací argumenty `PendingStandFirmDTO`:
     *  - `pushTo`: pole; null = do davu;
     *  - `grabPossible`: útočníka-člověka se po odpovědi „ne“ zeptá na Grab (`$sOtazkouNaGrab` --
     *    blok a blok B&C, P224) ⇒ pole je bez Grabu a Grab ho může změnit;
     *  - `pushToDependsOn`: lidé v řetězu, kteří ještě neodpověděli -- přehrání je bere jako držící,
     *    jejich „ne“ pole změní.
     *
     * OPRAVENO 26.10.2026 (review P226, MEDIUM 1) -- přehrání vždy počítalo bez Grabu (`?? false`).
     *   AI útočník se na Grab neptá a skutečné odtlačení s `grabVolba` null Grab použije (`odtlacit`,
     *   `nejhorsiPrvni`) ⇒ dialog ukazoval jiné pole, než kam hráč skutečně šel. Pravidla ř. 8147-8150.
     * OPRAVENO 26.10.2026 (review P226, LOW 4) -- kdo v řetězu ještě neodpověděl, toho přehrání bere
     *   jako držícího; dialog pak říkal „nikam“, i když po jeho „ne“ hráč odtlačen byl.
     *
     * @param array<int, bool> $odpovedi
     * @return array{pushTo: ?Position, grabPossible: bool, pushToDependsOn: list<int>}
     */
    public function otazkaNaStandFirm(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        bool $grabNeplati,
        array $odpovedi,
        Position|false|null $grabVolba,
        bool $sOtazkouNaGrab,
        int $kdo,
    ): array {
        $grabPossible = $sOtazkouNaGrab && $grabVolba === null && $this->interaktivniTah
            && $this->grabSquares($state, $attacker, $defender, $grabNeplati) !== [];
        $odpovedi[$kdo] = false;
        $pushTo = $this->odtlacitNanecisto($state, $attacker, $defender, $grabNeplati, $odpovedi, $grabPossible ? false : $grabVolba)
            ->requirePlayer($kdo)->getPosition();

        return ['pushTo' => $pushTo, 'grabPossible' => $grabPossible, 'pushToDependsOn' => array_values($this->neodpovezeni)];
    }

    /**
     * P225: podepsaný počet kostek druhé rány (+ volí útočník, − obránce) se skutečnými asistencemi
     * z polí, kde hráči stojí -- tytéž síly jako skutečná rána (`blockStrengths`), s Horns v blitzu
     * (ř. 8173-8175). Dauntless se tu nehází: `$silaNavic` je větev, kterou volající zkouší (0 = bez
     * Dauntless, rozdíl sil = Dauntless uspěl), viz `pastNaFrenzy`.
     */
    private function kostkyDruheRany(GameState $state, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz, int $silaNavic): int
    {
        [$att, $def] = $this->blockStrengths($state, $attacker, $defender, $this->hornsBonus($attacker, $isBlitz) + $silaNavic, 0, dauntless: false);
        $info = $this->strCalc->getBlockDiceInfo($att, $def);

        return $info['attackerChooses'] ? $info['count'] : -$info['count'];
    }

    /** Strip Ball útočníka vyrazí nosiči míč, nemá-li Sure Hands (ř. 8517-8521, 8545-8546). */
    private static function stripBallVyrazi(MatchPlayerDTO $utocnik, MatchPlayerDTO $nosic): bool
    {
        // „blocks an OPPONENT with the ball“ (ř. 8517-8519) — spoluhráč jen z bloku Ball & Chain (P366b)
        return $utocnik->hasSkill(SkillName::StripBall) && $nosic->hasSkill(SkillName::SureHands) === false
            && $utocnik->getTeamSide() !== $nosic->getTeamSide();
    }

    /** Horns: +1 k síle pro každou ránu v blitzu (ř. 8173-8175), i druhou ránu Frenzy. */
    private function hornsBonus(MatchPlayerDTO $attacker, bool $isBlitz): int
    {
        return $isBlitz && $attacker->hasSkill(SkillName::Horns) ? 1 : 0;
    }

    /**
     * Grab používá hráč se skillem Grab bez Frenzy (stejně jako dřív v `odtlacit`).
     *
     * @phpstan-assert-if-true MatchPlayerDTO $utocnik
     */
    private function maGrab(?MatchPlayerDTO $utocnik): bool
    {
        return $utocnik !== null && $utocnik->hasSkill(SkillName::Grab) && $utocnik->hasSkill(SkillName::Frenzy) === false;
    }

    /**
     * Side Step (i v řetězu): AI volí nejbezpečnější sousední pole (nejméně zón soupeře); kouč-člověk odtlačeného
     * volí sám, i „nepoužít“ (P312, `Coach::sideStep`; ř. 8474-8478 "his coach may choose"). Při odtlačení
     * nanečisto (náhled pro otázku Stand Firm, ocenění AI) se neptá — počítá s volbou AI.
     *
     * @param list<Position> $squares
     * @param \Closure(Position): int $zonySoupere
     */
    private function sideStepPole(GameState $state, MatchPlayerDTO $kdo, array $squares, \Closure $zonySoupere): Position|false
    {
        usort($squares, static fn(Position $a, Position $b): int => $zonySoupere($a) <=> $zonySoupere($b));
        if ($this->nanecisto === true) {
            return $squares[0];
        }

        return $this->coach->sideStep($kdo->getTeamSide(), $kdo->getId(), $squares, $squares[0], $state);
    }

    private function maSideStep(MatchPlayerDTO $obrance): bool
    {
        return $obrance->hasSkill(SkillName::SideStep) && $obrance->getState()->canAct();
    }

    /**
     * P224, parita s C++ P222 (`pushSkills`): JEDINÝ predikát Grabu -- smí útočník Grab použít a
     * kam. Volá ho `odtlacit` (skutečné odtlačení) i otázka kouče (`grabQuestionSquares`).
     * `rules_bb2016.txt` ř. 8147-8154: Grab jen u akce Block (`$grabNeplati` = blitz, lezici cil
     * u B&C), "any empty square adjacent to his opponent", s Side Step se ruší, bez volného
     * sousedního pole neplatí. Vrací nabízená pole, nebo [].
     *
     * @return list<Position>
     */
    private function grabSquares(GameState $state, ?MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $grabNeplati): array
    {
        $defenderPos = $defender->getPosition();
        if ($grabNeplati || $defenderPos === null || $this->maGrab($attacker) === false || $this->maSideStep($defender)) {
            return [];
        }
        // OPRAVENO 30.10.2026 (uživatel, parita s C++ `pushSkills`) -- Grab platil i proti spoluhráči
        // (blok B&C "friend or foe", ř. 7820-7822). Grab ř. 8146-8150: "grab his opponent … any empty
        // square adjacent to his opponent to push back his opponent" ⇒ spoluhráče B&C odtlačí běžně.
        if ($attacker->getTeamSide() === $defender->getTeamSide()) {
            return [];
        }
        $squares = [];
        foreach ($defenderPos->getAdjacentPositions() as $pos) {
            if ($state->getPlayerAtPosition($pos) === null) {
                $squares[] = $pos;
            }
        }

        return $squares;
    }

    /**
     * P224: kouč-člověk se má zeptat na Grab? Vrací nabízená pole, nebo [] (neptat se): AI se
     * neptá, strana kostky musí obránce odtlačit (`obranceDrziPole` -- zakořeněný a Stand Firm soupeře
     * se neodtlačí, ř. 8578-8579, 1824-1825; stejně jako při skutečném odtlačení) a musí být kam.
     * P226: Stand Firm se rozhoduje dřív než Grab (bez odtlačení není co volit, ř. 8146-8150) --
     * neodpověděl-li ještě kouč obránce, vyletí odtud otázka na Stand Firm.
     *
     * @return list<Position>
     */
    public function grabQuestionSquares(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        BlockDiceFace $face,
        bool $isBlitz,
    ): array {
        $squares = $this->interaktivniTah ? $this->grabSquares($state, $attacker, $defender, $isBlitz) : [];
        $pushes = $squares !== [] && match ($face) {
            BlockDiceFace::PUSHED, BlockDiceFace::DEFENDER_STUMBLES, BlockDiceFace::DEFENDER_DOWN
                // Grab a Frenzy se vylučují (`maGrab`) ⇒ past na Frenzy tu nevzniká
                => $this->obranceDrziPole($state, $attacker, $defender, $isBlitz, null) === false,
            default => false,
        };

        return $pushes ? $squares : [];
    }

    /**
     * P82 (30.09.2026), port C++ 366fda3e / `block_handler.cpp:553-582`.
     * `rules_bb2016.txt` r. 546-552: rana v blitzu „costs one square of
     * movement". Bez normalniho pohybu se na ni GFI (2+, ve vanici 3+,
     * pocita se do limitu GFI; zakoreneny GFI nesmi, r. 8577-8578); bez GFI
     * se rana nehodi. Neuspesne GFI = pad ve VLASTNIM poli pred ranou, turnover.
     * Prehozy jako `attemptRoll` v C++: Sure Feet (1x za kolo), jinak Pro,
     * jinak tymovy (Loner). ⚠️ Interaktivni volbu prehozu tu clovek zatim nema.
     *
     * @param list<GameEvent> $events
     * @return array{state: GameState, outcome: 'paid'|'unpayable'|'fell'}
     */
    private function payBlitzBlock(GameState $state, MatchPlayerDTO $attacker, array &$events): array
    {
        $remaining = $attacker->getMovementRemaining() - 1;
        if ($this->ranaVBlitzuZaplatitelna($attacker) === false) {
            return ['state' => $this->utocnikDohral($state, $attacker->getId()), 'outcome' => 'unpayable'];
        }
        $attacker = $attacker->withMovementRemaining($remaining);
        $state = $state->withPlayer($attacker);
        if ($remaining >= 0) {
            return ['state' => $state, 'outcome' => 'paid'];
        }

        $id = $attacker->getId();
        $ok = GfiRoll::hodit($this->dice, $this->coach, $state, $attacker, RollType::GFI, $attacker->requirePosition(), $events);

        if ($ok === true) {
            return ['state' => $state->withPlayer($attacker), 'outcome' => 'paid'];
        }

        $events[] = GameEvent::playerFell($id);
        $events[] = GameEvent::turnover('Failed Going For It');
        // Pad na GFI je JEDNA funkce (`MoveHandler::knockDownAt`, r. 1702-1703) -- do
        //   09.10.2026 tu byla jeji ctvrta kopie (review P186, L1).
        [$state, $events] = $this->moveHandler->knockDownAt($state, $attacker, $attacker->requirePosition(), $events);

        return ['state' => $state, 'outcome' => 'fell'];
    }

    /**
     * P379: uvolněné pole `$vacated` je pole, odkud rána pošle obránce (stojí na novém poli, `$state` po odtlačení) do davu,
     * a spoluhráč útočníka, který ještě nehrál, na něj v tomto tahu dojde blitzem (blitz týmu volný; cesta nejvýš s jedním
     * hodem — úhyb nebo GFI; C++ čte šanci nedojít ≤ 1/3). Obránce, který ránu do davu sám zastaví (Stand Firm, kořen,
     * Side Step), ne.
     */
    private function drzetProDav(GameState $state, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, Position $vacated): bool
    {
        $pole = $defender->getPosition();
        $strana = $attacker->getTeamSide();
        if ($pole === null || $defender->getTeamSide() === $strana || $defender->getState() !== PlayerState::STANDING
            || self::davZastavi($attacker, $defender, false)
            || $state->getTeamState($strana)->isBlitzUsedThisTurn() || self::ranaPosleDoDavu($state, $vacated, $pole) === false) {
            return false;
        }
        $pathfinder = new Pathfinder($this->tzCalc);
        foreach ($state->getPlayersOnPitch($strana) as $p) {
            if ($p->getId() === $attacker->getId() || $p->hasActed() || $p->isRooted() || $p->getState() !== PlayerState::STANDING) {
                continue;
            }
            foreach ($pathfinder->findValidMoves($state, $p) as $cesta) {
                if ($cesta->getDestination()->equals($vacated) && $cesta->getDodgeCount() + $cesta->getGfiCount() <= 1) {
                    return true;
                }
            }
        }

        return false;
    }

    /**
     * P81 krok 3 (30.09.2026), port C++ `wantsFollowUp` (`block_handler.cpp:461`).
     * `rules_bb2016.txt` r. 608-611: follow-up je volba utocnika; povinny jen pro
     * Frenzy (r. 8138: „must always follow up if they can").
     * Clovek volbu posila (`$choice`); AI: mimo blitz pole zdarma bere, bez
     * zbytku pohybu taky; v blitzu se zbytkem pohybu nenasleduje na pole
     * s vic tackle zonami, nez kde stoji -- chce jeste odejit.
     */
    private function wantsFollowUp(
        GameState $state,
        MatchPlayerDTO $attacker,
        Position $attackerPos,
        Position $vacated,
        bool $isBlitz,
        ?bool $choice,
        MatchPlayerDTO $defender,
        bool $obranceSrazen,
    ): bool {
        // povinné: Frenzy ř. 8138 „must always follow up if they can“, Ball & Chain ř. 7824-7825 „must follow up“ (P366b)
        if ($attacker->hasSkill(SkillName::Frenzy) === true || $attacker->hasSkill(SkillName::BallAndChain) === true) {
            return true;
        }
        if ($choice !== null) {
            return $choice;
        }
        // P379 (uživatel 15. 12. 2026: „crowd push … proveď“; parita s C++ `surfFollowHold`): od lajny nenásledovat, když
        //   rána z uvolněného pole pošle stojícího obránce do davu a spoluhráč, který ještě nehrál, tam blitzem dojde.
        if ($obranceSrazen === false && $this->drzetProDav($state, $attacker, $defender, $vacated)) {
            return false;
        }
        if ($isBlitz === false || $attacker->getMovementRemaining() <= 0) {
            return true;
        }
        $side = $attacker->getTeamSide();
        $tzStay = $this->tzCalc->countTacklezones($state, $attackerPos, $side, $attacker->getId());
        $tzGo = $this->tzCalc->countTacklezones($state, $vacated, $side, $attacker->getId());

        return $tzGo <= $tzStay;
    }

    /**
     * Zaplatí útočník ránu v blitzu (pole pohybu, případně GFI; ř. 546-552, Frenzy ř. 8143-8145)?
     * Jedno místo pro `payBlitzBlock` i past na Frenzy (review P225, jako C++ `blitzBlockPayable`).
     */
    private function ranaVBlitzuZaplatitelna(MatchPlayerDTO $attacker): bool
    {
        return $attacker->getMovementRemaining() - 1 >= $this->gfiPodlaha($attacker);
    }

    /** Nejnižší zbývající pohyb, kam hráč smí jít přes GFI (2, se Sprintem 3; zakořeněný 0). Jedno místo (review 16.10.). */
    private function gfiPodlaha(MatchPlayerDTO $hrac): int
    {
        return -Pathfinder::maxGfi($hrac);
    }

    /**
     * Konec rány: útočník už jednal. V BLITZU smí stojící, nezakořeněný útočník dojít zbytkem pohybu
     * (`rules_bb2016.txt` ř. 551-552) — `hasMoved=false` pustí MOVE, `hasActed=true` zakáže cokoli jiného.
     * Jedno místo pro ránu i pro propadlou ránu (Foul Appearance) — review 16.10. (dřív dvě kopie).
     */
    private function ukoncitRanu(GameState $state, MatchPlayerDTO $attacker, bool $vBlitzu): GameState
    {
        $mayContinue = $vBlitzu
            && $attacker->getState() === PlayerState::STANDING
            && $attacker->isRooted() === false
            && $attacker->getMovementRemaining() > $this->gfiPodlaha($attacker);
        // P301: smí-li dojít, zůstává aktivním hráčem s `hasMoved=false` (`GameState::openMovePlayerId`)
        return $state->withPlayer($attacker->withHasActed(true)->withHasMoved($mayContinue === false));
    }

    /**
     * Foul Appearance (`rules_bb2016.txt` ř. 8127-8132): kdo blokuje hráče s tímto skillem, hodí D6 a na 1 je „too
     * revolted to make the block“ -- rána propadne. Jedno místo pro Block, Blitz i Multiple Block. Vrací true = propadla.
     *
     * @param list<GameEvent> $events
     */
    private function foulAppearanceOdradi(MatchPlayerDTO $attacker, MatchPlayerDTO $defender, array &$events): bool
    {
        if ($defender->hasSkill(SkillName::FoulAppearance) === false) {
            return false;
        }
        $hod = $this->dice->rollD6();
        $ok = $hod >= 2;
        $events[] = GameEvent::foulAppearance($defender->getId(), $attacker->getId(), $hod, $ok);

        return $ok === false;
    }

    /**
     * @param array<string, mixed> $params
     */
    /** @var \Closure(ActionResult, int, int): ActionResult|null pokračování pohybu Ball & Chain po jeho bloku (P366b) */
    private ?\Closure $poBlokuBnc = null;

    /** @param \Closure(ActionResult, int, int): ActionResult $pokracovani (výsledek bloku, id B&C, krok) → výsledek akce */
    public function setPoBlokuBnc(\Closure $pokracovani): void
    {
        $this->poBlokuBnc = $pokracovani;
    }

    /**
     * Blok Ball & Chain v kroku `$krok` (P366b, uživatel 14. 12. 2026 „b ano“): ř. 7819-7822 „will throw a block following
     * normal blocking rules against whoever is in that square, friend or foe (and it even ignores Foul Appearance!)“.
     * Týž čekající blok jako běžná rána (kostky, přehozy, volba kostky, Wrestle, Grab, Stand Firm, Fend, Piling On);
     * liší se: bez Foul Appearance a Dump-Off (blok se nehlásí — moje čtení), povinný follow-up (`wantsFollowUp`), bez
     * Frenzy (ř. 7832-7834). Po vyhodnocení pokračuje pohyb (`setPoBlokuBnc`). Dřív vlastní zjednodušená kopie
     * v `BallAndChainHandler::resolveAutoBlock` (bez Wrestle, přehozu kostek, Piling On, Fend, Dauntless).
     */
    public function blokBnc(GameState $state, MatchPlayerDTO $bnc, MatchPlayerDTO $cil, int $krok): ActionResult
    {
        [$attStr, $defStr] = $this->blockStrengths($state, $bnc, $cil, 0, 0);
        $diceInfo = $this->strCalc->getBlockDiceInfo($attStr, $defStr);

        return ActionResult::success($state->withPendingBlock(new PendingBlockDTO(
            attackerId: $bnc->getId(),
            defenderId: $cil->getId(),
            faces: $this->rollBlockDice($diceInfo['count']),
            attackerChooses: $diceInfo['attackerChooses'],
            isBlitz: false,
            isFrenzy: false,
            proAvailable: $bnc->hasSkill(SkillName::Pro) && $bnc->isProUsedThisTurn() === false,
            teamRerollAvailable: $state->getTeamState($state->getActiveTeam())->canUseReroll(),
            bncKrok: $krok,
        )), []);
    }

    public function resolve(GameState $state, array $params): ActionResult
    {
        $attackerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');

        $attacker = $state->actionPlayer($attackerId);
        $defender = $state->actionPlayer($targetId);

        $this->overitSousedstvi($attacker, $defender);
        $events = [];
        $isBlitz = ($params['isBlitz'] ?? false) === true;

        // P303: Jump Up — z lehu jen po hodu AG +2 (ř. 8199-8203)
        ['state' => $state, 'attacker' => $attacker, 'ok' => $vstal] = $this->jumpUpZLehu($state, $attacker, $events);
        if ($vstal === false) {
            return ActionResult::success($state, $events);
        }

        // P82: rana v blitzu stoji pole pohybu (pripadne GFI).
        if ($isBlitz === true) {
            $paid = $this->payBlitzBlock($state, $attacker, $events);
            $state = $paid['state'];
            if ($paid['outcome'] === 'fell') {
                return ActionResult::turnover($state, $events);
            }
            if ($paid['outcome'] === 'unpayable') {
                return ActionResult::success($state, $events);
            }
            $attacker = $state->requirePlayer($attackerId);
        }

        [$state, $events] = $this->dumpOff($state, $defender, $attackerId, $events, ($params['hornsBonus'] ?? false) === true ? 1 : 0, 0);
        $attacker = $state->requirePlayer($attackerId);
        $defender = $state->requirePlayer($targetId);

        // Foul Appearance: rana propadla, NOT a turnover.
        // OPRAVENO 16.10.2026 (P210, prevod C++ P209 (4)) -- tady se zavirala cela akce.
        //   `rules_bb2016.txt` r. 8131-8132: „too revolted to make the block and IT is wasted“
        //   -- propada rana, ne akce (jinde pravidla pisou vyslovne „the Action is wasted“,
        //   r. 8669). V blitzu smi tedy dal bezet (r. 551-552); pole za ranu uz je zaplacene
        //   (P82 vyse; rozhodl uzivatel 15.10.). Mimo blitz akce Block konci jako drive.
        if ($this->foulAppearanceOdradi($attacker, $defender, $events) === true) {
            return ActionResult::success($this->ukoncitRanu($state, $attacker, $isBlitz), $events);
        }

        // Chainsaw: D6 misto kostek bloku; 1 = zpetny raz. `rules_bb2016.txt` r. 7996-8017:
        //   brneni zasazeneho +3; srazi-li zpetny raz nositele, je to turnover (r. 366-368).
        if ($attacker->hasSkill(SkillName::Chainsaw) === true) {
            return $this->resolveChainsaw($state, $attacker, $defender, $events);
        }

        // Stab: bypass block dice entirely, go straight to armor roll
        if ($attacker->hasSkill(SkillName::Stab) === true) {
            return $this->resolveStab($state, $attacker, $defender, $events);
        }

        // Sily pro blok: Horns (+1 v blitzu), Dauntless, asistence -- viz `blockStrengths`
        [$attStr, $defStr] = $this->blockStrengths($state, $attacker, $defender, ($params['hornsBonus'] ?? false) === true ? 1 : 0, 0);

        // Determine dice
        $diceInfo = $this->strCalc->getBlockDiceInfo($attStr, $defStr);
        $diceCount = $diceInfo['count'];
        $attackerChooses = $diceInfo['attackerChooses'];

        // Roll block dice
        $faces = [];
        for ($i = 0; $i < $diceCount; $i++) {
            $faces[] = $this->rollBlockDie();
        }

        $activeSide = $state->getActiveTeam();

        // Create pending block for interactive resolution
        $pending = new PendingBlockDTO(
            attackerId: $attackerId,
            defenderId: $targetId,
            faces: $faces,
            attackerChooses: $attackerChooses,
            isBlitz: $isBlitz,
            isFrenzy: false,
            proAvailable: $attacker->hasSkill(SkillName::Pro) && $attacker->isProUsedThisTurn() === false,
            teamRerollAvailable: $state->getTeamState($activeSide)->canUseReroll(),
        );

        $state = $state->withPendingBlock($pending);

        return ActionResult::success($state, $events);
    }

    /**
     * Resolve block choice: apply chosen die face from pending block.
     *
     * P226: `$standFirm` = dosavadní odpovědi kouče-člověka na Stand Firm (id => použije); vnitřní
     * argument (`ActionResolver::resolveStandFirm`, `resolveGrab`), klient ho poslat nemůže.
     *
     * @param array<string, mixed> $params
     * @param array<int, bool>|null $standFirm
     */
    public function resolveBlockChoice(
        GameState $state,
        array $params,
        Position|false|null $grabVolba = null,
        ?array $standFirm = null,
    ): ActionResult {
        $pending = $state->getPendingBlock();
        if ($pending === null) {
            throw new \InvalidArgumentException('No pending block');
        }

        $faces = $pending->getFaces();

        $attacker = $state->actionPlayer($pending->getAttackerId());
        $defender = $state->actionPlayer($pending->getDefenderId());

        // OPRAVENO 08.10.2026 (audit parity, nález 5) -- tady stála prázdná "validace"
        //   (`if attackerChooses {} else {}`) a kostka se vždy vzala z `faceIndex` klienta:
        //   člověk-útočník si vybíral i tehdy, když vybírá obránce. Pravidla ř. 633-634:
        //   "The coach of the stronger player picks which block dice is used."
        //   Vybírá-li strana, kterou vede AI, volí její kouč (`autoChooseBlockDie`) a
        //   `faceIndex` se nečte. Jinak vybírá člověk v dialogu.
        if ($state->getPendingBlockChooserSide() === $state->getAiTeam()) {
            $index = $this->autoChooseBlockDie($faces, $pending->isAttackerChooses(), $attacker, $defender, $pending->isBlitz(), $state);
        } else {
            // Chybějící index není „první kostka“: Raw::int ho odmítne (dřív výchozí −1). Pravidla ověřují předem
            //   (`RulesEngine::validateChooseBlockDie`); tady jen pro interní volání (přehrání Grab / Stand Firm).
            $faceIndex = Raw::int($params, 'faceIndex');
            if ($faceIndex < 0 || $faceIndex >= count($faces)) {
                throw new \InvalidArgumentException('Invalid face index');
            }
            $index = $faceIndex;
        }
        $chosenFace = $faces[$index];

        // P224: kouč-člověk se ptá na Grab dřív, než se blok vyhodnotí; odpověď (`grabVolba`: pole
        //   nebo false) přijde přes `ActionType::RESOLVE_GRAB` a blok se dokončí stejnou volbou kostky.
        //   `$grabVolba` je jen vnitřní argument (volá ho `ActionResolver::resolveGrab`), klient ho
        //   v parametrech akce poslat nemůže. Follow-up se při otázce nebere z kostky: pravidla
        //   (ř. 608-611) ho řadí až za odtlačení, volí se spolu s odpovědí.
        $isBlitz = $pending->isBlitz();
        // P309 (uživatel 20.11.2026): Juggernaut v blitzu "may choose to treat a 'Both Down' result as if a 'Pushed'
        //   result has been rolled instead" (ř. 8191-8195). OPRAVENO 20.11. -- dřív převod vždy (`applyBlockResult`).
        //   Rozhoduje útočník: kouč-člověk otázkou (`Coach::juggernaut`, přehrání), AI podle `aiJuggernautFace`.
        //   Jedno místo nad definitivně zvolenou kostkou (i když ji vybral obránce). Odpověď z dřívějšího přerušení
        //   téhož bloku otázkou na Stand Firm / Grab vrátí kouč sám (P312 `Coach::predradit`, dřív `$juggernautVolba`).
        $mozno = $chosenFace === BlockDiceFace::BOTH_DOWN && $isBlitz && $attacker->hasSkill(SkillName::Juggernaut);
        $juggernaut = $mozno && $this->coach->juggernaut(
            $attacker->getTeamSide(),
            $attacker->getId(),
            $defender->getId(),
            $this->aiJuggernautFace($chosenFace, $attacker, $defender, true, $state) === BlockDiceFace::PUSHED,
            $state->withPendingBlock(null),
        );
        $ucinek = $juggernaut ? BlockDiceFace::PUSHED : $chosenFace;   // jak se kostka vyhodnotí
        // P81 krok 3: follow-up je volba -- clovek ji posila spolu s kostkou,
        //   bez parametru rozhodne pravidlo AI (`wantsFollowUp`).
        // boolean ověřují pravidla (`validateChooseBlockDie`, `validateGrab`); dřív `(bool)` ⇒ řetězec "false" = ano
        $followUpChoice = array_key_exists('followUp', $params) ? $params['followUp'] === true : null;

        // P226: otázka na Stand Firm (přímý obránce i řetěz) přeruší vyhodnocení dřív, než se cokoli
        //   hodí nebo pohne (odtlačení je až do rozhodnutí čisté) -- stav se vrací s čekajícím blokem
        //   a po odpovědi se blok vyhodnotí znovu od téže kostky se všemi odpověďmi.
        $odpovedi = $standFirm ?? [];
        [$result, $kdo] = $this->sOtazkouNaStandFirm($odpovedi, function () use ($state, $attacker, $defender, $chosenFace, $ucinek, $juggernaut, $isBlitz, $grabVolba, $index, $odpovedi, $faces, $pending, $followUpChoice): ActionResult {
            if ($grabVolba === null) {
                $squares = $this->grabQuestionSquares($state, $attacker, $defender, $ucinek, $isBlitz);
                if ($squares !== []) {
                    return ActionResult::success($state->withPendingGrab(new PendingGrabDTO(
                        $pending->getBncKrok() === null ? 'block' : 'bnc',   // B&C: follow-up povinný (P366b)
                        $attacker->getId(),
                        $defender->getId(),
                        $squares,
                        faceIndex: $index,
                        standFirm: $odpovedi,
                    )), []);
                }
            }

            $faceValues = array_map(fn(BlockDiceFace $f) => $f->value, $faces);
            $events = [];
            $events[] = GameEvent::blockAttempt(
                $pending->getAttackerId(),
                $pending->getDefenderId(),
                count($faces),
                $pending->isAttackerChooses(),
                $faceValues,
                $chosenFace->value,
            );
            if ($juggernaut === true) {
                $events[] = GameEvent::juggernaut($attacker->getId());
            }

            // Clear pending block
            return $this->applyBlockResult($state->withPendingBlock(null), $attacker, $defender, $ucinek, $events, $isBlitz, false, $pending->isFrenzy() ? null : $ucinek, $followUpChoice, $grabVolba);
        });
        if ($kdo !== null) {
            return ActionResult::success($state->withPendingStandFirm(new PendingStandFirmDTO(
                $kdo,
                $attacker->getId(),
                $defender->getId(),
                $chosenFace,
                ...$this->otazkaNaStandFirm($state, $attacker, $defender, $isBlitz, $odpovedi, $grabVolba, true, $kdo),
                faceIndex: $index,
                answers: $odpovedi,
                followUp: $followUpChoice,
                grab: $grabVolba,
            )), []);
        }
        assert($result instanceof ActionResult);
        if ($result->getNewState()->getPendingGrab() !== null) {
            return $result;
        }

        // Frenzy: povinna druha rana, kdyz oba stoji a sousedi -- ale JEN po vysledku
        //   Pushed / Defender Stumbles.
        // OPRAVENO 08.10.2026 (audit parity, nález 7) -- na zvolenou kostku se tu nehledělo:
        //   druhá rána se házela i po Both Down, když oba díky Blocku zůstali stát.
        //   Pravidla ř. 8138-8141: "If a 'Pushed' or 'Defender Stumbles' result was chosen,
        //   the player must immediately throw a second block against the same opponent so
        //   long as they are both still standing and adjacent."
        //   Both Down, který Juggernaut v blitzu zvolil brát "as if a 'Pushed' result has been
        //   rolled instead" (ř. 8194-8195), je Pushed (`$ucinek`, P309).
        $frenzyTrigger = $ucinek === BlockDiceFace::PUSHED || $ucinek === BlockDiceFace::DEFENDER_STUMBLES;
        // B&C Frenzy nesmí (ř. 7832-7834, `smiPouzit`)
        if ($frenzyTrigger && $result->isTurnover() === false && $attacker->smiPouzit(SkillName::Frenzy) && $pending->isFrenzy() === false) {
            $frenzyState = $result->getNewState();
            $frenzyAttacker = $frenzyState->requirePlayer($pending->getAttackerId());
            $frenzyDefender = $frenzyState->requirePlayer($pending->getDefenderId());

            // stojící hráč je vždy na hřišti (má pole)
            if ($frenzyAttacker->getState() === PlayerState::STANDING && $frenzyDefender->getState() === PlayerState::STANDING
                && $frenzyAttacker->requirePosition()->distanceTo($frenzyDefender->requirePosition()) === 1
            ) {
                $frenzyEvents = $result->getEvents();
                // P82: i druha rana Frenzy v blitzu stoji pole (C++ `block_handler.cpp:557`).
                if ($isBlitz === true) {
                    $paid = $this->payBlitzBlock($frenzyState, $frenzyAttacker, $frenzyEvents);
                    if ($paid['outcome'] === 'fell') {
                        return ActionResult::turnover($paid['state'], $frenzyEvents);
                    }
                    if ($paid['outcome'] === 'unpayable') {
                        return ActionResult::success($paid['state'], $frenzyEvents);
                    }
                    $frenzyState = $paid['state'];
                    $frenzyAttacker = $frenzyState->requirePlayer($pending->getAttackerId());
                }
                $frenzyEvents[] = GameEvent::frenzyBlock($pending->getAttackerId(), $pending->getDefenderId());

                // Sily znovu na novych polich -- vcetne Dauntless (pred 08.10.2026 se u druhe
                //   rany nehazel; r. 8026-8027: plati, kdykoli hrac blokuje silnejsiho)
                // OPRAVENO 19.11.2026 (audit parity 08.10., nález 18; C++ totéž) -- druhá rána v blitzu byla bez
                //   Horns. Ř. 8173-8175: „adds 1 to the player's Strength for ANY BLOCK(S) he makes during a Blitz“.
                [$attStr2, $defStr2] = $this->blockStrengths($frenzyState, $frenzyAttacker, $frenzyDefender, $this->hornsBonus($frenzyAttacker, $isBlitz), 0);
                $diceInfo2 = $this->strCalc->getBlockDiceInfo($attStr2, $defStr2);

                $faces2 = [];
                for ($i = 0; $i < $diceInfo2['count']; $i++) {
                    $faces2[] = $this->rollBlockDie();
                }

                $activeSide = $frenzyState->getActiveTeam();
                $frenzyPending = new PendingBlockDTO(
                    attackerId: $pending->getAttackerId(),
                    defenderId: $pending->getDefenderId(),
                    faces: $faces2,
                    attackerChooses: $diceInfo2['attackerChooses'],
                    isBlitz: $isBlitz,
                    isFrenzy: true,
                    proAvailable: $frenzyAttacker->hasSkill(SkillName::Pro) && $frenzyAttacker->isProUsedThisTurn() === false,
                    teamRerollAvailable: $frenzyState->getTeamState($activeSide)->canUseReroll(),
                );

                $frenzyState = $frenzyState->withPendingBlock($frenzyPending);
                return ActionResult::success($frenzyState, $frenzyEvents);
            }
        }

        // Mark attacker as acted
        $finalState = $result->getNewState();
        $updatedAttacker = $finalState->getPlayer($pending->getAttackerId());
        if ($updatedAttacker !== null) {
            // ⛔ P81 (30.09.2026), port C++ 771d1ecc: po rane v BLITZU smi
            //   stojici utocnik dojit zbytkem pohybu (`rules_bb2016.txt`
            //   r. 551-552) -- vcetne GFI, ktere mu zbyly; zakoreneny ne.
            //   Aktivace zustava otevrena: `hasMoved=false` pusti MOVE,
            //   `hasActed=true` zakaze cokoli jineho.
            $finalState = $this->ukoncitRanu($finalState, $updatedAttacker, $isBlitz && $result->isTurnover() === false);
        }

        $vysledek = $result->isTurnover() === true
            ? ActionResult::turnover($finalState, $result->getEvents())
            : ActionResult::success($finalState, $result->getEvents());
        $bncKrok = $pending->getBncKrok();
        if ($bncKrok !== null) {
            $dal = $this->poBlokuBnc ?? throw new \LogicException('Ball & Chain block without continuation');

            return $dal($vysledek, $pending->getAttackerId(), $bncKrok);
        }

        return $vysledek;
    }

    /**
     * Reroll block dice: Pro (4+) or Team Reroll -- oboji prehodi VSECHNY kostky.
     *
     * ⛔ OPRAVA 18.09.2026: `rules_bb2016.txt` r. 919-924 -- "a re-roll allows
     *   you to re-roll all the dice that produced any one result [...] a three
     *   dice block, in which case all three dice would be rolled again"; Pro je
     *   prehoz "any one dice roll" (r. 8381-8382), r. 982 "use my Pro skill to
     *   re-roll that block". Pro driv prehodil jen nejhorsi kostku. Kostka se
     *   prehazuje nejvys jednou (r. 926) => po Pro uz tymovy prehoz jen na
     *   neuspesny HOD PRO (r. 8385-8387), po tymovem uz Pro ne.
     *
     * @param array<string, mixed> $params
     */
    public function resolveBlockReroll(GameState $state, array $params): ActionResult
    {
        $pending = $state->getPendingBlock();
        if ($pending === null) {
            throw new \InvalidArgumentException('No pending block');
        }

        $type = Raw::string($params, 'type');
        $attacker = $state->actionPlayer($pending->getAttackerId());
        $defender = $state->actionPlayer($pending->getDefenderId());

        $events = [];
        $faces = $pending->getFaces();

        switch ($type) {
            case 'pro':
                if ($pending->isProAvailable() === false) {
                    throw new \InvalidArgumentException('Pro not available');
                }
                $proRoll = $this->dice->rollD6();
                $attacker = $attacker->withProUsedThisTurn(true);
                $state = $state->withPlayer($attacker);
                if ($proRoll >= 4) {
                    $events[] = GameEvent::proReroll($attacker->getId(), $proRoll, true, null);
                    $pending = $pending->withRerollUsed()->withFaces($this->rollBlockDice(count($faces)));
                } else {
                    $events[] = GameEvent::proReroll($attacker->getId(), $proRoll, false, null);
                    $pending = $pending->withProFailed();
                }
                $state = $state->withPendingBlock($pending);
                return ActionResult::success($state, $events);

            case 'team':
                if ($pending->isTeamRerollAvailable() === false) {
                    throw new \InvalidArgumentException('Team reroll not available');
                }
                // týmový přehoz s Lonerem jedním místem (`ThrowReroll::teamReroll`, P294 /simplify; dřív ruční kopie)
                $tym = ThrowReroll::teamReroll($this->dice, $state, $attacker, $state->getActiveTeam(), $events);
                $state = $tym['state'];
                if ($tym['ok'] === true) {
                    // po neuspesnem Pro se prehazuje HOD PRO (r. 8385-8387)
                    $proAllowed = $pending->isProFailed() === false || ProCheck::roll($this->dice, $attacker, $events)['allowed'];
                    $pending = $proAllowed
                        ? $pending->withTeamRerollUsed()->withFaces($this->rollBlockDice(count($faces)))
                        : $pending->withTeamRerollUsed();
                } else {
                    $pending = $pending->withTeamRerollUsed();
                }
                $state = $state->withPendingBlock($pending);
                return ActionResult::success($state, $events);

            default:
                throw new \InvalidArgumentException("Unknown reroll type: $type");
        }
    }

    /**
     * Auto-resolve a pending block (for AI): choose best face, use rerolls if beneficial.
     */
    public function autoResolvePendingBlock(GameState $state): ActionResult
    {
        $pending = $state->getPendingBlock();
        if ($pending === null) {
            throw new \InvalidArgumentException('No pending block');
        }

        $attacker = $state->actionPlayer($pending->getAttackerId());
        $defender = $state->actionPlayer($pending->getDefenderId());

        // ⛔ 15.09.2026: tady byl nejdriv pokus o Brawler -- skill z BB2020, v BB2016
        //   neexistuje (`evidence/audit_pravidla_20260915.md`). Odstranen na pokyn uzivatele.
        $bestIdx = $this->autoChooseBlockDie($pending->getFaces(), $pending->isAttackerChooses(), $attacker, $defender, $pending->isBlitz(), $state);

        // P328 (uživatel 25.11.2026: „6 ano“, parita s C++ `resolveBlock`): špatný výsledek ⇒ napřed Pro, po
        //   neúspěšném Pro týmový přehoz HODU PRO (ř. 8385-8387), bez Pro týmový přehoz kostek. Na soupeřova nosiče je
        //   špatný každý výsledek, který ho nesrazí ani mu nevezme míč (C++ P249c). Jeden krok na volání: ActionResolver
        //   volá znovu, dokud blok čeká. Po úspěšném Pro je kostka přehozená ⇒ týmový přehoz už nejde (`withRerollUsed`,
        //   C++ `rerolled`); po neúspěšném zůstaly tytéž špatné kostky a týmový přehoz přehodí hod Pro (`resolveBlockReroll`).
        if ($this->aiChcePrehoz($pending->getFaces()[$bestIdx], $attacker, $defender, $pending->isBlitz(), $state) === true) {
            if ($pending->isProAvailable() === true) {
                return $this->resolveBlockReroll($state, ['type' => 'pro']);
            }
            if ($pending->isTeamRerollAvailable() === true) {
                return $this->resolveBlockReroll($state, ['type' => 'team']);
            }
        }

        // OPRAVENO 20.11.2026 (P308) -- kostku vybíral engine i za člověka-obránce (`autoChooseBlockDie`). Pravidla
        //   ř. 633-634: "The coach of the stronger player picks which block dice is used." (`kostkaKouce`)
        $bestIdx = $this->kostkaKouce($state, $attacker, $defender, $pending->getFaces(), $pending->isAttackerChooses(), $bestIdx, $pending->isFrenzy());

        return $this->resolveBlockChoice($state, ['faceIndex' => $bestIdx]);
    }

    /**
     * Resolve a Multiple Block action: block two adjacent opponents, each at +2 ST, no follow-up.
     *
     * @param array<string, mixed> $params
     */
    public function resolveMultipleBlock(GameState $state, array $params): ActionResult
    {
        $attackerId = Raw::int($params, 'playerId');
        $targetId1 = Raw::int($params, 'targetId');
        $targetId2 = Raw::int($params, 'targetId2');

        $attacker = $state->actionPlayer($attackerId);
        $defender1 = $state->actionPlayer($targetId1);
        $defender2 = $state->actionPlayer($targetId2);

        $this->overitSousedstvi($attacker, $defender1);
        $this->overitSousedstvi($attacker, $defender2);
        $events = [];

        $events[] = GameEvent::multipleBlock($attackerId, $targetId1, $targetId2);
        // P303: Jump Up — z lehu jen po hodu AG +2 (ř. 8199-8203); nevstal-li, `multipleBlockOd` nehodí nic (neleží-li
        //   útočník, další blok není) a akci uzavře
        ['state' => $state] = $this->jumpUpZLehu($state, $attacker, $events);

        return $this->multipleBlockOd($state, $attackerId, [$targetId1, $targetId2], 0, $events, null);
    }

    /**
     * P226: odpověď kouče-člověka na Stand Firm uprostřed Multiple Block -- dokončí rozpracovaný
     * blok (kostka už padla) a pokračuje dalším cílem.
     *
     * @param array<int, bool> $odpovedi
     */
    public function resumeMultipleBlock(GameState $state, PendingStandFirmDTO $pending, array $odpovedi): ActionResult
    {
        return $this->multipleBlockOd(
            $state->withPendingStandFirm(null),
            $pending->getAttackerId(),
            $pending->getTargets(),
            $pending->getIndex(),
            [],
            ['face' => $pending->getFace() ?? throw new \LogicException('Multiple Block Stand Firm question has no block face'), 'odpovedi' => $odpovedi],
        );
    }

    /**
     * Bloky Multiple Block od cíle `$od` ("Make each block in turn as normal"). `$obnoveno`: kostka
     * a odpovědi na Stand Firm pro blok, na kterém akce čekala na kouče (P226).
     *
     * @param list<int> $targets
     * @param list<GameEvent> $events
     * @param array{face: BlockDiceFace, odpovedi: array<int, bool>}|null $obnoveno
     */
    private function multipleBlockOd(GameState $state, int $attackerId, array $targets, int $od, array $events, ?array $obnoveno): ActionResult
    {
        foreach (array_slice($targets, $od, null, true) as $i => $targetId) {
            $attacker = $state->requirePlayer($attackerId);
            $defender = $state->requirePlayer($targetId);
            // Další blok jen, když útočník stojí (ř. 8305-8306) -- po Piling On kouče-člověka leží bez turnoveru;
            //   z lehu i po nepovedeném Jump Up
            if ($attacker->getState() !== PlayerState::STANDING) {
                return ActionResult::success($this->utocnikDohral($state, $attackerId), $events);
            }
            [$state, $events, $vysledek] = $this->resolveSingleMultipleBlock($state, $attacker, $defender, $events, $obnoveno, $targets, $i);
            $obnoveno = null;
            if ($vysledek instanceof PendingStandFirmDTO) {
                return ActionResult::success($state->withPendingStandFirm($vysledek), $events);
            }
            // If attacker went down, turnover, no further block
            if ($vysledek === true) {
                return ActionResult::turnover($this->utocnikDohral($state, $attackerId), $events);
            }
        }

        return ActionResult::success($this->utocnikDohral($state, $attackerId), $events);
    }

    /** Akce útočníka skončila: už se nehne ani nejedná (`rules_bb2016.txt` ř. 423-429). */
    private function utocnikDohral(GameState $state, int $attackerId): GameState
    {
        return $state->withPlayer($state->requirePlayer($attackerId)->withHasActed(true)->withHasMoved(true));
    }

    /**
     * Resolve a single block within a Multiple Block action (+2 defender ST, no follow-up).
     * P226: hráče kouče-člověka se ptá na Stand Firm -- vrátí stav před odtlačením a otázku
     * (3. prvek); `$obnoveno` = kostka už padla, zbývá odtlačení s odpověďmi.
     *
     * @param list<GameEvent> $events
     * @param array{face: BlockDiceFace, odpovedi: array<int, bool>}|null $obnoveno
     * @param list<int> $targets
     * @return array{0: GameState, 1: list<GameEvent>, 2: bool|PendingStandFirmDTO} stav, události, útočník padl / otázka
     */
    private function resolveSingleMultipleBlock(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        array $events,
        ?array $obnoveno,
        array $targets,
        int $index,
    ): array {
        // Oba stojí na hřišti vedle sebe: ověřeno na začátku (`overitSousedstvi`) a první blok druhého cíle nepohne
        //   (pole odtlačení i řetězu jsou od útočníka 2 daleko, Grab jen na volné pole).
        if ($obnoveno !== null) {
            return $this->multipleBlockOdtlaceni($state, $attacker, $defender, $events, $obnoveno['face'], $obnoveno['odpovedi'], $targets, $index);
        }

        [$state, $events] = $this->dumpOff($state, $defender, $attacker->getId(), $events, 0, 2);
        $attacker = $state->requirePlayer($attacker->getId());
        $defender = $state->requirePlayer($defender->getId());

        // Foul Appearance: tahle rána propadne, Multiple Block pokračuje
        if ($this->foulAppearanceOdradi($attacker, $defender, $events) === true) {
            return [$state, $events, false];
        }

        // Pila se v Multiple Block nepouziva (`rules_bb2016.txt` r. 8014-8015) --
        //   `RulesEngine` tuhle akci nositeli pily nenabidne ani nepovoli.

        // Stab: bypass block dice
        if ($attacker->hasSkill(SkillName::Stab) === true) {
            return [...$this->bodnout($state, $attacker, $defender, $events), false];
        }

        // Sily pro blok; obrance ma v Multiple Block +2 (`rules_bb2016.txt` r. 8300-8301:
        //   "each defender's strength is increased by 2") -- to je modifikator sily, takze
        //   se s nim pocita uz pro Dauntless ("after all other modifiers", r. 8034-8035).
        [$attStr, $defStr] = $this->blockStrengths($state, $attacker, $defender, 0, 2);

        // Determine dice
        $diceInfo = $this->strCalc->getBlockDiceInfo($attStr, $defStr);
        $diceCount = $diceInfo['count'];
        $attackerChooses = $diceInfo['attackerChooses'];

        // Roll block dice
        $faces = [];
        for ($i = 0; $i < $diceCount; $i++) {
            $faces[] = $this->rollBlockDie();
        }

        // Auto-choose best face
        $chosenIdx = $this->autoChooseBlockDie($faces, $attackerChooses, $attacker, $defender, false);

        // Pro reroll on bad block result
        if ($attacker->hasSkill(SkillName::Pro) && $attacker->isProUsedThisTurn() === false) {
            if ($this->spatnaKostka($faces[$chosenIdx], $attacker, $defender, false) === true) {
                $proRoll = $this->dice->rollD6();
                $attacker = $attacker->withProUsedThisTurn(true);
                $state = $state->withPlayer($attacker);
                if ($proRoll >= 4) {
                    // ⛔ OPRAVA 18.09.2026: Pro prehodi VSECHNY kostky bloku (r. 919-924, 982)
                    $faces = $this->rollBlockDice(count($faces));
                    $chosenIdx = $this->autoChooseBlockDie($faces, $attackerChooses, $attacker, $defender, false);
                    $events[] = GameEvent::proReroll($attacker->getId(), $proRoll, true, null);
                } else {
                    $events[] = GameEvent::proReroll($attacker->getId(), $proRoll, false, null);
                }
            }
        }
        // OPRAVENO 20.11.2026 (P308 obránce, P319 útočník) -- kostku vybíral engine i za kouče-člověka.
        //   Ř. 633-634: "The coach of the stronger player picks which block dice is used." (`kostkaKouce`)
        $chosenFace = $faces[$this->kostkaKouce($state, $attacker, $defender, $faces, $attackerChooses, $chosenIdx)];

        $faceValues = array_map(fn(BlockDiceFace $f) => $f->value, $faces);
        $events[] = GameEvent::blockAttempt(
            $attacker->getId(),
            $defender->getId(),
            $diceCount,
            $attackerChooses,
            $faceValues,
            $chosenFace->value,
        );

        return $this->multipleBlockOdtlaceni($state, $attacker, $defender, $events, $chosenFace, [], $targets, $index);
    }

    /**
     * Výsledek jednoho bloku Multiple Block (bez follow-upu) s otázkou na Stand Firm (P226).
     *
     * @param list<GameEvent> $events
     * @param array<int, bool> $odpovedi
     * @param list<int> $targets
     * @return array{0: GameState, 1: list<GameEvent>, 2: bool|PendingStandFirmDTO} stav, události, útočník padl / otázka
     */
    private function multipleBlockOdtlaceni(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        array $events,
        BlockDiceFace $face,
        array $odpovedi,
        array $targets,
        int $index,
    ): array {
        // Apply block result with noFollowUp = true
        [$result, $kdo] = $this->sOtazkouNaStandFirm(
            $odpovedi,
            fn(): ActionResult => $this->applyBlockResult($state, $attacker, $defender, $face, $events, false, true, null),
        );
        if ($kdo !== null) {
            return [$state, $events, new PendingStandFirmDTO(
                $kdo,
                $attacker->getId(),
                $defender->getId(),
                $face,
                // Multiple Block se na Grab neptá -- skutečné odtlačení volí jako AI (`grabVolba` null)
                ...$this->otazkaNaStandFirm($state, $attacker, $defender, false, $odpovedi, null, false, $kdo),
                kind: 'mb',
                answers: $odpovedi,
                targets: $targets,
                index: $index,
            )];
        }
        assert($result instanceof ActionResult);

        return [$result->getNewState(), $result->getEvents(), $result->isTurnover()];
    }

    /**
     * Síly obou hráčů pro blok: síla + modifikátory (Horns, +2 v Multiple Block), pak
     * Dauntless, a teprve potom asistence. Jediné místo pro všechny tři rány (běžná,
     * druhá rána Frenzy, Multiple Block).
     *
     * OPRAVENO 08.10.2026 (audit parity, nález 8) -- Dauntless tu byl třikrát špatně:
     *   úspěch už při rovnosti (`>=`); po úspěchu `max(síla útočníka, síla obránce VČETNĚ
     *   jeho asistencí)`, takže obranné asistence zmizely a útočné se nepřičetly; porovnával
     *   holé síly bez Horns; a u druhé rány Frenzy se neházel vůbec.
     *   Pravidla ř. 8026-8035: "The skill only works when the player attempts to block an
     *   opponent who is stronger than himself. ... If the total is equal to or lower than
     *   the opponent's Strength, the player must block using his normal Strength. If the
     *   total is greater, then the player ... counts as having a Strength equal to his
     *   opponent's ... The strength of both players is calculated before any defensive or
     *   offensive assists are added but after all other modifiers."
     *
     * @return array{0: int, 1: int} síla útočníka a obránce včetně asistencí
     */
    private function blockStrengths(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        int $attackerModifier,
        int $defenderModifier,
        bool $dauntless = true,
    ): array {
        $attSt = $attacker->getStats()->getStrength() + $attackerModifier;
        $defSt = $defender->getStats()->getStrength() + $defenderModifier;

        if ($dauntless && $attacker->hasSkill(SkillName::Dauntless) && $attSt < $defSt
            && $this->dice->rollD6() + $attSt > $defSt
        ) {
            $attSt = $defSt;
        }

        return [
            $attSt + $this->strCalc->countAssists($state, $attacker, $defender->requirePosition()),
            $defSt + $this->strCalc->countAssists($state, $defender, $attacker->requirePosition()),
        ];
    }

    /**
     * Zásah místo bloku (Stab, pila): brnění a zranění oběti bez kostek bloku, bez odtlačení a bez turnoveru; padlý
     * nosič pustí míč. JEDNO místo pro modifikátory (měsíční review 3.12.2026, uživatel: „proč to není na jednom
     * místě?“ — dřív tři kopie: Stab, Stab v Multiple Block, pila; Mighty Blow 14.09. i Claw 3.12. se opravovaly na
     * každé zvlášť):
     *   - Mighty Blow ne (`rules_bb2016.txt` r. 8291-8297: „cannot be used with the Stab or Chainsaw skills“),
     *   - Claw ne (jen „during a block“, r. 8018-8022; Stab/pila jsou „instead of a block“, r. 7997-7999, 8494-8496),
     *   - Nurgle's Rot ano; pila +3 přes `$armourBonus` (r. 8001-8002); bonus za pilu OBĚTI ne
     *     (Stab „unmodified Armour roll“, r. 8495-8496); Stakes +1 jen u Stab (`bodnout`, P374).
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function zasahMistoBloku(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        int $armourBonus,
        array $events,
    ): array {
        $injResult = $this->injuryResolver->resolve(
            $defender,
            $this->dice,
            $armourBonus,
            hasNurglesRot: $attacker->hasSkill(SkillName::NurglesRot),
            chainsawHolderBonus: false,
        );
        $defender = $injResult['player'];
        $state = $state->withPlayer($defender);
        $events = array_merge($events, $injResult['events']);

        // Padlý nosič pustí míč; odstraněný ze hřiště (KO, zranění) ho pustí na svém původním poli (pozice míče)
        if ($defender->getState() !== PlayerState::STANDING) {
            [$state, $events] = $this->ballResolver->handleBallOnPlayerDown($state, $defender, $events);
        }

        return [$state, $events];
    }

    /**
     * Bodnutí místo bloku: „Make an unmodified Armour roll (except for Stakes)“ (`rules_bb2016.txt` ř. 8491-8503).
     * Jedno místo pro Block i Multiple Block.
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function bodnout(GameState $state, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, array $events): array
    {
        $events[] = GameEvent::stab($attacker->getId(), $defender->getId());
        // OPRAVENO 15. 12. 2026 (P374, uživatel „1 ano“): Stakes ř. 8504-8508 = jen +1 k brnění při Stab proti hráči týmu Khemri, Necromantic, Undead nebo Vampire (ř. 8491-8492 „unmodified Armour roll (except for Stakes)“).
        //   Dřív Stakes k brnění nepřidaly nic a místo toho rušily Regeneraci (i při běžném bloku a faulu).
        $stakes = $attacker->hasSkill(SkillName::Stakes)
            && in_array($state->getTeamState($defender->getTeamSide())->getRaceName(), self::STAKES_RASY, true) ? 1 : 0;

        return $this->zasahMistoBloku($state, $attacker, $defender, $stakes, $events);
    }

    /**
     * Resolve Stab: armor roll (no block dice, no pushback, never turnover).
     *
     * @param list<GameEvent> $events
     */
    private function resolveStab(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        array $events,
    ): ActionResult {
        [$state, $events] = $this->bodnout($state, $attacker, $defender, $events);

        return ActionResult::success($this->utocnikDohral($state, $attacker->getId()), $events);
    }

    /**
     * Resolve Chainsaw: roll D6 first — on 1 kickback (armor roll on attacker),
     * on 2+ armor roll on defender. No block dice, no pushback, never turnover.
     *
     * @param list<GameEvent> $events
     */
    private function resolveChainsaw(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        array $events,
    ): ActionResult {
        $events[] = GameEvent::chainsaw($attacker->getId(), $defender->getId());

        // Roll D6: 1 = kickback, 2+ = attack defender
        $chainsawRoll = $this->dice->rollD6();

        if ($chainsawRoll === 1) {
            // Kickback: armor roll on attacker
            $events[] = GameEvent::chainsawKickback($attacker->getId());
            $injResult = $this->injuryResolver->resolve($attacker, $this->dice); // +3 za vlastni pilu prida resolver
            $attacker = $injResult['player'];
            $state = $state->withPlayer($attacker);
            $events = array_merge($events, $injResult['events']);

            // Drop ball if attacker was carrier and knocked down
            if ($attacker->getState() !== PlayerState::STANDING) {
                [$state, $events] = $this->ballResolver->handleBallOnPlayerDown($state, $attacker, $events);
            }

            $state = $this->utocnikDohral($state, $attacker->getId());
            // Srazeny hrac tymu na tahu = turnover (`rules_bb2016.txt` r. 366-368).
            if ($attacker->getState()->canAct() === false) {
                return ActionResult::turnover($state, $events);
            }
            return ActionResult::success($state, $events);
        }

        // Normal chainsaw attack on defender: armor roll (2D6) +3 (ř. 8001-8002)
        [$state, $events] = $this->zasahMistoBloku($state, $attacker, $defender, InjuryResolver::CHAINSAW_ARMOUR_BONUS, $events);

        return ActionResult::success($this->utocnikDohral($state, $attacker->getId()), $events);
    }

    /**
     * Apply the chosen block die result.
     *
     * @param list<GameEvent> $events
     * @param BlockDiceFace|null $pastFace strana kostky pro past na Frenzy (`obranceDrziPole`), smí-li po ráně přijít
     *   druhá rána; null = nesmí (sama druhá rána Frenzy, Multiple Block). Dřív dva příznaky (`$druhaRanaFrenzy`,
     *   `$noFollowUp`) s výchozími hodnotami, které nikdo nepoužil (P339 mutanti 27-29).
     */
    private function applyBlockResult(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        BlockDiceFace $face,
        array $events,
        bool $isBlitz,
        bool $noFollowUp,
        ?BlockDiceFace $pastFace,
        ?bool $followUpChoice = null,
        Position|false|null $grabVolba = null,
    ): ActionResult {
        // Oba na hřišti: ověřeno před hodem (`overitSousedstvi`); druhý cíl Multiple Block první blok nepohne
        //   (`resolveSingleMultipleBlock`). Dřív tu byl tichý `failure` pro cestu, která nenastává.
        $attackerPos = $attacker->requirePosition();
        $defenderPos = $defender->requirePosition();

        $attackerDown = false;
        $defenderDown = false;
        $defenderPushed = false;

        switch ($face) {
            case BlockDiceFace::ATTACKER_DOWN:
                $attackerDown = true;
                break;

            case BlockDiceFace::BOTH_DOWN:
                // Juggernaut (P309): převod na Pushed je volba, rozhodne se v `resolveBlockChoice` -- sem přijde už Pushed.
                // Wrestle: oba jdou na zem bez hodu na brneni -- kdyz ho nektery z nich POUZIJE.
                // OPRAVENO 08.10.2026 (audit parity, nález 6) -- tady stálo "má-li Wrestle
                //   kdokoli z dvojice, použije se vždy". Pravidla ř. 8671-8672: "This player
                //   **may** use Wrestle when he blocks or is blocked"; ř. 1820: "Skill use is
                //   not mandatory." Volí se v `wrestleUsed`.
                if ($this->wrestleUsed($state, $attacker, $defender, $isBlitz) === true) {
                    // ⛔⛔ OPRAVA 11.09.2026: Wrestle NENÍ bezpodmínečně bez
                    //   turnoveru. `rules_bb2016.txt` r. 8677-8678:
                    //   „Use of this skill does not cause a turnover **unless
                    //   the active player was holding the ball**."
                    //   A katalog turnoverů r. 368-372 to říká stejně: „being
                    //   Placed Prone is not a turnover unless it is a player
                    //   from the active team holding the ball … e.g. skills
                    //   like Diving Tackle, Piling On and **Wrestle** count as
                    //   being Placed Prone."
                    //
                    // ⚠️ C++ engine tohle opravil UŽ 24.08.2026 jako `F11`
                    //   (`engine/src/block_handler.cpp:826-848`). PHP kopie
                    //   opravu nedostala -- TŘETÍ drift téhož druhu (vedle
                    //   Wild Animal a gaze).
                    //
                    // ⭐ ČTE SE PŘED PÁDEM, protože `handleBallOnPlayerDown`
                    //   míč upustí -- potom už by se nositel nepoznal.
                    //   (Kdyz je nositel prave utocnik, prislusnost k tymu
                    //   z toho plyne -- druha podminka byla zbytecna.)
                    $activeHeldBall
                        = $state->getBall()->getCarrierId() === $attacker->getId();

                    $events[] = GameEvent::wrestle($attacker->getId(), $defender->getId());
                    $attacker = $attacker->withState(PlayerState::PRONE);
                    $defender = $defender->withState(PlayerState::PRONE);
                    $wState = $state->withPlayer($attacker)->withPlayer($defender);
                    [$wState, $events] = $this->ballResolver->handleBallOnPlayerDown($wState, $attacker, $events);
                    $defender = $wState->getPlayer($defender->getId());
                    if ($defender !== null) {
                        [$wState, $events] = $this->ballResolver->handleBallOnPlayerDown($wState, $defender, $events);
                    }
                    // P366b: Ball & Chain „Knocked Down or Placed Prone roll immediately for injury“ (ř. 7826-7828) —
                    //   položený Wrestlem ⇒ zranění bez brnění (`InjuryResolver`, Stunned = KO). C++ totéž.
                    foreach ([$attacker->getId(), $defender?->getId()] as $polozenyId) {
                        $polozeny = $polozenyId === null ? null : $wState->getPlayer($polozenyId);
                        if ($polozeny !== null && $polozeny->hasSkill(SkillName::BallAndChain)) {
                            $zraneni = $this->injuryResolver->resolve($polozeny, $this->dice);
                            $wState = $wState->withPlayer($zraneni['player']);
                            $events = array_merge($events, $zraneni['events']);
                        }
                    }

                    if ($activeHeldBall === true) {
                        $events[] = GameEvent::turnover('Wrestle with the ball');
                        return ActionResult::turnover($wState, $events);
                    }

                    return ActionResult::success($wState, $events);
                }
                if ($attacker->hasSkill(SkillName::Block) === false) {
                    $attackerDown = true;
                }
                if ($defender->hasSkill(SkillName::Block) === false) {
                    $defenderDown = true;
                }
                break;

            case BlockDiceFace::PUSHED:
                $defenderPushed = true;
                break;

            case BlockDiceFace::DEFENDER_STUMBLES:
                $defenderPushed = true;
                // OPRAVENO 14. 12. 2026 (uživatel „bb nachystej všech 5 bodů … jako volitelné“, parita s C++ `USE_DODGE`):
                //   Dodge proti Defender Stumbles je volba obránce (ř. 8090-8092 „the Dodge skill, IF USED, affects the
                //   results rolled on the Block dice“) — dřív vždy. Kouč-člověk otázkou (`dodge_blok`), AI použije.
                $smiDodge = $defender->hasSkill(SkillName::Dodge) && $attacker->hasSkill(SkillName::Tackle) === false;
                // P377 (uživatel 15. 12.): AI Dodge nepoužije, když by vestoje zůstal na kraji v dosahu další rány.
                if ($smiDodge === false || $this->coach->volba(
                    $defender->getTeamSide(),
                    'dodge_blok',
                    [['playerId' => $defender->getId()]],
                    $this->dodgeNechaDav($state, $attacker, $defender, $isBlitz, $noFollowUp, $pastFace !== null)
                        ? null : ['playerId' => $defender->getId()],
                    true,
                    $state,
                ) === null) {
                    $defenderDown = true;
                }
                break;

            case BlockDiceFace::DEFENDER_DOWN:
                $defenderDown = true;
                $defenderPushed = true;
                break;
        }

        $currentState = $state;
        $odtlaceniPadlo = $defenderPushed;

        // Stand Firm prevents pushback (but not knockdown); Juggernaut on blitz ignores Stand Firm.
        // Zakoreneny se neodtlaci nikdy, ani Juggernautem (r. 8578-8579 "for any reason").
        // P226/P225: Stand Firm je volba (ř. 8510-8516) -- kouč-člověk, nebo AI (past na Frenzy).
        if ($defenderPushed && $this->obranceDrziPole($state, $attacker, $defender, $isBlitz, $pastFace)) {
            $defenderPushed = false;
            $events = $this->udalostStandFirm($attacker, $defender, $events);
        }

        // Handle pushback first
        if ($defenderPushed === true) {
            [$currentState, $events] = $this->resolvePushback(
                $currentState,
                $attacker,
                $defender,
                $defenderPos,
                $events,
                odlozitPoFollowUp: true,
                grabNeplati: $isBlitz, // ř. 8148 "only while making a Block Action"
                grabVolba: $grabVolba,
            );
            // Re-fetch defender (position may have changed)
            $defender = $currentState->getPlayer($defender->getId());
            if ($defender === null) {
                return ActionResult::turnover($currentState, $events);
            }
            // Za obrancem stoji jen hraci, kteri drzi pole: "neither player moves"
            //   (r. 8514-8516) -- obrance zustal, utocnik nema kam nasledovat; srazeni plati
            //   na poli, kde stal.
            if ($defender->getPosition()?->equals($defenderPos) === true) {
                $defenderPushed = false;
            }
        }

        // OPRAVENO 19.11.2026 (Stand Firm × Strip Ball, rozhodl uživatel 10.10.2026, kniha P194 (7); parita s C++
        //   `block_handler.cpp`) -- obránce, který zůstal stát na svém poli (Stand Firm, zakořenění, zaseknutý
        //   řetěz), míč nepouštěl: odtlačení se zrušilo celé i se Strip Ballem. Uživatel: „stand firm řeší jen
        //   místo — neovlivňuje ani strip ball“; ř. 8517-8521 „drop the ball in the square that they are pushed
        //   to“ = pole, kde stojí. Odraz až po follow-upu (P198), jako u odtlačeného.
        if ($odtlaceniPadlo && $defenderPushed === false && $defenderDown === false
            && $currentState->getBall()->getCarrierId() === $defender->getId()
            && self::stripBallVyrazi($attacker, $defender)
        ) {
            $events[] = GameEvent::ballStripped($defender->getId());
            $currentState = $currentState->withBall(BallState::onGround($defenderPos));
            $this->odlozene[] = ['co' => 'odraz', 'pole' => $defenderPos];
        }

        // Follow-up: attacker moves to defender's old position
        // Fend: prevents follow-up when defender is not knocked down
        // Multiple Block: no follow-up allowed
        // ⛔ P83 (30.09.2026): zakoreneny blokuje „without following-up"
        //   (`rules_bb2016.txt` r. 8580-8581). Vzor C++ `block_handler.cpp:548`.
        // OPRAVENO 14.10.2026 (P198, převod C++ 2026-08-10) -- tady bylo `&& !$defenderDown`: Fend
        //   platil jen u nesraženého obránce. Fend ř. 8113-8118: "may not follow-up blocks made
        //   against this player EVEN IF the Fend player is Knocked Down". Juggernaut na blitzu
        //   ho ruší ("may not use his Fend, Stand Firm or Wrestle"). Událost `fend` jen tehdy,
        //   když Fend opravdu zakázal follow-up (dřív i když útočník sám nenásledoval).
        $fend = $this->fendBrani($attacker, $defender, $isBlitz);
        if ($noFollowUp || $attacker->isRooted()) {
            // Skip follow-up entirely for Multiple Block / rooted attacker
        } elseif ($defenderPushed && $fend) {
            $events[] = GameEvent::fend($defender->getId());
        } elseif ($defenderPushed
            && $this->wantsFollowUp($currentState, $attacker, $attackerPos, $defenderPos, $isBlitz, $followUpChoice, $defender, $defenderDown)) {
            $events[] = GameEvent::followUp($attacker->getId(), (string) $attackerPos, (string) $defenderPos);
            $attacker = $attacker->withPosition($defenderPos);
            $currentState = $currentState->withPlayer($attacker);

            // Move ball with attacker if carried
            if ($currentState->getBall()->getCarrierId() === $attacker->getId()) {
                $currentState = $currentState->withBall(BallState::carried($defenderPos, $attacker->getId()));
            }
            // P352: odraz míče na uvolněné pole se hází až po follow-upu níž (`dokoncitOdlozene`) ⇒ útočník tam už stojí
            //   a chytá přes `resolveBounce`. Dřív se míč odrazil při odtlačení a chycení se tu dohánělo (P194/6, M9).
        }
        // P198/P352: odražení míče, dav (i v řetězu) až po follow-upu
        [$currentState, $events] = $this->dokoncitOdlozene($currentState, $events);
        $defender = $currentState->requirePlayer($defender->getId());

        // Handle defender knockdown
        if ($defenderDown && $defender->getPosition() !== null) {
            $events[] = GameEvent::playerFell($defender->getId());
            $defender = $defender->withState(PlayerState::PRONE);
            $currentState = $currentState->withPlayer($defender);

            // Armor/injury roll
            // ⭐ NORMALNI BLOK -- tady Mighty Blow PLATI. `rules_bb2016.txt`
            //   r. 8291-8293: "when an opponent is Knocked Down by this
            //   player DURING A BLOCK". Zakaz se tyka jen Stab a Chainsaw.
            // P366b: Mighty Blow, Claw, Nurgle's Rot, Piling On jen proti SOUPEŘI (Stakes na bloku nic — jen Stab, P374) (Mighty Blow ř. 8293-8295 „when an
            //   opponent is Knocked Down“) — spoluhráč jen z bloku Ball & Chain (dřív `srazitCil`, P284); sražený
            //   spoluhráč = turnover (ř. 366-367, P281).
            $souper = $defender->getTeamSide() !== $attacker->getTeamSide();
            $mightyBlow = $souper && $attacker->hasSkill(SkillName::MightyBlow);
            $hasClaw = $souper && $attacker->hasSkill(SkillName::Claw);
            $hasNurglesRot = $souper && $attacker->hasSkill(SkillName::NurglesRot);
            // P310 Piling On (ř. 8361-8371). OPRAVENO 24.11.2026 -- dřív se použil vždy (je to volba), bez týmového
            //   přehozu, bez hodu na Loner, bez kontroly „standing adjacent to the victim“ (i útočník padlý v Both Down),
            //   a místo jednoho hodu (brnění NEBO zranění) se házelo celé brnění i zranění znovu.
            $piled = false;
            $injResult = $this->injuryResolver->resolve(
                $defender,
                $this->dice,
                0,
                0,
                $hasClaw,
                $hasNurglesRot,
                $mightyBlow,
                pilingOn: ($attackerDown || $souper === false) ? null : $this->pilingOnHacek($currentState, $attacker->getId(), $defender->getId(), $noFollowUp, $hasClaw, $mightyBlow, $piled),
            );
            // Regenerace (ř. 8406-8411) v `resolve` po konečném zranění (i po přehozu Piling On); lékárník řeší
            //   ActionResolver po akci (P206). P339: dřív `regenerace: false` + vlastní `resolveRegeneration` -- tatáž
            //   cesta jako u útočníka (krok 9).
            $defender = $injResult['player'];
            $currentState = $currentState->withPlayer($defender);
            $events = array_merge($events, $injResult['events']);

            // Drop ball if carrier
            [$currentState, $events] = $this->ballResolver->handleBallOnPlayerDown($currentState, $defender, $events);

            // P310: "Then the Piling On player is Placed Prone in their own square - no Armour roll ... this does not
            //   cause a turnover unless the Piling On player is carrying the ball."
            $pilingAttacker = $piled ? $currentState->getPlayer($attacker->getId()) : null;
            if ($pilingAttacker !== null) {
                $pilingAttacker = $pilingAttacker->withState(PlayerState::PRONE);
                $currentState = $currentState->withPlayer($pilingAttacker);
                if ($currentState->getBall()->getCarrierId() === $pilingAttacker->getId()) {
                    [$currentState, $events] = $this->ballResolver->handleBallOnPlayerDown($currentState, $pilingAttacker, $events);
                    $events[] = GameEvent::turnover('Piling On player with the ball placed prone');

                    return ActionResult::turnover($currentState, $events);
                }
            }
            if ($souper === false && $attackerDown === false) {
                $events[] = GameEvent::turnover('Ball & Chain knocked down a team-mate');

                return ActionResult::turnover($currentState, $events);
            }
        }

        // Handle attacker knockdown
        if ($attackerDown === true) {
            $events[] = GameEvent::playerFell($attacker->getId());
            $freshAttacker = $currentState->getPlayer($attacker->getId());
            if ($freshAttacker !== null) {
                $freshAttacker = $freshAttacker->withState(PlayerState::PRONE);
                $currentState = $currentState->withPlayer($freshAttacker);

                // Armor/injury roll for attacker; kdo se srazi o nositele pily, ma +3
                //   (`rules_bb2016.txt` r. 8011-8013)
                //   Regenerace (ř. 8406-8411) v `resolve` -- útočníka se Piling On netýká, nic se nepřehazuje
                $injResult = $this->injuryResolver->resolve(
                    $freshAttacker,
                    $this->dice,
                    $defender->hasSkill(SkillName::Chainsaw) ? InjuryResolver::CHAINSAW_ARMOUR_BONUS : 0,
                );
                $freshAttacker = $injResult['player'];
                $currentState = $currentState->withPlayer($freshAttacker);
                $events = array_merge($events, $injResult['events']);

                // Drop ball if carrier
                [$currentState, $events] = $this->ballResolver->handleBallOnPlayerDown($currentState, $freshAttacker, $events);
            }

            // Turnover
            $events[] = GameEvent::turnover('Attacker knocked down');
            return ActionResult::turnover($currentState, $events);
        }

        return ActionResult::success($currentState, $events);
    }

    /**
     * Odtlaceni po bloku -- jedine misto pro vsechna odtlaceni vc. retezu
     * (`rules_bb2016.txt` r. 635-653). Verejne i pro Ball & Chain, jehoz
     * odtlaceni jsou bezna odtlaceni (r. 7840-7847).
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    public function resolvePushback(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        Position $defenderOriginalPos,
        array $events,
        bool $odlozitPoFollowUp,
        bool $grabNeplati,
        Position|false|null $grabVolba = null,
    ): array {
        $attackerPos = $attacker->getPosition();
        if ($attackerPos === null) {
            return [$state, $events];
        }

        $this->odlozitPoFollowUp = $odlozitPoFollowUp;
        $this->odlozene = [];
        try {
            // Grab jen u přímo blokovaného (ř. 8146-8150); řetěz níž dostane prázdnou nabídku
            $grabNabidka = $this->grabSquares($state, $attacker, $defender, $grabNeplati);

            return $this->odtlacit($state, $attackerPos, $defender, $defenderOriginalPos, $attacker->getTeamSide(), $attacker, $events, $grabNabidka, $grabVolba);
        } finally {
            $this->odlozitPoFollowUp = false;
        }
    }

    /**
     * P198 (14.10.2026), převod C++ P194 (6) + review P208; P352 i řetěz: co odtlačení odložilo za follow-up
     * (ř. 609-610 "before any other dice rolls"), v pořadí vzniku -- odraz míče (Strip Ball, odtlačený na volný míč),
     * vhazování a zranění v davu. Hráči v davu už na hřišti nejsou.
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function dokoncitOdlozene(GameState $state, array $events): array
    {
        $odlozene = $this->odlozene;
        $this->odlozene = [];
        foreach ($odlozene as $o) {
            if ($o['co'] === 'odraz') {
                $bounce = $this->ballResolver->resolveBounce($state, $o['pole']);
                $state = $bounce['state'];
                $events = array_merge($events, $bounce['events']);
            } else {
                if ($o['hadBall'] === true) {
                    [$state, $events] = $this->throwInFromCrowd($state, $o['kde'], $o['odkud'], $events);
                }
                $injResult = $this->injuryResolver->resolveCrowdSurf($state->requirePlayer($o['kdo']), $this->dice);
                $state = $state->withPlayer($injResult['player']);
                $events = array_merge($events, $injResult['events']);
            }
        }

        return [$state, $events];
    }

    /**
     * Jadro odtlaceni. Sekundarni odtlaceni v retezu je "treated exactly like
     * a normal push back as if the second player had been blocked by the first"
     * (r. 644-646), proto se vola rekurzivne tataz funkce.
     * - pole: volne na hristi > dav (vybira tym na tahu) > obsazene = retez (r. 639-651);
     *   kdyz zadne z nich neni (za hracem jen ti, kdo drzi pole, a zadne pole mimo hriste),
     *   nehybe se nikdo (r. 8514-8516) -- stav i udalosti se vraci beze zmeny;
     * - smer voli tym na tahu, ledaze ma odtlaceny Side Step -- i v retezu (FAQ); ten
     *   voli z VSECH volnych sousednich poli (r. 8474-8478), bez volneho pole neplati;
     * - Grab a Strip Ball patri blokujicimu, plati jen u PRVNIHO odtlaceni
     *   (`$utocnik` je pak null); Grab nesmi zrusit Side Step v retezu (FAQ).
     * - nosic odtlaceny v retezu mic DRZI (neni sraženy).
     *
     * @param list<GameEvent> $events
     * @param list<Position> $grabNabidka pole, kam smí Grab útočníka odtlačit (`grabSquares`); v řetězu prázdná
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function odtlacit(
        GameState $state,
        Position $odkud,
        MatchPlayerDTO $kdo,
        Position $kde,
        TeamSide $blockingSide,
        ?MatchPlayerDTO $utocnik,
        array $events,
        array $grabNabidka,
        Position|false|null $grabVolba,
    ): array {
        $emptySquares = [];
        $occupiedSquares = [];
        $offPitchAvailable = false;
        foreach (self::getPushbackSquares($odkud, $kde) as $pos) {
            if ($pos->isOnPitch() === false) {
                $offPitchAvailable = true;
                continue;
            }
            $occupant = $state->getPlayerAtPosition($pos);
            if ($occupant === null) {
                $emptySquares[] = $pos;
            } else {
                $occupiedSquares[] = ['pos' => $pos, 'player' => $occupant];
            }
        }

        $zonySoupere = fn(Position $p): int => $this->tzCalc->countTacklezones($state, $p, $kdo->getTeamSide());
        $pushTo = null;
        $retez = false;
        $doDavu = false;
        // "Grab and Side Step will cancel each other out and the standard pushback rules
        //   apply" (r. 8151-8153) -- ma-li blokujici Grab, Side Step odtlaceneho neplati.
        $maGrab = $this->maGrab($utocnik);
        $maSideStep = $this->maSideStep($kdo);
        // OPRAVENO 20.10.2026 (P192, parita) -- Grab platil i v blitzu. Pravidla ř. 8148: "only
        //   while making a Block Action"; Side Step ale ruší i v blitzu (ř. 8151, `$maGrab` výš).
        //   Predikát Grabu je `grabSquares` (sdílí ho otázka kouče); nabídku spočítá `resolvePushback` (P339:
        //   dřív tu s výchozím `grabNeplati = false` i pro řetěz, kde Grab není -- útočník null).
        // OPRAVENO 08.10.2026 (audit parity, nález 11) -- Side Step tu vybíral jen ze tří
        //   polí odtlačení, a když volné nebylo, šel rovnou do řetězu (i tam, kde podle
        //   běžného pořadí patří hráč do davu). Pravidla ř. 8474-8478: "the coach may choose
        //   to move the player to any adjacent square, not just the three squares shown on
        //   the Push Back diagram. Note that the player may not use this skill if there are
        //   no open squares on the pitch adjacent to this player." Bez volného sousedního
        //   pole tedy skill neplatí a rozhoduje běžné pořadí níž (volné pole > dav > řetěz).
        $sideStepSquares = [];
        if ($maSideStep && $maGrab === false) {
            // tři pole odtlačení napřed: při shodě zón zůstává hráč "od útočníka"
            $sideStepSquares = $emptySquares;
            foreach ($kde->getAdjacentPositions() as $pos) {
                if ($state->getPlayerAtPosition($pos) === null && array_any($sideStepSquares, static fn(Position $q): bool => $q->equals($pos)) === false) {
                    $sideStepSquares[] = $pos;
                }
            }
        }
        // OPRAVENO 20.10.2026 (P192, parita s C++) -- Grab vybíral jen ze tří polí diagramu
        //   a při obsazených řetězil. Pravidla ř. 8149-8150: "he may choose ANY EMPTY SQUARE
        //   ADJACENT TO HIS OPPONENT"; ř. 8153-8154: bez volného sousedního pole neplatí (běžné
        //   pořadí níž). Je to volba (ř. 8149 "may"; uživatel 10.10. "může grab nevyužít pro
        //   vysurfování"): vede-li běžné odtlačení do davu, útočník ho nepoužije.
        // P224: kouč-člověk už odpověděl (`grabVolba`): ne ⇒ běžné odtlačení, ano ⇒ jím zvolené pole
        //   (nabídnuté otázkou). Nezávisí na tom, vede-li běžné odtlačení do davu -- to je právě
        //   důvod, proč Grab zvolit.
        $grabSquares = [];
        if ($grabNabidka !== [] && $grabVolba instanceof Position) {
            $grabSquares = [$grabVolba];
        } elseif ($grabNabidka !== [] && $grabVolba === null && ($emptySquares === [] && $offPitchAvailable) === false) {
            $grabSquares = $grabNabidka;
        }
        // nejhorsi volne pole pro odtlaceneho: nejvic zon, pak bliz k lajne
        $nejhorsiPrvni = function (Position $a, Position $b) use ($zonySoupere): int {
            $tzA = $zonySoupere($a);
            $tzB = $zonySoupere($b);
            if ($tzA !== $tzB) {
                return $tzB <=> $tzA;
            }
            return min($a->getY(), 14 - $a->getY()) <=> min($b->getY(), 14 - $b->getY());
        };
        if ($grabSquares !== []) {
            usort($grabSquares, $nejhorsiPrvni);
            $pushTo = $grabSquares[0];
        } elseif ($sideStepSquares !== [] && ($sideStepPole = $this->sideStepPole($state, $kdo, $sideStepSquares, $zonySoupere)) !== false) {
            $pushTo = $sideStepPole;
        } elseif ($emptySquares !== []) {
            // OPRAVENO 08.10.2026 (audit parity, nález 3a) -- před touhle větví stálo
            //   `elseif ($offPitchAvailable)` ("dav má přednost"): bylo-li kterékoli ze tří
            //   polí mimo hřiště, šel hráč do davu, i když vedle bylo volné pole. Pravidla
            //   ř. 639: "must be pushed back into an empty square if possible"; ř. 650-651:
            //   do davu jen "if there are no eligible empty squares on the pitch".
            usort($emptySquares, $nejhorsiPrvni);
            $pushTo = $emptySquares[0];
        } elseif ($offPitchAvailable === true) {
            // Zadne volne pole na hristi a jedno z poli je mimo ⇒ dav (r. 650-651), ne retez
            $doDavu = true;
        } else {
            $retez = true;
        }

        // Retez: nejdriv uvolnit pole tatazi funkci. Koho v retezu odtlacit nejde (za nim
        //   jen hraci, kteri drzi pole), ten pole neuvolni -- zkusi se dalsi obsazene pole.
        if ($retez === true) {
            foreach ($occupiedSquares as $obsazene) {
                // Kdo drzi pole (zakoreneny, Stand Firm soupere), neni cil odtlaceni. P226: kouce-cloveka
                //   se pta az tady -- jen kdyz retez na jeho hrace opravdu dojde (C++ `pushOne`).
                if ($this->drziPole($obsazene['player'], $blockingSide) === true) {
                    continue;
                }
                [$poRetezu, $udalostiRetezu] = $this->odtlacit($state, $kde, $obsazene['player'], $obsazene['pos'], $blockingSide, null, $events, [], null);
                if ($poRetezu->getPlayerAtPosition($obsazene['pos']) === null) {
                    $state = $poRetezu;
                    $events = $udalostiRetezu;
                    $pushTo = $obsazene['pos'];
                    break;
                }
            }
        }

        // OPRAVENO 09.10.2026 (review P186, M3) -- tady stalo `if ($pushTo === null)` = dav,
        //   at uz pole mimo hriste k dispozici bylo, nebo ne: kdyz vsechna tri pole drzeli
        //   hraci se Stand Firm / zakoreneni, skoncil odtlaceny v davu i UPROSTRED hriste.
        //   Pravidla r. 8514-8516: "If a player is pushed back into a player with using
        //   Stand Firm then neither player moves."; do davu jen pres okraj (r. 650-651).
        if ($pushTo === null && $doDavu === false) {
            return [$state, $events];
        }

        if ($pushTo === null) {
            // Dav (r. 650-663): zraneni bez brneni, nosice vhazuje dav od jeho posledniho pole
            $events[] = $utocnik !== null
                ? GameEvent::crowdSurf($kdo->getId())
                : GameEvent::chainPush($kdo->getId(), (string) $kde, 'off-pitch');
            if ($utocnik === null) {
                $events[] = GameEvent::crowdSurf($kdo->getId());
            }
            $hadBall = $state->getBall()->getCarrierId() === $kdo->getId();
            $kdo = $kdo->withPosition(null);
            $state = $state->withPlayer($kdo);
            // P352: i hráč v řetězu (dřív jen přímý obránce); nanečisto se odkládá vždy ⇒ bez kostek (P225).
            //   Bez odkládání (Ball & Chain …) se vyhodnotí hned -- týmž `dokoncitOdlozene`.
            $this->odlozene[] = ['co' => 'dav', 'kde' => $kde, 'odkud' => $odkud, 'hadBall' => $hadBall, 'kdo' => $kdo->getId()];
            if ($hadBall === true) {
                $state = $state->withBall(BallState::onGround($kde));   // nosič je v davu, míč čeká na vhazování
            }

            return $this->odlozitPoFollowUp === true ? [$state, $events] : $this->dokoncitOdlozene($state, $events);
        }

        $events[] = $utocnik !== null
            ? GameEvent::playerPushed($kdo->getId(), (string) $kde, (string) $pushTo)
            : GameEvent::chainPush($kdo->getId(), (string) $kde, (string) $pushTo);
        $kdo = $kdo->withPosition($pushTo);
        $state = $state->withPlayer($kdo);

        // Odtlaceny nosic mic drzi -- jen Strip Ball blokujiciho mu ho vyrazi
        // OPRAVENO 08.10.2026 (audit parity, nález 10) -- Sure Hands se tu nekontrolovalo.
        //   Pravidla ř. 8545-8546: "the Strip Ball skill will not work against a player
        //   with this skill" (totéž ř. 973-976).
        if ($state->getBall()->getCarrierId() === $kdo->getId()) {
            if ($utocnik !== null && self::stripBallVyrazi($utocnik, $kdo)) {
                $events[] = GameEvent::ballStripped($kdo->getId());
                $state = $state->withBall(BallState::onGround($pushTo));
                if ($this->odlozitPoFollowUp === true) {   // i nanečisto: `odtlacitNanecisto` odkládá vždy
                    $this->odlozene[] = ['co' => 'odraz', 'pole' => $pushTo];

                    return [$state, $events];
                }
                $bounceResult = $this->ballResolver->resolveBounce($state, $pushTo);
                $events = array_merge($events, $bounceResult['events']);
                $state = $bounceResult['state'];
            } else {
                $state = $state->withBall(BallState::carried($pushTo, $kdo->getId()));
            }
        } else {
            // Odtlacen (i v retezu) na pole s volnym micem: mic odskoci, neni to turnover
            //   (r. 441-444, 640-641) -- viz `bounceLooseBallUnderPlayer`.
            // P352: odraz až po follow-upu (ř. 609-610), i v řetězu; nanečisto se odkládá vždy ⇒ bez kostek
            if ($this->odlozitPoFollowUp === false) {
                [$state, $events] = $this->ballResolver->bounceLooseBallUnderPlayer($state, $pushTo, $events);
            } elseif ($state->getBall()->isHeld() === false && $state->getBall()->getPosition()?->equals($pushTo) === true) {
                $this->odlozene[] = ['co' => 'odraz', 'pole' => $pushTo];
            }
        }

        return [$state, $events];
    }

    /**
     * Nosic vytlaceny do davu: dav vhazuje mic od jeho posledniho pole (r. 659-663).
     * Strana sablony = pole za nim ve smeru odstrceni (jako C++ `pushOffPitchExit`).
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function throwInFromCrowd(GameState $state, Position $lastSquare, Position $pusherPos, array $events): array
    {
        $exit = new Position(
            $lastSquare->getX() + ($lastSquare->getX() <=> $pusherPos->getX()),
            $lastSquare->getY() + ($lastSquare->getY() <=> $pusherPos->getY()),
        );
        $state = $state->withBall(BallState::onGround($lastSquare));
        $throwIn = $this->ballResolver->resolveThrowIn($state, $lastSquare, $exit);

        return [$throwIn['state'], array_merge($events, $throwIn['events'])];
    }

    /**
     * Get valid pushback squares (away from attacker).
     *
     * @return list<Position>
     */
    private static function getPushbackSquares(Position $attackerPos, Position $defenderPos): array
    {
        $dx = $defenderPos->getX() - $attackerPos->getX();
        $dy = $defenderPos->getY() - $attackerPos->getY();

        // Směr −1 / 0 / 1 (P339: dřív `$dx === 0 ? 0 : ($dx > 0 ? 1 : -1)` — větev `> 0` / `>= 0` se nelišila)
        $ndx = $dx <=> 0;
        $ndy = $dy <=> 0;

        $squares = [];

        // Direct push (primary direction)
        $squares[] = new Position($defenderPos->getX() + $ndx, $defenderPos->getY() + $ndy);

        // Two diagonal alternatives
        if ($ndx === 0) {
            // Vertical push - diagonals are left and right
            $squares[] = new Position($defenderPos->getX() - 1, $defenderPos->getY() + $ndy);
            $squares[] = new Position($defenderPos->getX() + 1, $defenderPos->getY() + $ndy);
        } elseif ($ndy === 0) {
            // Horizontal push - diagonals are up and down
            $squares[] = new Position($defenderPos->getX() + $ndx, $defenderPos->getY() - 1);
            $squares[] = new Position($defenderPos->getX() + $ndx, $defenderPos->getY() + 1);
        } else {
            // Diagonal push - alternatives are the two adjacent directions
            $squares[] = new Position($defenderPos->getX() + $ndx, $defenderPos->getY());
            $squares[] = new Position($defenderPos->getX(), $defenderPos->getY() + $ndy);
        }

        return $squares;
    }

    /**
     * Find the best dump-off target: closest friendly teammate adjacent to the ball carrier.
     */
    /**
     * Dump-Off (ř. 8093-8103): nosič, na kterého jde blok, hodí před ním rychlou přihrávku; „neither team's turn ends“.
     * Není to akce Pass ⇒ nezávisí na tom, jestli jeho tým přihrával. OPRAVENO 9.12.2026 (P339, mutační test) -- obě
     * kopie (blok, Multiple Block) chtěly `isPassUsedThisTurn() === false` týmu obránce, a ten příznak je z jeho
     * minulého tahu (nuluje se až na začátku vlastního) ⇒ kdo ve svém tahu přihrával, v soupeřově Dump-Off neměl.
     * C++ protějšek `resolveDumpOff` (pass_handler.cpp, P375 — dřív P311 „C++ Dump-Off nemá“).
     *
     * @param list<GameEvent> $events
     * @return array{0: GameState, 1: list<GameEvent>}
     */
    private function dumpOff(GameState $state, MatchPlayerDTO $defender, int $utocnikId, array $events, int $silaUtocnika, int $silaObrance): array
    {
        if ($defender->hasSkill(SkillName::DumpOff) === false || $state->getBall()->getCarrierId() !== $defender->getId()) {
            return [$state, $events];
        }
        // OPRAVENO 14. 12. 2026 (P375, uživatel „bb nachystej všech 5 bodů … jako volitelné“; P311 20. 11.): Dump-Off je
        //   volba („This skill ALLOWS the player to make a Quick Pass“, ř. 8093-8095) — dřív vždy na prvního spoluhráče
        //   v dosahu. Kouč nosiče volí komu, nebo nic (`dump_off`); AI hází, jen když je riziko přihrávky menší než
        //   riziko, že ho blok srazí (uživatel 20. 11.: „Dump-Off se používá, když … následný pass je méně rizikový“).
        $kandidati = $this->dumpOffKandidati($state, $defender);
        if ($kandidati === []) {
            return [$state, $events];
        }
        $ai = $this->dumpOffAi($state, $defender, $state->requirePlayer($utocnikId), $kandidati, $silaUtocnika, $silaObrance);
        $nabidka = array_map(static fn(MatchPlayerDTO $p): array => ['playerId' => $p->getId()], $kandidati);
        $volba = $this->coach->volba($defender->getTeamSide(), 'dump_off', $nabidka, $ai === null ? null : ['playerId' => $ai->getId()], true, $state);
        if ($volba === null) {
            return [$state, $events];
        }
        $r = $this->passResolver->resolveDumpOff($state, $defender, $state->requirePlayer($volba['playerId'])->requirePosition(), $utocnikId);

        return [$r['state'], array_merge($events, $r['events'])];
    }

    /**
     * Komu smí nosič Dump-Off hodit: stojící spoluhráči v dosahu rychlé přihrávky (ř. 8094 „make a Quick Pass“).
     *
     * @return list<MatchPlayerDTO>
     */
    private function dumpOffKandidati(GameState $state, MatchPlayerDTO $carrier): array
    {
        $carrierPos = $carrier->requirePosition();

        return array_values(array_filter(
            $state->getPlayersOnPitch($carrier->getTeamSide()),
            static function (MatchPlayerDTO $p) use ($carrier, $carrierPos): bool {
                $pos = $p->requirePosition();

                return $p->getId() !== $carrier->getId() && $p->getState() === PlayerState::STANDING
                    && PassRange::fromOffset($pos->getX() - $carrierPos->getX(), $pos->getY() - $carrierPos->getY()) === PassRange::QUICK_PASS;
            },
        ));
    }

    /**
     * Volba AI pro Dump-Off: spoluhráč s nejvyšší šancí přesné přihrávky × chycení, ale jen když je riziko neúspěchu
     * přihrávky menší než šance, že blok nosiče srazí nebo mu vezme míč (kostky bloku podle síly; srážejí Defender Down,
     * Defender Stumbles bez Dodge nebo proti Tackle, Both Down bez Block, Pushed se Strip Ball útočníka). Jinak null.
     *
     * @param list<MatchPlayerDTO> $kandidati
     */
    private function dumpOffAi(GameState $state, MatchPlayerDTO $nosic, MatchPlayerDTO $utocnik, array $kandidati, int $silaUtocnika, int $silaObrance): ?MatchPlayerDTO
    {
        [$att, $def] = $this->blockStrengths($state, $utocnik, $nosic, $silaUtocnika, $silaObrance, dauntless: false);
        $kostky = $this->strCalc->getBlockDiceInfo($att, $def);
        $padaStran = 1 + (($nosic->hasSkill(SkillName::Dodge) === false || $utocnik->hasSkill(SkillName::Tackle)) ? 1 : 0)
            + ($nosic->hasSkill(SkillName::Block) ? 0 : 1)
            + (self::stripBallVyrazi($utocnik, $nosic) ? 2 : 0);
        $q = $padaStran / 6;
        $ztrataBlokem = $kostky['attackerChooses'] ? 1 - (1 - $q) ** $kostky['count'] : $q ** $kostky['count'];

        $presnost = (7 - $this->passResolver->getAccuracyTarget($state, $nosic, PassRange::QUICK_PASS)) / 6;
        $nej = null;
        $nejSance = -1.0;
        foreach ($kandidati as $p) {
            // přesná přihrávka: chytání +1 (ř. 891) přes `$modifier`, `accuratePass` přidá Diving Catch
            $sance = $presnost * (7 - BallResolver::cilChyceni($this->tzCalc, $state, $p, 1, accuratePass: true)) / 6;
            if ($sance > $nejSance) {
                $nej = $p;
                $nejSance = $sance;
            }
        }

        return 1 - $nejSance < $ztrataBlokem ? $nej : null;
    }

    /**
     * Hod kostkami bloku (počet podle síly ř. 628-632; převod D6 → strana kostky text pravidel nemá — kostky bloku mají
     * strany 1× útočník dole, 1× oba dole, 2× odtlačení, 1× obránce klopýtne, 1× obránce dole) — jedno místo i pro blok
     * Ball & Chain (12. 12. 2026, dřív kopie).
     *
     * @return list<BlockDiceFace>
     */
    public function rollBlockDice(int $count): array
    {
        $faces = [];
        for ($i = 0; $i < $count; $i++) {
            $faces[] = $this->rollBlockDie();
        }
        return $faces;
    }

    private function rollBlockDie(): BlockDiceFace
    {
        $roll = $this->dice->rollD6();
        return match ($roll) {
            1 => BlockDiceFace::ATTACKER_DOWN,
            2 => BlockDiceFace::BOTH_DOWN,
            3, 4 => BlockDiceFace::PUSHED,
            5 => BlockDiceFace::DEFENDER_STUMBLES,
            default => BlockDiceFace::DEFENDER_DOWN,
        };
    }

    /**
     * Kostka bloku, kterou zvolí kouč strany, jež vybírá (`rules_bb2016.txt` ř. 633-634: "The coach of the stronger
     * player picks which block dice is used"): kouč-člověk otázkou (`Coach::blockDie`, akce se po odpovědi přehraje),
     * AI `$navrh`. Jediné místo podmínky „ptát se kouče na kostku?“ (blok v tahu AI, Multiple Block, Ball & Chain).
     * Ptá se jen proti AI: hraje-li člověk za obě strany (hot-seat), server kouče nerozliší (P308 odkládá) — volí
     * útočník u dialogu, resp. engine. Útočníka-člověka jen na jeho tahu s dialogy (`interaktivniTah`); blok, který
     * server vyhodnocuje sám (`autoResolvePendingBlock`), je blok AI.
     *
     * @param list<BlockDiceFace> $faces
     * @return int index v `$faces`
     */
    public function kostkaKouce(
        GameState $state,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        array $faces,
        bool $attackerChooses,
        int $navrh,
        bool $isFrenzy = false,
    ): int {
        $clovekUtoci = $this->coach->decides($attacker->getTeamSide());
        $clovekBrani = $this->coach->decides($defender->getTeamSide());
        $ptat = $attackerChooses ? ($clovekUtoci && $clovekBrani === false && $this->interaktivniTah) : ($clovekBrani && $clovekUtoci === false);

        return $ptat ? $this->coach->blockDie($attacker->getId(), $defender->getId(), $faces, $isFrenzy, $attackerChooses, $state) : $navrh;
    }

    /**
     * Auto-choose the best block die face (index v `$faces`).
     *
     * @param list<BlockDiceFace> $faces
     */
    private function autoChooseBlockDie(
        array $faces,
        bool $attackerChooses,
        MatchPlayerDTO $attacker,
        MatchPlayerDTO $defender,
        bool $isBlitz,
        ?GameState $state = null,
    ): int {
        // P366b: blok Ball & Chain na spoluhráče — kouč obou bere, co nejméně ublíží (rozhodnutí uživatele 25. 9.; dřív
        //   `BallAndChainHandler::vyberStranu`). Běžný blok na spoluhráče nejde.
        if ($attacker->getTeamSide() === $defender->getTeamSide()) {
            foreach ([BlockDiceFace::PUSHED, BlockDiceFace::DEFENDER_STUMBLES, BlockDiceFace::BOTH_DOWN, BlockDiceFace::ATTACKER_DOWN, BlockDiceFace::DEFENDER_DOWN] as $mirna) {
                $i = array_search($mirna, $faces, true);
                if ($i !== false) {
                    return $i;
                }
            }
        }
        $scored = [];
        foreach ($faces as $i => $face) {
            $scored[] = [$i, $this->scoreBlockFace($face, $attacker, $defender, $isBlitz, $state)];
        }

        // Attacker wants highest score, defender wants lowest
        usort(
            $scored,
            fn(array $a, array $b) => $attackerChooses
            ? $b[1] <=> $a[1]
            : $a[1] <=> $b[1],
        );

        return $scored[0][0];
    }

    /**
     * Použije některý z dvojice Wrestle na výsledek Both Down? (`rules_bb2016.txt`
     * ř. 8671-8678: "may use", ř. 1820: "Skill use is not mandatory".)
     * Kouč-člověk volí otázkou (P312), AI podle pravidla (vzor C++ `block_handler.cpp`):
     * - útočník bez Blocku by padl sám (turnover) ⇒ Wrestle vždy; s Blockem jen když je co
     *   získat (soupeř má Block, takže by se nestalo nic) a sám míč nenese -- položený nosič
     *   týmu na tahu je turnover (ř. 8677-8678). OPRAVENO 23.11.2026 (P322): dřív i proti nosiči
     *   BEZ Blocku, kterého běžný Both Down srazí sám (útočník s Blockem stojí);
     * - obránce bez Blocku padá tak jako tak ⇒ Wrestle (padne i útočník a nehází se na
     *   brnění); s Blockem by zůstal stát a útočník bez Blocku padl ⇒ Wrestle jen na
     *   nosiče míče, kterého Block drží na nohou (jeho položení je turnover).
     */
    private function wrestleUsed(GameState $state, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz): bool
    {
        $carrierId = $state->getBall()->getCarrierId();
        $attHasBall = $carrierId === $attacker->getId();
        $attHasBlock = $attacker->hasSkill(SkillName::Block);
        $defHasBlock = $defender->hasSkill(SkillName::Block);

        // ROZHODL UZIVATEL 16.10.2026: obrance s Wrestle ho pouzije, ma-li utocnik Block (jinak by
        //   Both Down ustal); ma-li Block obrance a utocnik ne, Wrestle nevoli (utocnik pada sam).
        //   Drive jen proti nosici s Blockem. Tataz podminka v C++ (`block_handler.cpp`).
        // P312 (uživatel 20.11.: „ano“): kouč-člověk volí sám (`Coach::wrestle`), AI podle pravidel výš. Pořadí jako
        //   C++ (`USE_WRESTLE`): napřed obránce, útočníka se ptá, jen když Wrestle obránce už oba nepoložil.
        $defWants = self::obranceSmiWrestle($attacker, $defender, $isBlitz)
            && $this->coach->wrestle($defender->getTeamSide(), $defender->getId(), $attacker->getId(), $defHasBlock === false || $attHasBlock, $state);

        return $defWants || ($attacker->hasSkill(SkillName::Wrestle)
            && $this->coach->wrestle($attacker->getTeamSide(), $attacker->getId(), $defender->getId(), $attHasBlock === false || ($attHasBall === false && $defHasBlock), $state));
    }

    /**
     * Wrestle obránce Juggernaut v blitzu ruší (ř. 8192-8194 "opposing players may not use their Fend, Stand Firm or
     * Wrestle skills against blocks"). P309: dřív tu podmínka chyběla -- nevadilo to, dokud Juggernaut převáděl Both
     * Down vždy (sem se nedošlo); C++ `defenderWouldWrestle`.
     */
    private static function obranceSmiWrestle(MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz): bool
    {
        return $defender->hasSkill(SkillName::Wrestle) && ($isBlitz && $attacker->hasSkill(SkillName::Juggernaut)) === false;
    }

    /**
     * P310 Piling On: háček pro `InjuryResolver::resolve` — kouč-člověk otázkou (`Coach::pilingOn`), AI
     * `PilingOn::aiPouzit`. Přehoz se spotřebuje i při neúspěšném Loneru (4+), útočník pak stojí a nic se nepřehodí.
     * `$piled` = přehoz platí ⇒ útočníka položí volající. Stav s utraceným přehozem jde do `$state` (odkazem).
     *
     * @return \Closure(bool, int): array{bool, list<GameEvent>}
     */
    private function pilingOnHacek(GameState &$state, int $attackerId, int $defenderId, bool $multipleBlock, bool $claw, bool $mightyBlow, bool &$piled): \Closure
    {
        return function (bool $brneni, int $injuryMod) use (&$state, $attackerId, $defenderId, $multipleBlock, $claw, $mightyBlow, &$piled): array {
            $att = $state->requirePlayer($attackerId);
            $def = $state->requirePlayer($defenderId);
            if (PilingOn::smi($state, $att, $def) === false) {
                return [false, []];
            }
            $ai = PilingOn::aiPouzit($state, $att, $def, $brneni, $mightyBlow, $claw, $injuryMod, $multipleBlock);
            if ($this->coach->pilingOn($att->getTeamSide(), $attackerId, $defenderId, $brneni, $ai, $state) === false) {
                return [false, []];
            }
            $udalosti = [GameEvent::pilingOn($attackerId, $brneni ? 'armour' : 'injury')];
            $r = ThrowReroll::teamReroll($this->dice, $state, $att, $att->getTeamSide(), $udalosti);
            $state = $r['state'];
            $piled = $r['ok'];

            return [$r['ok'], $udalosti];
        };
    }

    /**
     * P309 (uživatel 20.11.2026): volba AI u Juggernautu na jednom místě (C++ `aiJuggernautFace`). Both Down v blitzu
     * smí brát jako Pushed (ř. 8191-8195 "may choose"); AI ho nechá, má-li útočník Block a obránce ne (srazí jen
     * obránce, jeho Wrestle je zrušen), jinak převede. Vrací stěnu, jak ji AI vyhodnotí. Surf odtlačení počítá
     * `odtlacitNanecisto` (uvnitř odtlačení ne — nanečisto se vždy odkládá).
     */
    private function aiJuggernautFace(BlockDiceFace $face, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz, ?GameState $state = null): BlockDiceFace
    {
        return self::aiJuggernautStena($face, $attacker, $defender, $isBlitz, $state, fn(GameState $s): ?bool => $this->odlozitPoFollowUp
            ? null
            : $this->odtlacitNanecisto($s, $attacker, $defender, true, null, null)->getPlayer($defender->getId())?->getPosition() === null);
    }

    /**
     * Volba AI u Juggernautu (`aiJuggernautFace`) bez instance: `$doDavu` řekne, zda odtlačení pošle obránce do davu
     * (`null` = nepočítat). P379c: sdílí ji odhad šance srazit pro kouče AI (`sanceSrazitNeboVyrazit`).
     *
     * @param \Closure(GameState): ?bool $doDavu
     */
    public static function aiJuggernautStena(BlockDiceFace $face, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz, ?GameState $state, \Closure $doDavu): BlockDiceFace
    {
        if ($face !== BlockDiceFace::BOTH_DOWN || $isBlitz === false || $attacker->hasSkill(SkillName::Juggernaut) === false) {
            return $face;
        }
        if ($attacker->hasSkill(SkillName::Block) && $defender->hasSkill(SkillName::Block) === false) {
            return BlockDiceFace::BOTH_DOWN;
        }
        if ($attacker->hasSkill(SkillName::Wrestle) && self::juggernautWrestleNechaBothDown($state, $attacker, $defender, $doDavu)) {
            return BlockDiceFace::BOTH_DOWN;
        }

        return BlockDiceFace::PUSHED;
    }

    /**
     * P323 (uživatel 23.11.2026: „sedí, neber v úvahu kdo vstane dříve“): útočník s Wrestle, kterému by Both Down sám
     * nic nedal, volí mezi Pushed (Juggernaut) a Wrestle (oba leží, bez brnění): 1) odtlačení by obránce poslalo do
     * davu ⇒ Pushed; 2) obránce nese míč ⇒ Wrestle; 3) jinak Wrestle, jen je-li obránce rychlejší (vyšší MA).
     * Útočník s míčem vždy Pushed. Bez stavu se surf a míč nepočítají, surf ani když `$doDavu` vrátí `null` (uvnitř
     * odtlačení). C++ juggernautWrestleKeepsBothDown.
     *
     * @param \Closure(GameState): ?bool $doDavu
     */
    private static function juggernautWrestleNechaBothDown(?GameState $state, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, \Closure $doDavu): bool
    {
        if ($state !== null) {
            $nosic = $state->getBall()->getCarrierId();
            if ($nosic === $attacker->getId()) {
                return false;
            }
            if ($doDavu($state) === true) {
                return false;   // surf
            }
            if ($nosic === $defender->getId()) {
                return true;
            }
        }

        return $defender->getStats()->getMovement() > $attacker->getStats()->getMovement();
    }

    /**
     * `$isBlitz`: stěna se oceňuje tak, jak se vyhodnotí (P309: Both Down s Juggernautem podle `aiJuggernautFace`).
     *
     * OPRAVENO 24.11.2026 (audit parity „ocenění Both Down PHP 90 × C++ 8“) -- pořadí stěn teď jako C++ `scoreFace`
     *   (×10): dřív PHP bralo Both Down útočníka s Blockem proti obránci bez Blocku (90) před Defender Stumbles (80)
     *   — C++ naopak (srazit A odtlačit je víc než srazit na místě) — a Wrestle útočníka s Blockem vůbec neznalo
     *   (Both Down 20 < Pushed 30, C++ 7 > 5: prolomení zdi proti Blocku). Wrestle útočníka jako C++ ve zdi (bez
     *   míče), obránce jako resolver (`wrestleUsed`).
     */
    private function scoreBlockFace(BlockDiceFace $face, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz, ?GameState $state = null): int
    {
        $face = $this->aiJuggernautFace($face, $attacker, $defender, $isBlitz, $state);
        $attBlock = $attacker->hasSkill(SkillName::Block);
        $defBlock = $defender->hasSkill(SkillName::Block);
        $attWrestle = $attacker->hasSkill(SkillName::Wrestle) && ($attBlock === false || $defBlock);
        $defWrestle = self::obranceSmiWrestle($attacker, $defender, $isBlitz) && ($defBlock === false || $attBlock);

        return match ($face) {
            BlockDiceFace::DEFENDER_DOWN => 100,
            BlockDiceFace::DEFENDER_STUMBLES => ($defender->hasSkill(SkillName::Dodge) && $attacker->hasSkill(SkillName::Tackle) === false) ? 50 : 90,
            BlockDiceFace::PUSHED => 50,
            BlockDiceFace::BOTH_DOWN => match (true) {
                $attWrestle => $defBlock ? 70 : 60,   // obránce složen, útočník leží taky
                $defWrestle => 10,                    // obránce nás položí taky
                $attBlock && $defBlock === false => 80,        // padne jen obránce
                $attBlock && $defBlock => 40,         // nestane se nic
                $defBlock => 10,                      // padne jen útočník
                default => 30,                        // padnou oba
            },
            BlockDiceFace::ATTACKER_DOWN => 0,
        };
    }

    /**
     * P328: chce AI přehodit (C++ `wantsReroll`): špatná kostka (lebka, Both Down útočníka bez Blocku — jako
     * `spatnaKostka`), nebo na soupeřova nosiče výsledek, který ho nesrazí ani mu nevezme míč (C++
     * `blockFaceDownsOrStrips`): Stumbles proti Dodge bez Tackle, Pushed, Both Down proti Blocku — leda Strip Ball
     * (Stumbles, Pushed) nebo Wrestle kohokoli (Both Down). Útočník tu míč nenese (nese ho obránce), proto C++ podmínka
     * „útočník bez míče“ u Wrestle odpadá.
     */
    private function aiChcePrehoz(BlockDiceFace $face, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz, GameState $state): bool
    {
        if ($attacker->getTeamSide() === $defender->getTeamSide()) {
            return false;   // P366b: na spoluhráče (blok B&C) nejmírnější kostka, přehoz nic nezlepší
        }
        $face = $this->aiJuggernautFace($face, $attacker, $defender, $isBlitz, $state);

        return $face === BlockDiceFace::ATTACKER_DOWN
            || ($face === BlockDiceFace::BOTH_DOWN && $attacker->hasSkill(SkillName::Block) === false)
            || ($state->getBall()->getCarrierId() === $defender->getId() && self::stenaSraziNeboVyrazi($state, $face, $attacker, $defender, $isBlitz) === false);
    }

    /**
     * P379c: SSOT „stěna srazí obránce nebo vyrazí nosiči míč“ (C++ `blockFaceDownsOrStrips`); `$face` už po volbě
     * Juggernautu (`aiJuggernautStena`). Defender Down vždy; Stumbles ne proti Dodge bez Tackle (ř. 8566-8571), leda
     * Strip Ball; Pushed jen Strip Ball na nosiče bez Sure Hands (ř. 8517-8521); Both Down při Wrestle kohokoli (oba
     * k zemi, ř. 8670-8676), jinak padá obránce bez Blocku; Attacker Down nikdy. Wrestle volí AI jako `wrestleUsed`.
     */
    public static function stenaSraziNeboVyrazi(GameState $state, BlockDiceFace $face, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz): bool
    {
        $strip = $state->getBall()->getCarrierId() === $defender->getId() && self::stripBallVyrazi($attacker, $defender);
        $attBlock = $attacker->hasSkill(SkillName::Block);
        $defBlock = $defender->hasSkill(SkillName::Block);

        return match ($face) {
            BlockDiceFace::DEFENDER_DOWN => true,
            BlockDiceFace::DEFENDER_STUMBLES => $strip || ($defender->hasSkill(SkillName::Dodge) && $attacker->hasSkill(SkillName::Tackle) === false) === false,
            BlockDiceFace::PUSHED => $strip,
            BlockDiceFace::BOTH_DOWN => ($attacker->hasSkill(SkillName::Wrestle)
                    && ($attBlock === false || ($state->getBall()->getCarrierId() !== $attacker->getId() && $defBlock)))
                || (self::obranceSmiWrestle($attacker, $defender, $isBlitz) && ($defBlock === false || $attBlock))
                || $defBlock === false,
            BlockDiceFace::ATTACKER_DOWN => false,
        };
    }

    /**
     * P379c: šance, že blok srazí obránce nebo vyrazí nosiči míč (C++ `estimateBlitzOdds`): `k` = podíl stěn kostky
     * (ř. 511-533: Pushed na dvou), které to dokážou (`stenaSraziNeboVyrazi`, napřed AI volba Juggernautu); na `n`
     * kostek vybírá útočník 1 − (1 − k)^n, volí-li obránce k^n. `$kostky` znaménkově (kladné = vybírá útočník),
     * útočník ve `$state` stojí na poli rány; `$doDavu` jako u `aiJuggernautStena`.
     *
     * @param \Closure(GameState): ?bool $doDavu
     */
    public static function sanceSrazitNeboVyrazit(GameState $state, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz, int $kostky, \Closure $doDavu): float
    {
        $stran = 0;
        foreach ([BlockDiceFace::ATTACKER_DOWN, BlockDiceFace::BOTH_DOWN, BlockDiceFace::PUSHED, BlockDiceFace::PUSHED,
            BlockDiceFace::DEFENDER_STUMBLES, BlockDiceFace::DEFENDER_DOWN] as $stena) {
            $stena = self::aiJuggernautStena($stena, $attacker, $defender, $isBlitz, $state, $doDavu);
            $stran += self::stenaSraziNeboVyrazi($state, $stena, $attacker, $defender, $isBlitz) ? 1 : 0;
        }
        $k = $stran / 6;
        $n = max(1, abs($kostky));

        return $kostky > 0 ? 1 - (1 - $k) ** $n : $k ** $n;
    }

    /**
     * Špatná kostka pro AI (přehoz Pro): lebka, nebo Both Down útočníka bez Blocku. Parita s C++ `shouldRerollBlock`
     * (dřív PHP `scoreBlockFace < 0` — Both Down útočníka s Wrestle nebralo jako špatnou).
     */
    private function spatnaKostka(BlockDiceFace $face, MatchPlayerDTO $attacker, MatchPlayerDTO $defender, bool $isBlitz, ?GameState $state = null): bool
    {
        $face = $this->aiJuggernautFace($face, $attacker, $defender, $isBlitz, $state);

        return $face === BlockDiceFace::ATTACKER_DOWN || ($face === BlockDiceFace::BOTH_DOWN && $attacker->hasSkill(SkillName::Block) === false);
    }
}
