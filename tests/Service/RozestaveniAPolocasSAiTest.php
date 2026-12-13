<?php

declare(strict_types=1);

namespace App\Tests\Service;

use App\AI\GreedyAICoach;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use App\Service\GameOrchestrator;
use App\Tests\Engine\GameStateBuilder;
use App\Tests\Engine\PravidlaHry;
use PHPUnit\Framework\TestCase;

/**
 * Review 12. 12. 2026 (M4), opraveno 13. 12.: rozestavení a poločas v zápase kouče-člověka (domácí) proti AI (hosté).
 * Ř. 314 „The kicking team always sets up first“ — každý kouč se rozestavuje sám (ř. 307-310 „Each coach must set up“);
 * ř. 1015-1017: ve druhém poločase kope tým, který nekopal úvodní výkop. Dřív: po touchdownu AI se tým člověka rozestavil
 * šablonou, po touchdownu AI v jejím tahu a po poločase za posledním tahem AI hra stála (nikdo na tahu nic nesměl).
 */
final class RozestaveniAPolocasSAiTest extends TestCase
{
    private static function orchestrator(int $kostka): GameOrchestrator
    {
        return new GameOrchestrator(PravidlaHry::nove(), new FixedDiceRoller(array_fill(0, 2000, $kostka)), new GreedyAICoach());
    }

    /** Hráči na hřišti a mimo ně do počtu 11 na tým. */
    private static function zapas(GameStateBuilder $b, int $domaciNaHristi, int $hosteNaHristi): GameState
    {
        for ($i = $domaciNaHristi; $i < 11; $i++) {
            $b = $b->addOffPitchPlayer(TeamSide::HOME);
        }
        for ($i = $hosteNaHristi; $i < 11; $i++) {
            $b = $b->addOffPitchPlayer(TeamSide::AWAY);
        }

        return $b->build()->withAiTeam(TeamSide::AWAY);
    }

    private static function cekaNaRozestaveniCloveka(GameState $s): void
    {
        self::assertSame(GamePhase::SETUP, $s->getPhase());
        self::assertSame(TeamSide::HOME, $s->getActiveTeam(), 'na tahu kouč-člověk');
        self::assertSame([], $s->getPlayersOnPitch(TeamSide::HOME), 'člověk se rozestaví sám');
        self::assertCount(11, $s->getPlayersOnPitch(TeamSide::AWAY), 'AI (kopající) už stojí');
    }

