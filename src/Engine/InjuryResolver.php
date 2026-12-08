<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameEvent;
use App\DTO\MatchPlayerDTO;
use App\Enum\CasualtyResult;
use App\Enum\PlayerState;
use App\Enum\SkillName;

final class InjuryResolver
{
    /** Chainsaw: +3 k hodu na brneni (`rules_bb2016.txt` r. 8002-8003, 8009-8011). */
    public const int CHAINSAW_ARMOUR_BONUS = 3;

    /**
     * Resolve armor roll and potentially injury for a knocked-down player.
     *
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>}
     */
    /**
     * ⭐⭐ `$mightyBlow`: OPRAVA 14.09.2026 -- MB je VOLBA, ne pevny bonus.
     *
     * `rules_bb2016.txt` r. 8291-8297: "Add 1 to ANY Armour OR Injury roll…
     * Note that you only modify ONE of the dice rolls, so if you decide to
     * use Mighty Blow to modify the Armour roll, you may not modify the
     * Injury roll as well."
     *
     * ⛔ Do dneska se MB predaval jako `armourModifier` a `injuryModifier`
     *   byl vzdy 0 ⇒ **utratil se vzdy za brneni**. Kdyz se brneni prolomilo
     *   i bez nej, bonus PROPADL. To neni nelegalni, ale je to trvale
     *   zahozena pulka skillu.
     * ⇒ Ted: nejdriv se posoudi, jestli by brneni prolomil hod SAM. Kdyz ano,
     *   MB jde na ZRANENI; kdyz ne, pouzije se na brneni.
     * ⚠️ PREDPOKLAD, ktery pravidla nerozhoduji: volba se dela PO hodu na
     *   brneni. Text neuvadi okamzik rozhodnuti; takhle to hraje vetsina
     *   implementaci a je to pro majitele skillu optimalni.
     *
     * @param (\Closure(bool, int): array{bool, list<GameEvent>})|null $pilingOn P310 Piling On (BlockHandler)
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>}
     */
    public function resolve(
        MatchPlayerDTO $player,
        DiceRollerInterface $dice,
        int $armourModifier = 0,
        int $injuryModifier = 0,
        bool $hasClaw = false,
        bool $hasStakes = false,
        bool $hasNurglesRot = false,
        bool $mightyBlow = false,
        bool $chainsawHolderBonus = true,
        bool $regenerace = true,
        ?\Closure $pilingOn = null,
    ): array {
        $events = [];

        // Nositel pily srazeny z jakehokoli duvodu => souper +3 k brneni
        //   (`rules_bb2016.txt` r. 8009-8011). NE u hodu, ktery o srazeni teprve
        //   rozhoduje: Stab ("unmodified") a zasah pilou (ma vlastnich +3).
        // OPRAVENO 10.11.2026 (P276, audit goblinů) — sražený Ball & Chain dostával hod na brnění, kdykoli ho srazil někdo
        //   jiný (blok soupeře, Both Down, bomba, dopad hráče). Ř. 7827-7828: „If the player is ever Knocked Down or Placed
        //   Prone roll immediately for injury (no Armour roll is required)“; Mighty Blow pak jde na zranění. C++ totéž.
        if ($player->hasSkill(SkillName::BallAndChain) === true) {
            return $this->resolveInjury($player, $dice, $injuryModifier + ($mightyBlow ? 1 : 0), $events, $hasStakes, $hasNurglesRot, $regenerace);
        }

        if ($chainsawHolderBonus && $player->hasSkill(SkillName::Chainsaw)) {
            $armourModifier += self::CHAINSAW_ARMOUR_BONUS;
        }

        // P310 Piling On (ř. 8361-8371): "re-roll the Armour roll OR Injury roll" — jeden z nich, nejvýš jednou.
        //   `$pilingOn(bool $brneni, int $injuryMod): array{bool, list<GameEvent>}` = přehodit? + události použití
        //   (rozhodnutí, cenu i Loner řeší BlockHandler); události jdou do logu hned za hod, který se přehazuje.
        $prehozeno = false;
        $zakladBrneni = $armourModifier;
        $zakladZraneni = $injuryModifier;
        while (true) {
            $armourModifier = $zakladBrneni;
            $injuryModifier = $zakladZraneni;
            // Armor roll: 2D6 > AV = armor broken
            $armourRoll = $dice->roll2D6();
            $armourValue = $player->getStats()->getArmour();

            // Prolomil by hod brneni i BEZ Mighty Blow?
            $bezMB = self::brneniPadne($armourRoll + $armourModifier, $armourValue, $hasClaw);
            if ($mightyBlow && $bezMB === false) {
                $armourModifier++;          // MB se utrati na brneni
            } elseif ($mightyBlow === true) {
                $injuryModifier++;          // brneni padlo samo => MB jde na zraneni
            }

            $modifiedRoll = $armourRoll + $armourModifier;
            $armourBroken = self::brneniPadne($modifiedRoll, $armourValue, $hasClaw);

            $events[] = GameEvent::armourRoll(
                $player->getId(),
                $armourRoll,
                $armourModifier,
                $armourValue,
                $armourBroken,
            );
            if ($armourBroken === true) {
                break;
            }
            if ($prehozeno || $pilingOn === null) {
                return ['player' => $player, 'events' => $events];
            }
            [$prehodit, $poUdalosti] = $pilingOn(true, 0);
            $events = [...$events, ...$poUdalosti];
            if ($prehodit === false) {
                return ['player' => $player, 'events' => $events];
            }
            $prehozeno = true;   // P310: přehoz brnění, které vydrželo
        }

        $r = $this->resolveInjury($player, $dice, $injuryModifier, $events, $hasStakes, $hasNurglesRot, $regenerace);
        // P310: Piling On přehodí zranění, které dopadlo jen Stunned (ne už po přehozu brnění)
        if ($prehozeno === false && $pilingOn !== null && $r['player']->getState() === PlayerState::STUNNED) {
            [$prehodit, $poUdalosti] = $pilingOn(false, $injuryModifier);
            $r['events'] = [...$r['events'], ...$poUdalosti];
            if ($prehodit === true) {
                return $this->resolveInjury($player, $dice, $injuryModifier, $r['events'], $hasStakes, $hasNurglesRot, $regenerace);
            }
        }

        return $r;
    }

