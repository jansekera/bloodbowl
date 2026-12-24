<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\Formation;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * ⭐ P418a (uživatel 24. 12. 2026: „oponent dal TD v posledním kole jeho — my se stavíme na naše poslední kolo — správně
 * tak, ať můžeme hodit hráčem“ · „Vrhač se staví do první řady tak ať nemá soupeře souseda“), parita s C++
 * GameSimulator.P418aLastTurnReceiverSetsUpTtmPair. Kopající (orkové) stojí první: lajna y 4/7/10 jako C++ obranná formace.
 */
final class P418aTtmPairSetupTest extends TestCase
{
    /** @return iterable<string, array{TeamSide, int}> */
    public static function pripady(): iterable
    {
        foreach ([TeamSide::HOME, TeamSide::AWAY] as $s) {
            foreach ([1, 4, 9] as $vrhacNa) {
                yield "{$s->value} vrhač v pořadí {$vrhacNa}" => [$s, $vrhacNa];
            }
        }
    }

    private function stav(TeamSide $prijima, int $odehrano, int $vrhacNa, bool $sVrhacem = true): GameState
    {
        $kope = $prijima->opponent();
        $b = new GameStateBuilder();
        $los = $kope->lajna();
        $zpet = $kope === TeamSide::HOME ? -1 : 1;
        $id = 100;
        foreach ([[0, 4], [0, 7], [0, 10], [1, 4], [1, 7], [1, 10], [2, 4], [2, 7], [2, 10], [5, 5], [5, 9]] as [$dx, $y]) {
            $b->addPlayer($kope, $los + $dx * $zpet, $y, id: $id++);
        }
        for ($i = 1; $i <= 11; $i++) {
            $skills = [];
            if ($sVrhacem === true && $i === $vrhacNa) {
                $skills = [SkillName::ThrowTeamMate];
            } elseif (in_array($i, [2, 6, 10], true) === true) {
                $skills = [SkillName::RightStuff, SkillName::Dodge];
            }
            $b->addOffPitchPlayer($prijima, skills: $skills, id: $i);
        }
        $s = $b->build()->withKickingTeam($kope);

        return $s->withTeamState($prijima, $s->getTeamState($prijima)->withTurnNumber($odehrano));
    }

    /** @return list<Position> */
    private function formace(TeamSide $s): array
    {
        $l = $s->lajna();
        $m = $s === TeamSide::HOME ? 8 : 17;
        $z = $s === TeamSide::HOME ? 4 : 21;

        return [
            new Position($l, 6), new Position($l, 7), new Position($l, 8),
            new Position($m, 4), new Position($m, 6), new Position($m, 8), new Position($m, 10),
            new Position($z, 5), new Position($z, 6), new Position($z, 8), new Position($z, 9),
        ];
    }

    /** @return array{int, int, int, int} na hřišti, na lajně, křídlo nahoře, křídlo dole */
    private function pocty(GameState $s, TeamSide $side): array
    {
        $n = $lajna = $nahore = $dole = 0;
        foreach ($s->getPlayersOnPitch($side) as $p) {
            $pos = $p->requirePosition();
            $n++;
            $lajna += $pos->getX() === $side->lajna() ? 1 : 0;
            $nahore += $pos->getY() <= 3 ? 1 : 0;
            $dole += $pos->getY() >= 11 ? 1 : 0;
        }

        return [$n, $lajna, $nahore, $dole];
    }

    #[DataProvider('pripady')]
    public function testPosledniTahVrhacNaLajneBezSouseda(TeamSide $prijima, int $vrhacNa): void
    {
        $s = Formation::place($this->stav($prijima, 7, $vrhacNa), $prijima, $this->formace($prijima));
        $vrhac = $s->getPlayer($vrhacNa);
        self::assertNotNull($vrhac);
        $pos = $vrhac->requirePosition();
        self::assertSame($prijima->lajna(), $pos->getX(), 'vrhač v první řadě');
        foreach ($s->getPlayersOnPitch($prijima->opponent()) as $o) {
            self::assertNotSame(1, $o->requirePosition()->distanceTo($pos), 'bez sousedního soupeře');
        }
        $za = $s->getPlayerAtPosition(new Position($pos->getX() + ($prijima === TeamSide::HOME ? -1 : 1), $pos->getY()));
        self::assertNotNull($za);
        self::assertTrue($za->hasSkill(SkillName::RightStuff), 'hráč s Right Stuff hned za vrhačem');
        [$n, $lajna, $nahore, $dole] = $this->pocty($s, $prijima);
        self::assertSame(11, $n);
        self::assertGreaterThanOrEqual(3, $lajna);
        self::assertLessThanOrEqual(2, $nahore);
        self::assertLessThanOrEqual(2, $dole);
    }