    /** Člověk zatlačí nosiče AI do své koncové zóny ⇒ touchdown AI v tahu člověka; AI kope, rozestaví se první. */
    public function testTouchdownAiVTahuClovekaCloveRozestaviSam(): void
    {
        $s = self::zapas((new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 2, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 1, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 1, 6, id: 3)
            ->addPlayer(TeamSide::HOME, 1, 8, id: 4)
            ->withBallCarried(2), 3, 1);
        $o = self::orchestrator(3);   // kostky bloku Pushed

        $blok = $o->executeAction($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2, 'followUp' => false])['state'];
        $po = $o->executeAction($blok, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0])['state'];

        self::assertSame(1, $po->getAwayTeam()->getScore(), 'fixtura: touchdown AI');
        self::cekaNaRozestaveniCloveka($po);
    }

    /** AI doběhne s míčem v kole do koncové zóny ⇒ rozestaví se a na tahu je člověk (dřív hra stála v SETUP na tahu AI). */
    public function testTouchdownAiVJejimTahuHraNestoji(): void
    {
        $s = self::zapas((new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 2, id: 1)
            ->addPlayer(TeamSide::AWAY, 2, 7, id: 2)
            ->withBallCarried(2), 1, 1);

        $po = self::orchestrator(4)->executeAction($s, ActionType::END_TURN, [])['state'];

        self::assertSame(1, $po->getAwayTeam()->getScore(), 'fixtura: touchdown AI');
        self::cekaNaRozestaveniCloveka($po);
    }

    /**
     * Poslední kolo poločasu hraje AI (domácí přijímali úvodní výkop ⇒ hrají první) — po něm poločas proběhne a ve druhém
     * kope člověk, rozestavuje se první (dřív zůstala fáze HALF_TIME bez pokračování).
     */
    public function testPolocasPoPoslednimTahuAiProbehne(): void
    {
        $s = self::zapas((new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 2, id: 1)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->withBallCarried(1), 1, 1);
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(8))->withAwayTeam($s->getAwayTeam()->withTurnNumber(7));

        $po = self::orchestrator(4)->executeAction($s, ActionType::END_TURN, [])['state'];

        self::assertSame(2, $po->getHalf());
        self::assertSame(GamePhase::SETUP, $po->getPhase());
        self::assertSame(TeamSide::HOME, $po->getKickingTeam(), 'úvodní výkop kopali hosté ⇒ teď domácí');
        self::assertSame(TeamSide::HOME, $po->getActiveTeam(), 'kopající se rozestavuje první');
    }

    /**
     * Ř. 1015-1017: kopající druhého poločasu určuje úvodní výkop, ne poslední touchdown. Úvodní výkop kopali hosté,
     * v prvním poločase naposled skórovali domácí (kopou další drive) ⇒ ve druhém kopou domácí. Dřív hosté (soupeř
     * posledního kopajícího).
     */
    public function testDruhyPolocasKopeKdoNekopalUvodniVykop(): void
    {
        $s = (new GameStateBuilder())->build()->withKickingTeam(TeamSide::HOME)->withUvodniKopajici(TeamSide::AWAY);

        $po = (new GameFlowResolver(new FixedDiceRoller([])))->resolveHalfTime($s)['state'];

        self::assertSame(TeamSide::HOME, $po->getKickingTeam());
        self::assertSame(TeamSide::HOME, $po->getActiveTeam());
    }

    /** Úvodní výkop zapíše první výkop zápasu; další výkop (po touchdownu, jiný kopající) ho nemění. */
    public function testUvodniVykopZapiseJenPrvniVykop(): void
    {
        $r = new ActionResolver(new FixedDiceRoller(array_fill(0, 400, 4)));
        $vykop = static function (GameState $s) use ($r): GameState {
            $s = $r->resolve($s, ActionType::AUTO_SETUP, [])->getNewState();

            return $r->resolve($s, ActionType::END_SETUP, [])->getNewState();   // soupeře rozestaví šablona, výkop
        };
        $s = $vykop(self::novyZapas());
        self::assertSame(TeamSide::AWAY, $s->getUvodniKopajici());

        $znovu = $vykop((new GameFlowResolver(new FixedDiceRoller([])))->resetPlayersForSetup($s)->zacatekRozestaveni(TeamSide::HOME));

        self::assertSame(TeamSide::HOME, $znovu->getKickingTeam(), 'fixtura: druhý výkop kopou domácí');
        self::assertSame(TeamSide::AWAY, $znovu->getUvodniKopajici());
    }

    /** Zápas dvou koučů-lidí: kdo ukončí rozestavení první, předá tah soupeři — ten se rozestaví sám (dřív šablonou). */
    public function testDvaKouciKazdySeRozestaviSam(): void
    {
        $s = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::AWAY);
        foreach ([[13, 6], [13, 7], [13, 8]] as [$x, $y]) {
            $s = $s->addPlayer(TeamSide::AWAY, $x, $y);
        }
        $s = $s->addOffPitchPlayer(TeamSide::HOME)->build();
        $r = new ActionResolver(new FixedDiceRoller(array_fill(0, 200, 4)));
        $r->setHumanSides([TeamSide::HOME, TeamSide::AWAY]);

        $po = $r->resolve($s, ActionType::END_SETUP, [])->getNewState();

        self::assertSame(GamePhase::SETUP, $po->getPhase());
        self::assertSame(TeamSide::HOME, $po->getActiveTeam());
        self::assertSame([], $po->getPlayersOnPitch(TeamSide::HOME));
    }

    /** Začátek zápasu proti AI: domácí přijímají ⇒ AI kope a rozestaví se první, na tahu je člověk. */
    public function testZacatekZapasuAiSeRozestaviPrvni(): void
    {
        self::cekaNaRozestaveniCloveka(self::orchestrator(4)->zacatekZapasu(self::novyZapas()->withAiTeam(TeamSide::AWAY))['state']);
    }

    /** Nový zápas (`GameState::create`, přijímají domácí) s 11 hráči na tým mimo hřiště. */
    private static function novyZapas(): GameState
    {
        $b = new GameStateBuilder();
        for ($i = 0; $i < 11; $i++) {
            $b = $b->addOffPitchPlayer(TeamSide::HOME)->addOffPitchPlayer(TeamSide::AWAY);
        }
        $tym = static fn(TeamSide $t): TeamStateDTO => TeamStateDTO::create($t === TeamSide::HOME ? 1 : 2, $t->value, 'Human', $t, 2);

        return GameState::create(1, $tym(TeamSide::HOME), $tym(TeamSide::AWAY), $b->build()->getPlayers(), TeamSide::HOME);
    }
}
