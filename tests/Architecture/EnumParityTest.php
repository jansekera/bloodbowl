<?php

declare(strict_types=1);

namespace App\Tests\Architecture;

use App\Enum\ActionType;
use App\Enum\BlockDiceFace;
use App\Enum\CasualtyResult;
use App\Enum\GamePhase;
use App\Enum\KickoffEvent;
use App\Enum\PassRange;
use App\Enum\PlayerState;
use App\Enum\SkillCategory;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Enum\Weather;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * R47 (sobotní dávka, plán evidence/pravidla_a_postupy_20261205.md; zavedeno 2.1.2027): výčty PHP a C++ enginu se
 * shodují. Dovednost, stav hráče nebo akce přidaná jen do jednoho enginu je první krok k rozdílu pravidel, který najde
 * až ruční audit parity. Test čte `engine/include/bb/enums.h` (C++ nemá s PHP most) a porovnává:
 * - JMÉNA, převedená na VELKÁ_S_PODTRŽÍTKY (C++ KickoffEvent GET_THE_REF × PHP GetTheRef, SkillName MightyBlow);
 * - POŘADÍ (po vynechání známých rozdílů) — enums.h u SkillName píše „Order matches PHP enum“ a C++ indexuje
 *   dovednosti pořadím (bitset);
 * - HODNOTY u výčtů, které jsou v PHP číselné (KickoffEvent = hod 2D6; P69: 7 a 8 byly prohozené v obou enginech a opravovaly se zvlášť — PHP o 15 dní dřív).
 *
 * Vynechané výčty: RollType, RollCategory, PlayerAccess, PlayerStatus, TeamStatus nemají C++ protějšek (web, liga).
 * GameEventType × C++ `GameEvent::Type` (game_event.h) se liší záměrně i nezáměrně — rozhodnutí v úkolu P468.
 */
final class EnumParityTest extends TestCase
{
    private const string HEADER = __DIR__ . '/../../engine/include/bb/enums.h';

    /**
     * Známé rozdíly (jména ve tvaru VELKÁ_S_PODTRŽÍTKY). Každý s důvodem; nový rozdíl sem jde jen s řádkem v knize.
     *
     * @var array<string, array{jenPhp: list<string>, jenCpp: list<string>}>
     */
    private const array VYJIMKY = [
        'ActionType' => [
            'jenPhp' => [
                // PHP engine: hráč se VĚDOMĚ neaktivuje (bez kontroly Bone Head aj., ActionType.php). C++ hráče, který
                // nic nedělá, prostě neaktivuje — aktivace je tam sama akce, „nic“ nepotřebuje vlastní hodnotu.
                'STAND_PAT',
                // Web: volby a odpovědi kouče-člověka. C++ se kouče ptá přes CoachQuestion/CoachAnswer
                // (coach_choice.h), ne akcí.
                'CHOOSE_BLOCK_DIE', 'REROLL_BLOCK', 'AUTO_SETUP', 'RESOLVE_REROLL', 'RESOLVE_APOTHECARY',
                'RESOLVE_GRAB', 'RESOLVE_STAND_FIRM', 'RESOLVE_DIVING_CATCH', 'RESOLVE_BOMB_RETHROW', 'RESOLVE_REFEREE',
                'RESOLVE_BLOCK_DIE', 'RESOLVE_JUGGERNAUT', 'RESOLVE_PILING_ON', 'RESOLVE_WRESTLE', 'RESOLVE_SIDE_STEP',
                'RESOLVE_VOLBA',
            ],
            // Leap je v PHP krok pohybu (MoveHandler, `isLeap()`), v C++ samostatná akce (F12, 24.08.2026).
            'jenCpp' => ['LEAP'],
        ],
        // SKILL_COUNT je v C++ mez pole, ne dovednost.
        'SkillName' => ['jenPhp' => [], 'jenCpp' => ['SKILL_COUNT']],
    ];

    /**
     * @return iterable<string, array{string, class-string<\UnitEnum>}>
     */
    public static function dvojice(): iterable
    {
        foreach ([
            TeamSide::class, PlayerState::class, GamePhase::class, ActionType::class, SkillName::class,
            SkillCategory::class, BlockDiceFace::class, PassRange::class, CasualtyResult::class, Weather::class,
            KickoffEvent::class,
        ] as $php) {
            $jmeno = (new \ReflectionClass($php))->getShortName();
            yield $jmeno => [$jmeno, $php];
        }
    }

