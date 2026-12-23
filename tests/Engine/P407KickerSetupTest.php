<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\Formation;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P407b (uživatel 23.12.2026): kopající tým staví hráče s Kick na nejhlubší pole mimo lajnu a křídlo (ř. 8207-8209),
 * parita s C++ buildTeam. Formation::basic dává hráče v pořadí — první tři na lajnu; kopáč je tu první v pořadí.
 */
final class P407KickerSetupTest extends TestCase
{
    private function tym(TeamSide $kope, int $kopacNa = 1, int $hracu = 11, TeamSide $strana = TeamSide::HOME): \App\DTO\GameState
    {
        $b = new GameStateBuilder();
        for ($i = 1; $i <= $hracu; $i++) {
            $b->addOffPitchPlayer($strana, skills: $i === $kopacNa ? [SkillName::Kick] : [], id: $i);
        }

        return $b->build()->withKickingTeam($kope);
    }

    private function hrac(\App\DTO\GameState $s, int $id): \App\DTO\MatchPlayerDTO
    {
        $p = $s->getPlayer($id);
        self::assertNotNull($p);

        return $p;
    }

    public function testKopajiciKopacStojiNejhlubeMimoLajnuAKridlo(): void
    {
        $s = Formation::place($this->tym(TeamSide::HOME), TeamSide::HOME, Formation::basic(TeamSide::HOME));
        $pos = $this->hrac($s, 1)->requirePosition();
        self::assertSame(4, $pos->getX(), 'nejhlubší řada (x 4)');
        self::assertFalse($pos->isInWideZone());
        self::assertNotSame(TeamSide::HOME->lajna(), $pos->getX());
        $naHristi = 0;
        foreach ($s->getPlayersOnPitch(TeamSide::HOME) as $p) {
            $naHristi++;
        }
        self::assertSame(11, $naHristi);
    }

    public function testPrijimajiciTymPoradiNemeni(): void
    {
        // pozitivní kontrola: bez výkopu stojí hráč 1 tam, kam ho dává pořadí — na lajně
        $s = Formation::place($this->tym(TeamSide::AWAY), TeamSide::HOME, Formation::basic(TeamSide::HOME));
        self::assertSame(TeamSide::HOME->lajna(), $this->hrac($s, 1)->requirePosition()->getX());
    }

    public function testKopacNaLavicceVystridaPosledniho(): void
    {
        $s = Formation::place($this->tym(TeamSide::HOME, kopacNa: 13, hracu: 13), TeamSide::HOME, Formation::basic(TeamSide::HOME));
        $pos = $this->hrac($s, 13)->getPosition();
        self::assertNotNull($pos, 'kopáč z lavičky jde na hřiště');
        self::assertSame(4, $pos->getX());
        self::assertFalse($pos->isInWideZone());
    }

    /**
     * Kontrola P407b LOW-2: obě strany, kopáč na různých místech pořadí, i na lavičce, a formace „jen lajna + hluboko“
     * (tvar LearningAICoach: x 4 / 21 vzadu u středu).
     *
     * @return iterable<string, array{TeamSide, int, int, string}>
     */
    public static function pripady(): iterable
    {
        foreach ([TeamSide::HOME, TeamSide::AWAY] as $s) {
            foreach ([1, 3, 6, 11, 13] as $kopac) {
                foreach (['basic', 'learning'] as $f) {
                    yield "{$s->value} kopáč {$kopac} {$f}" => [$s, $kopac, 13, $f];
                }
            }
            yield "{$s->value} jen 6 hráčů" => [$s, 6, 6, 'basic'];
        }
    }

    /** @return list<Position> */
    private static function formace(TeamSide $s, string $f): array
    {
        if ($f === 'basic') {
            return Formation::basic($s);
        }
        $los = $s->lajna();
        $mid = $s === TeamSide::HOME ? 8 : 17;
        $back = $s === TeamSide::HOME ? 4 : 21;

        return [
            new Position($los, 6), new Position($los, 7), new Position($los, 8),
            new Position($mid, 4), new Position($mid, 6), new Position($mid, 8), new Position($mid, 10),
            new Position($back, 5), new Position($back, 6), new Position($back, 8), new Position($back, 9),
        ];
    }

    #[DataProvider('pripady')]
    public function testKopacNejhloubeVsude(TeamSide $s, int $kopac, int $hracu, string $f): void
    {
        $pole = self::formace($s, $f);
        $st = Formation::place($this->tym($s, $kopac, $hracu, $s), $s, $pole);
        $pos = $this->hrac($st, $kopac)->getPosition();
        self::assertNotNull($pos, 'kopáč na hřišti');
        self::assertFalse($pos->isInWideZone());
        self::assertNotSame($s->lajna(), $pos->getX());
        $nejhloub = 0;
        $naHristi = 0;
        foreach ($st->getPlayersOnPitch($s) as $p) {
            $nejhloub = max($nejhloub, abs($p->requirePosition()->getX() - $s->lajna()));
            $naHristi++;
        }
        self::assertSame($nejhloub, abs($pos->getX() - $s->lajna()), 'kopáč nejhlouběji');
        self::assertSame(min($hracu, count($pole)), $naHristi);
    }
}