    /**
     * Regeneration (`rules_bb2016.txt` r. 8406-8411): po zraneni -- a az PO
     * pripadnem lekarnikovi -- D6, na 4+ do rezerv. Hazi se JEDNOU, neprehazuje se.
     * Stakes Regeneration zakazou.
     *
     * @param list<GameEvent> $events
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>}
     */
    public function resolveRegeneration(MatchPlayerDTO $player, DiceRollerInterface $dice, bool $hasStakes, array $events): array
    {
        // OPRAVENO 20.10.2026 (P192 parita) -- tady bylo jen INJURED, mrtvý se neregeneroval.
        //   Pravidla ř. 8406-8408: "If the player suffers a Casualty result ... roll a D6 for
        //   Regeneration after the roll on the Casualty table" -- Dead je výsledek té tabulky (C++ totéž).
        $poCasualty = $player->getState() === PlayerState::INJURED || $player->getState() === PlayerState::DEAD;
        // OPRAVENO 20.10.2026 (P221, review P192) -- u kouče-člověka se tu Regenerace hodila hned
        //   po bloku (BlockHandler), PŘED odloženou volbou lékárníka, a po volbě znovu (ActionResolver);
        //   úspěšnou ji volba lékárníka navíc přepsala. Pravidla ř. 8406-8411: "roll a D6 for
        //   Regeneration after the roll on the Casualty table and after any Apothecary roll if
        //   allowed ... Regeneration rolls may not be re-rolled." ⇒ hodí se jednou, až po volbě.
        $poVolbe = isset($this->regeneracePoVolbe[$player->getId()]);
        if ($poCasualty === false || $poVolbe || $player->hasSkill(SkillName::Regeneration) === false) {
            return ['player' => $player, 'events' => $events];
        }
        if ($hasStakes === true) {
            $events[] = GameEvent::stakesBlockRegen(0, $player->getId());
            return ['player' => $player, 'events' => $events];
        }
        $regenRoll = $dice->rollD6();
        $uspech = $regenRoll >= 4;
        if ($uspech === true) {
            $player = $player->withState(PlayerState::OFF_PITCH);
        }
        $events[] = GameEvent::regeneration($player->getId(), $regenRoll, $uspech);

        return ['player' => $player, 'events' => $events];
    }