    #[DataProvider('pripady')]
    public function testDvaTahyBeznéRozestaveni(TeamSide $prijima, int $vrhacNa): void
    {
        // pozitivní kontrola: s 6 odehranými stojí vrhač tam, kam ho dává pořadí
        $stav = $this->stav($prijima, 6, $vrhacNa);
        $s = Formation::place($stav, $prijima, $this->formace($prijima));
        $vrhac = $s->getPlayer($vrhacNa);
        self::assertNotNull($vrhac);
        self::assertTrue($vrhac->requirePosition()->equals($this->formace($prijima)[$vrhacNa - 1]));
    }

    public function testKopajiciANebezVrhaceNicNemeni(): void
    {
        // tým, který kope (zde HOME s vrhačem, pro zkoušku označený jako kopající), se nepřestavuje
        $kope = $this->stav(TeamSide::HOME, 7, 4)->withKickingTeam(TeamSide::HOME);
        $s = Formation::place($kope, TeamSide::HOME, $this->formace(TeamSide::HOME));
        self::assertNotNull($s->getPlayer(4));
        self::assertTrue($s->getPlayer(4)->requirePosition()->equals($this->formace(TeamSide::HOME)[3]), 'kopající tým ne');
        $bez = Formation::place($this->stav(TeamSide::HOME, 7, 4, false), TeamSide::HOME, $this->formace(TeamSide::HOME));
        foreach ($bez->getPlayersOnPitch(TeamSide::HOME) as $p) {
            self::assertTrue($p->requirePosition()->equals($this->formace(TeamSide::HOME)[$p->getId() - 1]), 'bez vrhače beze změny');
        }
    }

