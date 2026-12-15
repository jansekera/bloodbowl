<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Stakes podle BB2016 (P374, uživatel 15. 12. 2026 „1 ano“). Ř. 8504-8508: „This player may add 1 to the Armour roll when
 * they make a Stab attack against any player playing for a Khemri, Necromantic, Undead or Vampire team.“ Ř. 8491-8492 (Stab):
 * „unmodified Armour roll (except for Stakes)“. Nic o bloku, faulu ani Regeneraci — dřív Stakes k brnění nepřidaly nic
 * a Regeneraci rušily. Stakes má v BB2016 jen star player Zara the Slayer (ř. 7708-7711: Stab, Stakes).
 */
final class StakesTest extends TestCase
{
    /** Domácí 1 (Stab + Stakes) na (5,5) bodne hosta 2 (AV 8, Regeneration) na (6,5); hosté = `$rasa`, bez lékárníka. */
    private static function stav(string $rasa, bool $stab = true): GameState
    {
        $skilly = $stab ? [SkillName::Stab, SkillName::Stakes] : [SkillName::Stakes];

        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, skills: $skilly, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 8, skills: [SkillName::Regeneration], id: 2)
            ->withAwayTeam(TeamStateDTO::create(2, 'Away', $rasa, TeamSide::AWAY, 2, hasApothecary: false))
            ->withBallOffPitch()
            ->build();
    }

    /** @param list<int> $kostky */
    private static function rana(GameState $s, array $kostky): GameState
    {
        return (new ActionResolver(new FixedDiceRoller($kostky)))
            ->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
    }

    /** Brnění 4+4 = 8 ≤ AV 8 by drželo; se Stakes 9 ⇒ prorazí (zranění 1+1 = omráčen). */
    public function testStabProtiNemrtvymPridaJednaKBrneni(): void
    {
        foreach (['Undead', 'Necromantic', 'Khemri', 'Vampire'] as $rasa) {
            self::assertSame(PlayerState::STUNNED, self::rana(self::stav($rasa), [4, 4, 1, 1])->requirePlayer(2)->getState(), $rasa);
        }
    }

    public function testStabProtiJineRaseNic(): void
    {
        self::assertSame(PlayerState::STANDING, self::rana(self::stav('Orc'), [4, 4, 1, 1])->requirePlayer(2)->getState());
    }

    /**
     * Běžný blok hráče se Stakes (bez Stab) proti nemrtvému: Stakes nic — Regenerace se hodí. Kostky 6,6 (Defender Down,
     * ST 4 vs 3 = 2 kostky), brnění 5+4 = 9 > 8, zranění 6+5 = casualty, D68 1,1, Regenerace 4 ⇒ do rezerv.
     */
    public function testNaBlokuStakesRegeneraciNerusi(): void
    {
        $po = self::rana(self::stav('Undead', stab: false), [6, 6, 5, 4, 6, 5, 1, 1, 4]);

        self::assertSame(PlayerState::OFF_PITCH, $po->requirePlayer(2)->getState(), 'Regenerace 4+ ⇒ rezervy');
    }
}