    /**
     * Padne brnění? Hod po modifikacích > AV; s Claw stačí 8+ PO modifikacích.
     * OPRAVENO 19.11.2026 (audit parity 08.10., nález 21; C++ `injury.cpp` breaksArmour) -- Claw se četl na
     * nemodifikovaném hodu, takže 7 + Mighty Blow = 8 brnění neprorazilo. Ř. 8020-8022: „any Armour roll of
     * 8 or more AFTER MODIFICATIONS automatically breaks armour“.
     */
    private static function brneniPadne(int $modifiedRoll, int $armourValue, bool $hasClaw): bool
    {
        return $modifiedRoll > $armourValue || ($hasClaw && $modifiedRoll >= 8);
    }

    /**
     * Resolve with a pre-rolled armor value (used by Chainsaw).
     *
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>}
     */
    public function resolveWithPrerolledArmor(
        MatchPlayerDTO $player,
        DiceRollerInterface $dice,
        int $armourRoll,
        int $armourModifier = 0,
        int $injuryModifier = 0,
        bool $hasClaw = false,
        bool $hasStakes = false,
        bool $hasNurglesRot = false,
    ): array {
        $events = [];
        $modifiedRoll = $armourRoll + $armourModifier;
        $armourValue = $player->getStats()->getArmour();
        $armourBroken = self::brneniPadne($modifiedRoll, $armourValue, $hasClaw);

        $events[] = GameEvent::armourRoll(
            $player->getId(),
            $armourRoll,
            $armourModifier,
            $armourValue,
            $armourBroken,
        );

        if ($armourBroken === false) {
            return ['player' => $player, 'events' => $events];
        }

        return $this->resolveInjury($player, $dice, $injuryModifier, $events, $hasStakes, $hasNurglesRot);
    }

    /**
     * Resolve injury only (no armor roll). Used by foul when armor is already broken.
     *
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>, dice: array{int, int}}
     */
    public function resolveInjuryOnly(
        MatchPlayerDTO $player,
        DiceRollerInterface $dice,
        int $modifier = 0,
        bool $hasStakes = false,
        bool $hasNurglesRot = false,
    ): array {
        return $this->resolveInjury($player, $dice, $modifier, [], $hasStakes, $hasNurglesRot);
    }

    /**
     * Resolve crowd surf injury (bez hodu na brneni, rovnou zraneni, BEZ modifikatoru).
     *
     * ⛔⛔ OPRAVENO 16.09.2026 -- tady bylo `+1`. `rules_bb2016.txt` r. 651-654:
     *   "A player pushed off the pitch, even if Knocked Down, is beaten up only by the
     *   crowd and receives one roll on the Injury Table. THE CROWD DOES NOT HAVE ANY
     *   INJURY MODIFYING SKILLS." ⇒ zadny modifikator, ani +1.
     * ⛔⛔ DOPLNENO 24.09.2026 (balik G) -- `rules_bb2016.txt` r. 655-658:
     *   "If a 'Stunned' result is rolled on the Injury table the player should be
     *   placed in the Reserves box of the Dugout, and must remain there until a
     *   touchdown is scored or the half ends."
     *   ⇒ Stunned po vyhozeni z hriste NENI omraceni NA HRISTI -- hrac jde do rezerv.
     *   ⭐ Stav "rezervy" engine MA: `PlayerState::OFF_PITCH`. Pouziva ho uz navrat
     *   z KO (`GameFlowResolver:149`) i Regeneration nize -- hraci v nem cekaji na
     *   rozestaveni pri dalsim drivu, tedy presne "do touchdownu nebo konce polocasu".
     *   ⛔ Starsi komentar tvrdil, ze ten stav neexistuje. Neplatilo to.
     *
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>}
     */
    public function resolveCrowdSurf(
        MatchPlayerDTO $player,
        DiceRollerInterface $dice,
    ): array {
        $result = $this->resolveInjury($player, $dice, 0, []);

        if ($result['player']->getState() === PlayerState::STUNNED) {
            $result['player'] = $result['player']
                ->withState(PlayerState::OFF_PITCH)
                ->withPosition(null);
        }

        return $result;
    }

    /**
     * P206 (14.10.2026): rozhodnutí „použít lékárníka?“ po Casualty, nastavuje ActionResolver na
     * dobu akce (zná stav týmů a lavičky). fn(MatchPlayerDTO $hrac, CasualtyResult $prvni): bool.
     * Bez něj (testy samotného InjuryResolveru) se lékárník nepoužívá.
     */
    private ?\Closure $lekarnik = null;