    public function testVrhacNaLajneBezSousedaZustava(): void
    {
        // kontrola P418a, nález 1: vrhač v pořadí 1 stojí na (12,6)? Ne — vedle soupeře (13,7). Postavíme ho ručně na (12,12).
        $s = Formation::place($this->stav(TeamSide::HOME, 6, 1), TeamSide::HOME, $this->formace(TeamSide::HOME));
        $v = $s->getPlayer(1);
        self::assertNotNull($v);
        $s = $s->withPlayer($v->withPosition(new Position(12, 12)))
            ->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withTurnNumber(7));
        $s = Formation::ttmDvojiceNaPosledniTah($s, TeamSide::HOME);
        self::assertTrue($s->getPlayer(1)?->requirePosition()->equals(new Position(12, 12)), 'vrhač zůstává');
        self::assertTrue($s->getPlayerAtPosition(new Position(11, 12))?->hasSkill(SkillName::RightStuff) === true);
    }

    public function testVrhacBezAlwaysHungryMaPrednost(): void
    {
        // kontrola P418a, nález 2: hráč 1 vrhač s Always Hungry, hráč 4 vrhač bez ⇒ hází 4
        $s = $this->stav(TeamSide::HOME, 7, 1);
        $p1 = $s->getPlayer(1);
        $p4 = $s->getPlayer(4);
        self::assertNotNull($p1);
        self::assertNotNull($p4);
        $s = $s->withPlayer($p1->withSkills([SkillName::ThrowTeamMate, SkillName::AlwaysHungry]))
            ->withPlayer($p4->withSkills([SkillName::ThrowTeamMate]));
        $s = Formation::place($s, TeamSide::HOME, $this->formace(TeamSide::HOME));
        self::assertSame(12, $s->getPlayer(4)?->requirePosition()->getX(), 'vrhač bez Always Hungry na lajně');
    }

    public function testRightStuffZLajnyKdyzZustanouTri(): void
    {
        // kontrola P418a, nález 3: jediný hráč s Right Stuff (2) stojí na lajně; formace má 3 na lajně + vrhač tam přibude
        $s = $this->stav(TeamSide::HOME, 7, 4);
        foreach ([6, 10] as $id) {
            $p = $s->getPlayer($id);
            self::assertNotNull($p);
            $s = $s->withPlayer($p->withSkills([]));
        }
        $s = Formation::place($s, TeamSide::HOME, $this->formace(TeamSide::HOME));
        $v = $s->getPlayer(4)?->requirePosition();
        self::assertNotNull($v);
        self::assertSame(12, $v->getX());
        self::assertTrue($s->getPlayer(2)?->requirePosition()->equals(new Position(11, $v->getY())), 'RS z lajny za vrhače');
        [, $lajna] = $this->pocty($s, TeamSide::HOME);
        self::assertGreaterThanOrEqual(3, $lajna);
    }

    public function testJedinyVNejhlubsiRadeZustava(): void
    {
        // opakovaná kontrola P418a, nález 1: vrhač jako jediný hráč nejhlubší řady se nebere (vzadu musí někdo zůstat)
        $pozice = $this->formace(TeamSide::HOME);
        $pozice[8] = new Position(5, 6);
        $pozice[9] = new Position(5, 8);
        $pozice[10] = new Position(5, 9);   // nejhlubší řada x 4 má jen hráče 8 (pole [7])
        $s = Formation::place($this->stav(TeamSide::HOME, 7, 8), TeamSide::HOME, array_values($pozice));
        self::assertTrue($s->getPlayer(8)?->requirePosition()->equals(new Position(4, 5)), 'jediný vzadu zůstává');
        $pozice[8] = new Position(4, 6);   // pozitivní kontrola: s druhým hráčem vzadu se vrhač bere
        $s = Formation::place($this->stav(TeamSide::HOME, 7, 8), TeamSide::HOME, array_values($pozice));
        self::assertSame(12, $s->getPlayer(8)?->requirePosition()->getX());
    }

    public function testLajnaSeDoplni(): void
    {
        // opakovaná kontrola P418a, nález 2: lajna přesně 3, vrhač (1) a jediný RS (2) na ní, soupeř vedle vrhače;
        //   za vrhačem volno ⇒ RS odejde z lajny a lajnu doplní nejbližší další hráč
        $s = $this->stav(TeamSide::HOME, 7, 1);
        foreach ([6, 10] as $id) {
            $p = $s->getPlayer($id);
            self::assertNotNull($p);
            $s = $s->withPlayer($p->withSkills([]));
        }
        $s = Formation::place($s, TeamSide::HOME, $this->formace(TeamSide::HOME));
        [$n, $lajna, $nahore, $dole] = $this->pocty($s, TeamSide::HOME);
        $v = $s->getPlayer(1)?->requirePosition();
        self::assertNotNull($v);
        self::assertSame(12, $v->getX(), 'dvojice postavená');
        self::assertTrue($s->getPlayer(2)?->requirePosition()->equals(new Position(11, $v->getY())));
        self::assertSame(11, $n);
        self::assertGreaterThanOrEqual(3, $lajna);
        self::assertLessThanOrEqual(2, $nahore);
        self::assertLessThanOrEqual(2, $dole);
    }

    public function testSberacVeDvouRadachNevytlaci(): void
    {
        // 3./4. kontrola P418a, N1: jen dvě řady — deset na lajně, jediný sběrač (3) na (11,7). Vrhač (1) na (12,7) vedle
        //   soupeře (13,7), jediný RS (2) na (12,6). Volná pole lajny jen v plných křídlech ⇒ zbývá záloha (11,7)/(11,6),
        //   která by sběrače vyměnila na lajnu ⇒ zamítnout: nepostaví se nic, sběrač zůstává.
        $s = $this->stav(TeamSide::HOME, 7, 1);
        foreach ([6, 10] as $id) {
            $p = $s->getPlayer($id);
            self::assertNotNull($p);
            $s = $s->withPlayer($p->withSkills([]));
        }
        $pozice = [
            new Position(12, 7), new Position(12, 6), new Position(11, 7),
            new Position(12, 2), new Position(12, 3), new Position(12, 4), new Position(12, 5),
            new Position(12, 8), new Position(12, 9), new Position(12, 10), new Position(12, 11),
        ];
        $s = Formation::place($s, TeamSide::HOME, $pozice);
        self::assertTrue($s->getPlayer(3)?->requirePosition()->equals(new Position(11, 7)), 'sběrač zůstává vzadu');
        self::assertTrue($s->getPlayer(1)?->requirePosition()->equals(new Position(12, 7)), 'dvojice se nestaví');

        // pozitivní kontrola: druhý hráč vzadu (12,11) → (11,11) ⇒ záloha projde, sběrač jde na lajnu, vzadu zůstává jiný
        $pozice[10] = new Position(11, 11);
        $s2 = Formation::place($this->bezRs($this->stav(TeamSide::HOME, 7, 1)), TeamSide::HOME, $pozice);
        self::assertTrue($s2->getPlayer(1)?->requirePosition()->equals(new Position(11, 7)), 'vrhač v záloze');
        self::assertTrue($s2->getPlayer(2)?->requirePosition()->equals(new Position(11, 6)), 'RS za ním');
        self::assertTrue($s2->getPlayer(3)?->requirePosition()->equals(new Position(12, 7)), 'sběrač na lajně');
    }

    private function bezRs(GameState $s): GameState
    {
        foreach ([6, 10] as $id) {
            $p = $s->getPlayer($id);
            self::assertNotNull($p);
            $s = $s->withPlayer($p->withSkills([]));
        }

        return $s;
    }
}