    /**
     * @param class-string<\UnitEnum> $php
     */
    #[DataProvider('dvojice')]
    public function testVycetMaVObouEnginechTataJmenaPoradiAHodnoty(string $cpp, string $php): void
    {
        $header = file_get_contents(self::HEADER);
        self::assertIsString($header);
        $cppPolozky = self::cppPolozky($header, $cpp);
        self::assertNotSame([], $cppPolozky, "pozitivní kontrola: výčet {$cpp} se v enums.h našel");

        $phpPolozky = [];
        foreach ($php::cases() as $case) {
            $phpPolozky[self::norm($case->name)] = $case instanceof \BackedEnum && is_int($case->value) ? $case->value : null;
        }
        $vyjimka = self::VYJIMKY[$cpp] ?? ['jenPhp' => [], 'jenCpp' => []];

        self::assertSame(
            $vyjimka,
            self::rozdil(array_keys($phpPolozky), array_keys($cppPolozky)),
            "{$cpp}: jména v PHP a C++ se liší jinak, než uvádí VYJIMKY",
        );
        $spolecnePhp = array_values(array_diff(array_keys($phpPolozky), $vyjimka['jenPhp']));
        $spolecneCpp = array_values(array_diff(array_keys($cppPolozky), $vyjimka['jenCpp']));
        self::assertSame($spolecneCpp, $spolecnePhp, "{$cpp}: pořadí jmen v PHP a C++ se liší");

        $cislaPhp = array_filter($phpPolozky, static fn(?int $v): bool => $v !== null);
        if ($cislaPhp !== []) {
            self::assertSame(
                $cislaPhp,
                array_intersect_key($cppPolozky, $cislaPhp),
                "{$cpp}: číselné hodnoty v PHP a C++ se liší",
            );
        }
    }

    public function testCteniNajdeRozdilJmenaPoradiIHodnoty(): void
    {
        $hlavicka = "enum class Vzor : uint8_t {\n    ALPHA = 2, // komentář, s čárkou\n    /* BETA, */ GAMMA,\n"
            . "    DeltaEpsilon = 7\n};";
        self::assertSame(
            ['ALPHA' => 2, 'GAMMA' => 3, 'DELTA_EPSILON' => 7],
            self::cppPolozky($hlavicka, 'Vzor'),
            'komentáře se neberou jako jména; hodnota bez `=` pokračuje o 1; CamelCase → VELKÁ_S_PODTRŽÍTKY',
        );
        self::assertSame(
            ['jenPhp' => ['DELTA'], 'jenCpp' => ['GAMMA']],
            self::rozdil(['ALPHA', 'DELTA'], ['ALPHA', 'GAMMA']),
            'pozitivní kontrola: rozdíl jmen v obou směrech se pozná',
        );
        self::assertSame('GET_THE_REF', self::norm('GetTheRef'));
        self::assertSame('THROW_A_ROCK', self::norm('ThrowARock'));
        self::assertNotSame(self::norm('GETTHE_REF'), self::norm('GET_THE_REF'), 'jiné dělení slov je jiné jméno');
    }

    /**
     * @return array<string, int> jméno (VELKÁ_S_PODTRŽÍTKY) → číselná hodnota v C++
     */
    private static function cppPolozky(string $header, string $enum): array
    {
        if (preg_match('/enum\s+class\s+' . preg_quote($enum, '/') . '\b[^{]*\{(.*?)\};/s', $header, $m) !== 1) {
            return [];
        }
        $telo = (string) preg_replace(['#/\*.*?\*/#s', '#//[^\n]*#'], '', $m[1]);
        $polozky = [];
        $dalsi = 0;
        foreach (explode(',', $telo) as $polozka) {
            if (preg_match('/^\s*([A-Za-z_]\w*)\s*(?:=\s*(\d+))?/', $polozka, $j) === 1) {
                $hodnota = isset($j[2]) ? (int) $j[2] : $dalsi;
                $polozky[self::norm($j[1])] = $hodnota;
                $dalsi = $hodnota + 1;
            }
        }

        return $polozky;
    }

    /**
     * @param list<string> $php
     * @param list<string> $cpp
     *
     * @return array{jenPhp: list<string>, jenCpp: list<string>}
     */
    private static function rozdil(array $php, array $cpp): array
    {
        return ['jenPhp' => array_values(array_diff($php, $cpp)), 'jenCpp' => array_values(array_diff($cpp, $php))];
    }

    /** MightyBlow / GetTheRef / GET_THE_REF → MIGHTY_BLOW / GET_THE_REF; hranice slov se zachová. */
    private static function norm(string $jmeno): string
    {
        return strtoupper((string) preg_replace('/(?<=[a-z0-9])(?=[A-Z])|(?<=[A-Z])(?=[A-Z][a-z])/', '_', $jmeno));
    }
}