    /**
     * P206 (b), 16.10.2026: hráč kouče-člověka — o lékárníkovi rozhodne kouč PO akci (PendingApothecaryDTO).
     * Volá se se zraněným hráčem (ještě s pozicí, ze které odchází), druhem ('ko' / 'casualty') a výsledkem;
     * vrátí-li true, InjuryResolver lékárníka ani Regeneraci nepoužije (volba přijde po akci).
     */
    private ?\Closure $odlozitLekarnika = null;

    /**
     * Hráči s odloženou volbou lékárníka u Casualty v probíhající akci: Regenerace se jim hodí až po
     * volbě kouče (ActionResolver::resolveApothecary), ne v `resolveRegeneration()` během akce.
     *
     * @var array<int, true>
     */
    private array $regeneracePoVolbe = [];

    public function setOdlozitLekarnika(?\Closure $odlozit): void
    {
        $this->odlozitLekarnika = $odlozit;
        $this->regeneracePoVolbe = [];
    }

    public function setLekarnik(?\Closure $lekarnik): void
    {
        $this->lekarnik = $lekarnik;
    }

    /**
     * ⭐ 21.09.2026: vraci i JEDNOTLIVE KOSTKY (`dice`). Faul potrebuje poznat
     *   dublet i na hodu na zraneni -- `rules_bb2016.txt` r. 1877-1878:
     *   "if the Armour **and/or Injury** roll is a doubles ... the player taking
     *   the Foul Action is sent off". Do ted tahle metoda vracela jen soucet
     *   `roll2D6()` a kostky zahodila, takze dublet na zraneni nesel precist.
     *   ⚠️ Spotreba kostek je stejna (`roll2D6()` je vsude `rollD6()+rollD6()`),
     *   takze fixtury testu zustavaji platne.
     *
     * @param list<GameEvent> $events
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>, dice: array{int, int}}
     */
    /**
     * Tabulka nasledku (D68) -- `rules_bb2016.txt` r. 2405-2423.
     *
     * ⭐ Je to D68: **D6 da desitky, D8 jednotky**, tedy 48 poli.
     *   11-38 Badly Hurt (24/48 = 50 %) · 41-48 Miss Next Game (8/48) ·
     *   51-52 Niggling · 53-54 -1 MA · 55-56 -1 AV · 57 -1 AG · 58 -1 ST ·
     *   61-68 DEAD (8/48 = kazda sesta casualty).
     *
     * ⛔⛔ DOPLNENO 24.09.2026 (balik G) -- do ted byl kazdy hod 10+ na zraneni
     *   plose `INJURED`, takze **smrt nemohla nastat vubec**. Vzor je C++ engine
     *   (`engine/src/injury.cpp:11`, balik G z 10.08.2026).
     *
     * @return array{result: CasualtyResult, tens: int, units: int}
     */
    public function rollCasualty(DiceRollerInterface $dice): array
    {
        $tens = $dice->rollD6();
        $units = $dice->rollD8();

        $result = match (true) {
            $tens <= 3 => CasualtyResult::BADLY_HURT,
            $tens === 4 => CasualtyResult::MISS_NEXT_GAME,
            $tens === 6 => CasualtyResult::DEAD,
            default => match ($units) {          // tens === 5
                1, 2 => CasualtyResult::NIGGLING,
                3, 4 => CasualtyResult::MA_LOSS,
                5, 6 => CasualtyResult::AV_LOSS,
                7 => CasualtyResult::AG_LOSS,
                default => CasualtyResult::ST_LOSS,
            },
        };

        return ['result' => $result, 'tens' => $tens, 'units' => $units];
    }

    /**
     * @param list<GameEvent> $events
     * @return array{player: MatchPlayerDTO, events: list<GameEvent>, dice: array{int, int}}
     */
    private function resolveInjury(
        MatchPlayerDTO $player,
        DiceRollerInterface $dice,
        int $modifier,
        array $events,
        bool $hasStakes = false,
        bool $hasNurglesRot = false,
        bool $regenerace = true,
    ): array {
        $die1 = $dice->rollD6();
        $die2 = $dice->rollD6();
        $roll = $die1 + $die2;
        // OPRAVENO 9.11.2026 (T5.23, živé od goblinů TV1500 P267; parita s C++ injury.cpp) — tady bylo „Stunty: +1
        //   ke zranění“. r. 8534-8536: „treats a roll of 7 and 9 on the Injury table after any modifiers have been
        //   applied as a KO'd and Badly Hurt result respectively“ ⇒ 7 = KO, 9 = Badly Hurt bez hodu na tabulku
        //   (dřív 9 + 1 = 10 ⇒ tabulka s 1/6 smrti); Thick Skull se ptá na nemodifikovanou 8.
        $stunty = $player->hasSkill(SkillName::Stunty);
        $modified = $roll + $modifier;
        $stunMax = $stunty ? 6 : 7;   // nejvyšší výsledek, který je jen omráčení

        // P276: „Stunned results for any Injury rolls for the Ball & Chain player are always treated as KO’d“
        //   (ř. 7829-7830) — dřív jen v jeho pohybu (BallAndChainHandler::zranitBnc). Bez lékárníka (omráčený = zase KO).
        $omracen = $modified <= $stunMax || ($modified === 8 && $player->hasSkill(SkillName::ThickSkull));
        if ($omracen && $player->hasSkill(SkillName::BallAndChain)) {
            $events[] = GameEvent::injuryRoll($player->getId(), $roll, $modifier, 'ko');
            return ['player' => $player->withState(PlayerState::KO)->withPosition(null), 'events' => $events, 'dice' => [$die1, $die2]];
        }
        if ($modified <= $stunMax) {
            // ř. 706-707: v kole, kdy byl omráčen, se hráč neotáčí -- viz `withStunned()`.
            $player = $player->withStunned();
            $events[] = GameEvent::injuryRoll($player->getId(), $roll, $modifier, 'stunned');
        } elseif ($modified <= ($stunty ? 8 : 9)) {
            // ⛔⛔ OPRAVENO 15.09.2026 -- Thick Skull tu byl podle JINE EDICE
            //   (pri KO hod D6, na 4+ omracen). `rules_bb2016.txt` r. 8595-8598:
            //   "treats a roll of 8 on the Injury table, after any modifiers have
            //   been applied, as a Stunned result rather than a KO'd result."
            //   ⇒ Modifikovana 8 = Stunned, 9 = KO, zadna kostka navic.
            //   C++ engine to ma spravne (`engine/src/injury.cpp:69`).
            if ($modified === 8 && $player->hasSkill(SkillName::ThickSkull)) {
                $player = $player->withStunned();
                $events[] = GameEvent::injuryRoll($player->getId(), $roll, $modifier, 'stunned');
            } else {
                // P206 (b): o lékárníkovi rozhodne kouč po akci ⇒ hráč do té doby ZŮSTÁVÁ na svém poli
                //   (stav KO, pole obsazené) — podle pravidel se rozhoduje hned a omráčený s lékárníkem
                //   na poli zůstává (ř. 1202-1203), takže do jeho pole mezitím nikdo vstoupit nesmí
                //   (uživatel 16.10.: „pole obsazené — toto by se nemělo stát“).
                $odlozeno = $this->odlozitLekarnika !== null && ($this->odlozitLekarnika)($player, 'ko', null);
                $player = $player->withState(PlayerState::KO);
                if ($odlozeno === false) {
                    $player = $player->withPosition(null);
                }
                $events[] = GameEvent::injuryRoll($player->getId(), $roll, $modifier, 'ko');
            }
        } else {
            // ⛔⛔ ZMENENO 24.09.2026 (balik G): do ted tu byl plose `INJURED`,
            //   takze DEAD nemohl nastat vubec. Ted se hazi na tabulce nasledku.
            //   ⚠️ V JEDNOM ZAPASE je mezi BADLY_HURT, MISS_NEXT_GAME, NIGGLING
            //   a ztratami vlastnosti rozdil nulovy -- hrac je venku tak jako tak.
            //   Lisi se az v LIZE. Vysledek se proto ZAZNAMENAVA do udalosti,
            //   i kdyz ho zatim nic necte.
            // T5.23: Stunty na 9 = Badly Hurt rovnou (r. 8534-8536), bez hodu na tabulku (ani druhého za Decay)
            $stuntyBadlyHurt = $stunty && $modified === 9;
            $cas = $stuntyBadlyHurt
                ? ['result' => CasualtyResult::BADLY_HURT, 'tens' => 0, 'units' => 0]
                : $this->rollCasualty($dice);
            $events[] = GameEvent::injuryRoll($player->getId(), $roll, $modifier, 'casualty');
            // P206 (14.10.2026, převod C++ `injury.cpp`) -- lékárník HNED po Casualty a PŘED
            //   Regenerací (ř. 8406-8411). OPRAVENO: dřív jen v bloku a přehazoval CELÝ hod na
            //   zranění. Pravidla ř. 1200-1210: soupeř hodí znovu na tabulku Casualty, vybere se
            //   jeden výsledek (AI: mírnější); Badly Hurt -- i původní -- ⇒ rezervy.
            $vysledek = $cas['result'];
            // OPRAVENO 20.10.2026 (P192 parita) -- Decay tu házel ZRANĚNÍ dvakrát a bral horší.
            //   Pravidla ř. 8036-8042: "When this player suffers a Casualty result on the Injury
            //   table, roll twice on the CASUALTY TABLE and apply both results ... A successful
            //   Regeneration roll will heal both results." V zápase platí horší (smrt); lékárníka
            //   týmy s Decay nemají (ř. 1198-1199). C++ totéž (`injury.cpp`).
            //   OPRAVENO 20.10.2026 (P221, review P192 M5) -- druhý hod měl vlastní událost `casualty`,
            //   takže jedno zranění dávalo dvě (C++ jednu). Teď jedna událost nese oba hody.
            $druhyDecay = null;
            if ($player->hasSkill(SkillName::Decay) && $stuntyBadlyHurt === false) {
                $druhyDecay = $this->rollCasualty($dice);
                $poradi = array_flip(array_map(fn(CasualtyResult $c) => $c->value, CasualtyResult::cases()));
                if ($poradi[$druhyDecay['result']->value] > $poradi[$vysledek->value]) {
                    $vysledek = $druhyDecay['result'];   // horší z obou (pořadí výčtu = závažnost)
                }
            }
            $events[] = GameEvent::casualty(
                $player->getId(),
                $cas['tens'],
                $cas['units'],
                $cas['result']->value,
                $druhyDecay === null ? null : [
                    'tens' => $druhyDecay['tens'],
                    'units' => $druhyDecay['units'],
                    'result' => $druhyDecay['result']->value,
                ],
                $vysledek->value,
            );
            $rezervy = false;
            $odlozeno = $this->odlozitLekarnika !== null && ($this->odlozitLekarnika)($player, 'casualty', $vysledek, $hasStakes);
            if ($odlozeno === true) {
                $regenerace = false;   // Regenerace až po volbě kouče (lékárník má přednost, ř. 8406-8411)
                $this->regeneracePoVolbe[$player->getId()] = true;
            } elseif ($this->lekarnik !== null && ($this->lekarnik)($player, $vysledek)) {
                if ($vysledek !== CasualtyResult::BADLY_HURT) {
                    $druhy = $this->rollCasualty($dice)['result'];
                    $poradi = array_flip(array_map(fn(CasualtyResult $c) => $c->value, CasualtyResult::cases()));
                    if ($poradi[$druhy->value] < $poradi[$vysledek->value]) {
                        $vysledek = $druhy;
                    }
                }
                $events[] = GameEvent::apothecaryUsed($player->getId(), $cas['result']->value, $vysledek->value);
                $rezervy = $vysledek === CasualtyResult::BADLY_HURT;
            }
            if ($rezervy === true) {
                return ['player' => $player->withState(PlayerState::OFF_PITCH)->withPosition(null), 'events' => $events, 'dice' => [$die1, $die2]];
            }
            $player = $player
                ->withState($vysledek === CasualtyResult::DEAD ? PlayerState::DEAD : PlayerState::INJURED)
                ->withPosition(null);

            // Nurgle's Rot: flavor event when attacker has the skill
            if ($hasNurglesRot === true) {
                $events[] = GameEvent::nurglesRot(0, $player->getId());
            }

            if ($regenerace === true) {
                ['player' => $player, 'events' => $events] = $this->resolveRegeneration($player, $dice, $hasStakes, $events);
            }
        }

        return ['player' => $player, 'events' => $events, 'dice' => [$die1, $die2]];
    }
}
