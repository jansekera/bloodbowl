<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use PHPUnit\Framework\TestCase;

/**
 * P444 (31.12.2026): `cli/diag_blitz_continuation_20260930.php` je `cli/simulate.php` + čítač pokračování blitzu (P81).
 *   Dřív ruční kopie simulace, která zastarala (volala `getBlitzContinuationPlayerId()`, od P296 pryč ⇒ pád v 1. hře).
 *   Strážný test: bez řádků a bloků označených `DIAG P444` je skript od `require_once` dál shodný se `simulate.php`
 *   ⇒ změna simulace se do diagnostiky musí přenést, jinak test selže. Prázdné řádky se neporovnávají (obě strany).
 */
final class DiagBlitzContinuationSouladTest extends TestCase
{
    /** Předpona jednotky, která je sama nálezem (chyba značek bloku). */
    private const string CHYBA = "\0chyba: ";

    private const string ZACATEK = "require_once __DIR__ . '/../vendor/autoload.php';";

    /** Proměnné čítače, do kterých smí označený kód zapisovat (nová ⇒ doplnit sem). */
    private const array PROMENNE_CITACE = ['blitzer', 'poRaneBlitzu', 'otevreny', 'udalost'];

    /**
     * Volání, která označený kód smí (nová čtecí funkce nebo proměnná čítače ⇒ doplnit sem / do `PROMENNE_CITACE`): jen čtení stavu a výpis (nic, co hází kostkou, ptá se AI nebo mění stav).
     */
    private const array POVOLENA_VOLANI = ['openMovePlayerId', 'getActiveTeam', 'getEvents', 'getType', 'getData', 'nullableInt', 'fwrite', 'sprintf'];

    public function testDiagnostikaJeSimulacePlusOznacenyCitac(): void
    {
        $simulace = self::bezDiag(self::odZacatku(self::precti('simulate.php')));   // bez prázdných řádků, jako diag
        $diag = self::bezDiag(self::odZacatku(self::precti('diag_blitz_continuation_20260930.php')));

        self::assertSame($simulace, $diag, 'diag_blitz_continuation bez řádků DIAG P444 se liší od simulate.php');
    }

    public function testPromenneCitaceSimulaceNepouziva(): void
    {
        // Zápis do `$blitzer` … je povolen podle jména — kdyby simulace začala proměnnou téhož jména používat, označený
        //   kód by ji tiše přepsal (9. kolo kontroly P444).
        $simulace = self::precti('simulate.php');
        foreach (self::PROMENNE_CITACE as $jmeno) {
            self::assertSame(0, preg_match('/\\$' . $jmeno . '\\b/', $simulace), "simulate.php používá \${$jmeno}");
        }
    }

    public function testHlavickaJeJenDeklaraceADocblock(): void
    {
        $text = self::precti('diag_blitz_continuation_20260930.php');
        $hlavicka = substr($text, 0, (int) strpos($text, self::ZACATEK));

        self::assertSame("<?php\ndeclare(strict_types=1);", self::bezDocblocku($hlavicka), 'před require_once smí být jen <?php, declare a docblock');
    }

    public function testOznacenyKodZapisujeJenDoCitacu(): void
    {
        $zakazane = self::kontrola(self::precti('diag_blitz_continuation_20260930.php'));

        self::assertSame([], $zakazane, 'označený kód DIAG P444 mění něco mimo čítač');
    }

    public function testCelySouborJePlatnyAZnackyNejsouVKomentari(): void
    {
        self::assertSame([], self::znackyVKomentari(self::precti('diag_blitz_continuation_20260930.php')));
    }

    public function testZnackaVDocblockuJeNalez(): void
    {
        $text = "<?php\n/**\n * popis\n// */ mt_srand(42); /*   // DIAG P444\n */\n\$a = 1;   // DIAG P444\n";

        self::assertSame(['řádek 4 je uvnitř komentáře nebo řetězce'], self::znackyVKomentari($text));
    }

    /** @return iterable<string, array{string}> značka uvnitř řetězce (7. kolo kontroly P444) */
    public static function znackyVRetezci(): iterable
    {
        yield 'heredoc, poslední řádek s interpolací' => ["<?php\n\$s = <<<EOT\na\n{\$x}   // DIAG P444\nEOT;\n"];
        yield 'nowdoc jednořádkový' => ["<?php\n\$s = <<<'EOT'\nb   // DIAG P444\nEOT;\n"];
        yield 'nowdoc se začátkem bloku' => ["<?php\n\$s = <<<'EOT'\n// DIAG P444 začátek\nEOT;\n"];
        yield 'řetězec s interpolací' => ["<?php\n\$s = \"a\n\$x   // DIAG P444\n\";\n"];
    }

    #[\PHPUnit\Framework\Attributes\DataProvider('znackyVRetezci')]
    public function testZnackaVRetezciJeNalez(string $text): void
    {
        self::assertNotSame([], self::znackyVKomentari($text));
    }

    public function testNeplatnySouborJeNalez(): void
    {
        self::assertSame(1, preg_match('/^soubor není platné PHP/', self::znackyVKomentari("<?php\n\$a = [\n\$b = 1;   // DIAG P444\n")[0] ?? ''));
    }

    public function testKontrolaZapisuNajdeZasahDoSimulace(): void
    {
        $kod = "        \$maxTurnActions = 5;   // DIAG P444\n// DIAG P444 začátek\n\$decision = ['action' => 1];\nreturn;\nDiagP444::\$rany++;\n\$blitzer = null;\nif (\$a === \$b) {}\n// DIAG P444 konec\n";

        self::assertSame(['$maxTurnActions', '$decision', 'return'], self::kontrola($kod));
    }

    /** @return iterable<string, array{string}> zásahy, které 3. kolo kontroly P444 propašovalo přes regex */
    public static function zasahy(): iterable
    {
        yield 'destrukturování' => ['[$state] = [1];'];
        yield 'list()' => ['list($state) = [1];'];
        yield '??=' => ['$turnActions ??= 0;'];
        yield 'reference přes povolenou' => ['$otevreny = &$turnActions;'];
        yield 'kostka' => ['$dice->rollD6();'];
        yield 'mt_rand' => ['mt_rand();'];
        yield 'dotaz na AI' => ['$ai->decideAction($state, $rules);'];
        yield 'foreach as' => ['foreach ([$state] as $state) {}'];
        yield '++ před' => ['++$turnActions;'];
        yield 'throw' => ['throw new \\LogicException();'];
        yield '// v řetězci' => ["fwrite(STDERR, '//'); \$turnActions = 0;"];
        yield 'array_push' => ["array_push(\$decision['params'], 1);"];
        yield 'vlastnost' => ['$state->foo = 1;'];
        yield 'global' => ['global $turnActions;'];
        yield 'destrukturování s povolenou' => ['[$otevreny, $turnActions] = [1, 2];'];
        yield 'prvek pole' => ["\$decision['params']['x'] = 1;"];
        yield 'reference ve foreach' => ['foreach ($pole as &$otevreny) {}'];
        // 4. kolo kontroly P444
        yield 'foreach klíč => cíl' => ['foreach ([1] as $udalost => $turnActions) {}'];
        yield 'foreach klíč => &cíl' => ['foreach ($pole as $k => &$turnActions) {}'];
        yield 'catch' => ['try { $a = 1; } catch (\\Exception $turnActions) {}'];
        yield 'proměnná proměnná' => ['$$otevreny = 0;'];
        yield 'volání přes proměnnou' => ['$udalost();'];
        yield 'volání přes pole' => ["[\$dice, 'rollD6']();"];
        yield 'plně kvalifikované volání' => ['\\mt_rand();'];
        yield 'if bez závorek' => ['if ($blitzer === -1)'];
        yield 'otevřený if' => ['if (false) {'];
        yield 'zavírací závorka' => ['}'];
        yield 'otevřený komentář' => ['/*'];
        yield 'otevřený docblock' => ['/**'];
        yield 'konec PHP' => ['?>'];
        yield 'echo' => ['echo 1;'];
        yield 'print' => ['print 1;'];
        yield 'fwrite na stdout' => ["fwrite(STDOUT, 'x');"];
        yield 'yield' => ['yield 1;'];
        yield 'návěští goto' => ['goto konec;'];
        yield 'otevřený řetězec' => ["fwrite(STDERR, 'x"];
        yield 'while' => ['while (false) {}'];
        // 5. kolo kontroly P444 — neúplný příkaz spojený s neoznačeným řádkem
        yield 'klíč v poli výsledku' => ["'diagRany' => DiagP444::\$rany,"];
        yield 'klíč v destrukturování voleb' => ["'tv' => \$numMatches,"];
        yield 'výraz pokračuje dalším řádkem' => ['$otevreny = false &&'];
        yield 'výraz s and' => ['$otevreny = false and'];
        // 6. kolo kontroly P444
        yield 'const mimo třídu' => ["const RACE_ROSTERS = ['Human' => []];"];
        yield 'statická vlastnost cizí třídy' => ['RulesEngine::$blitzer = 1;'];
        yield 'vlastnost čítače mimo třídu' => ['public static int $turnActions = 0;'];
        // 7. kolo kontroly P444
        yield 'jméno metody výrazem' => ["\$ai->{'decideAction'}(\$state, \$rules);"];
        yield 'static proměnná' => ['static $maxTurnActions;'];
        yield 'use const as' => ['use const DEVELOPED_ROSTERS as RACE_ROSTERS;'];
        yield '++ na prvek pole simulace' => ["\$decision['params']['playerId']++;"];
        // 8. kolo kontroly P444
        yield 'volání přes řetězec' => ["'mt_rand'();"];
        yield 'volání přes řetězec v uvozovkách' => ['"mt_rand"();'];
        yield 'volání přes řetězec v přiřazení' => ["\$otevreny = 'array_rand'([1, 2]);"];
        yield 'volání přes magickou konstantu' => ['__FUNCTION__();'];
        yield 'volání statické metody řetězcem' => ["'App\\\\AI\\\\X::y'();"];
        // 9. kolo kontroly P444
        yield '++ na vlastnost povolené proměnné' => ['++$udalost->foo;'];
        yield '-- na vlastnost' => ['--$otevreny->x;'];
        yield '++ na prvek pole povolené proměnné' => ['++$blitzer[0];'];
        yield 'foreach do vlastnosti' => ['foreach ([1] as $udalost->foo) {}'];
        yield 'alias stavu a ++ vlastnosti' => ['$udalost = $state; ++$udalost->turnActions;'];
        yield 'blok začínající {' => ['{ }'];
        // 10. kolo kontroly P444
        yield 'vlastnost se jménem v proměnné čítače' => ['$state->$blitzer = 1;'];
        yield 'vlastnost se jménem v proměnné ++' => ['$state->$blitzer++;'];
        yield 'vlastnost se jménem v proměnné .=' => ['$state->$otevreny .= "x";'];
        yield 'vlastnost prvku pole čítače' => ['++DiagP444::$x[$blitzer]->y;'];
    }

    #[\PHPUnit\Framework\Attributes\DataProvider('zasahy')]
    public function testKontrolaNajdeZasah(string $radek): void
    {
        self::assertNotSame([], self::kontrola($radek . '   // DIAG P444'), $radek);
    }

    /** @return iterable<string, array{string, string}> chyby značek bloku */
    public static function chybneZnacky(): iterable
    {
        yield 'vnořený začátek' => ["// DIAG P444 začátek\n\$turnActions = 0;\n// DIAG P444 začátek\nDiagP444::\$rany++;\n// DIAG P444 konec\n", 'vnořený začátek'];
        yield 'konec bez začátku' => ["\$a = 1;\n// DIAG P444 konec\n", 'konec bloku DIAG P444 bez začátku'];
        yield 'neuzavřený blok' => ["// DIAG P444 začátek\nDiagP444::\$rany++;\n", 'neuzavřený blok'];
    }

    #[\PHPUnit\Framework\Attributes\DataProvider('chybneZnacky')]
    public function testChybneZnackyJsouNalez(string $text, string $hlaseni): void
    {
        self::assertStringContainsString($hlaseni, implode(' | ', self::kontrola($text)));
    }

    public function testKontrolaPropustiCitac(): void
    {
        $kod = "// DIAG P444 začátek\nfinal class DiagP444\n{\n    public const int MAX = 1;\n    public static int \$rany = 0;\n    public static array \$podleTypu = [];\n    public static ?int \$posledni = null;\n    public static int \$a = 0, \$b = 0;\n}\n"
            . "if (\$a === 1) {\n} else if (\$a === 2) {\n}\n"
            . "DiagP444::\$podleTypu[\$udalost->getType()] = 1;\n"
            . "DiagP444::\$podleTypu[\$udalost->getType()]++;\n++DiagP444::\$rany;\n++\\DiagP444::\$rany;\nfwrite(\\STDERR, 'x');\n"
            . "\$otevreny = \$state->openMovePlayerId();\nDiagP444::\$rany++;\nforeach (\$result->getEvents() as \$udalost) {}\n"
            . "\$blitzer = Raw::nullableInt(\$udalost->getData(), 'attackerId');\nfwrite(STDERR, sprintf('%d', DiagP444::\$rany));\n// DIAG P444 konec\n";

        self::assertSame([], self::kontrola($kod));
    }

    public function testFiltrOdstraniJenOznaceneRadky(): void
    {
        $text = "a\nb   // DIAG P444\n// DIAG P444 začátek\nc\n// DIAG P444 konec\n\nd\n\ne\n";

        self::assertSame("a\nd\ne", self::bezDiag($text));
    }

    private static function precti(string $soubor): string
    {
        $text = file_get_contents(__DIR__ . '/../../cli/' . $soubor);
        self::assertIsString($text, $soubor);

        return $text;
    }

    private static function odZacatku(string $text): string
    {
        $pozice = strpos($text, self::ZACATEK);
        self::assertNotFalse($pozice, 'chybí ' . self::ZACATEK);

        return substr($text, $pozice);
    }

    /**
     * Celý soubor musí být platné PHP a každá značka (`// DIAG P444` na konci řádku, `začátek`, `konec`) musí být
     *   v tokenech celého souboru skutečný `//` komentář na svém řádku — ne text uvnitř komentáře, docblocku, řetězce,
     *   heredocu či nowdocu (7. kolo kontroly P444). Obsah bloku je pak v kontextu kódu: začíná za skutečnou značkou
     *   a sám se parsuje jako celé příkazy. (kontrola po jednotkách kontext nevidí: řádek „// konec-docblocku kód začátek-komentáře“ v docblocku je pro jednotku jen komentář,
     *   v souboru kód — 6. kolo kontroly P444).
     *
     * @return list<string>
     */
    private static function znackyVKomentari(string $text): array
    {
        try {
            $tokeny = token_get_all($text, TOKEN_PARSE);
        } catch (\ParseError $chyba) {
            return ['soubor není platné PHP: ' . $chyba->getMessage()];
        }
        $komentare = [];   // řádek ⇒ text `//` komentářů, které na něm v celém souboru opravdu začínají
        foreach ($tokeny as $t) {
            if (is_array($t) && $t[0] === T_COMMENT && str_starts_with($t[1], '//') === true) {
                $komentare[$t[2]][] = rtrim($t[1]);
            }
        }
        $nalezy = [];
        foreach (explode("\n", $text) as $index => $radek) {
            $orez = trim($radek);
            $znacka = match (true) {
                $orez === '// DIAG P444 začátek', $orez === '// DIAG P444 konec' => $orez,
                str_ends_with($orez, '// DIAG P444') === true => '// DIAG P444',
                default => null,
            };
            $skutecne = array_filter($komentare[$index + 1] ?? [], static fn(string $k): bool => $znacka !== null && str_ends_with($k, $znacka));
            if ($znacka !== null && $skutecne === []) {
                $nalezy[] = 'řádek ' . ($index + 1) . ' je uvnitř komentáře nebo řetězce';
            }
        }

        return $nalezy;
    }

    private static function bezDocblocku(string $text): string
    {
        $bez = (string) preg_replace('~/\*\*.*?\*/~s', '', $text);

        return implode("\n", array_values(array_filter(array_map('trim', explode("\n", $bez)), static fn(string $r): bool => $r !== '')));
    }

    /**
     * Jednotky označeného kódu: každý řádek s `// DIAG P444` na konci zvlášť a každý blok `začátek`…`konec` celý.
     *
     * @return list<string>
     */
    private static function jednotky(string $text): array
    {
        $jednotky = [];
        $blok = null;
        foreach (explode("\n", $text) as $radek) {
            $orez = trim($radek);
            if ($orez === '// DIAG P444 začátek') {
                if ($blok !== null) {
                    $jednotky[] = self::CHYBA . 'vnořený začátek bloku DIAG P444 (chybí konec)';   // 6. kolo kontroly
                }
                $blok = [];
                continue;
            }
            if ($orez === '// DIAG P444 konec') {
                $jednotky[] = $blok === null ? self::CHYBA . 'konec bloku DIAG P444 bez začátku' : implode("\n", $blok);
                $blok = null;
                continue;
            }
            if ($blok !== null) {
                $blok[] = $radek;
            } elseif (str_ends_with($orez, '// DIAG P444') === true) {
                $jednotky[] = $orez;
            }
        }
        if ($blok !== null) {
            $jednotky[] = self::CHYBA . 'neuzavřený blok DIAG P444';
        }

        return $jednotky;
    }

    /** @return list<string> nálezy ze všech jednotek označeného kódu */
    private static function kontrola(string $text): array
    {
        $nalezy = [];
        foreach (self::jednotky($text) as $jednotka) {
            if (str_starts_with($jednotka, self::CHYBA) === true) {
                $nalezy[] = substr($jednotka, strlen(self::CHYBA));
                continue;
            }
            // Jednotka musí být samostatně platný kód (celé příkazy): jinak se spojí se sousedními neoznačenými řádky —
            //   kontrola P444 (5. kolo): `'homeScore' => 0,   // DIAG P444` v poli výsledku, `$x = false &&` před
            //   `$totalActions++;` testem prošly a měnily zápas.
            try {
                self::assertNotSame([], token_get_all('<?php ' . $jednotka, TOKEN_PARSE));   // TOKEN_PARSE: při chybě syntaxe ParseError
            } catch (\ParseError $chyba) {
                $nalezy[] = 'neúplný příkaz: ' . $chyba->getMessage();
                continue;
            }
            if (str_starts_with(trim($jednotka), '{') === true) {
                $nalezy[] = 'jednotka začíná `{`';   // `{ }` mezi hlavičkou a tělem funkce simulace (9. kolo)
                continue;
            }
            $nalezy = [...$nalezy, ...self::zakazaneZapisy($jednotka)];
        }

        return $nalezy;
    }

    /**
     * Co označený kód dělá mimo čítač — nad tokeny PHP (komentáře i řetězce tokenizér odliší sám). Hlídá vyjmenované
     * formy; výčet není úplný (10 kol kontroly P444 pokaždé našlo další) — jistotu „diag = simulace“ dává jen párový běh:
     *   - zápis (`=`, `+=`, `??=`, `++`/`--` před i za proměnnou, `foreach … as $x`) do čehokoli mimo `DiagP444::$…` a
     *     proměnné čítače; zápis do vlastnosti (i `$obj->$jmeno`), prvku pole (kromě `DiagP444::$x[…]`) nebo
     *     destrukturováním (`[$a] =`, `list()`) — u `++`/`--` a `as` se prochází řetěz `->` `?->` `::` `[` za proměnnou;
     *   - reference `&`, `global`, `throw`, `return` / `continue` / `break` / `exit` / `goto` / `unset`, `new`;
     *   - volání funkce nebo metody mimo seznam čtecích (kostka, AI, `mt_rand` … by posunuly zápas) — za volání se
     *     bere každá `(` za čímkoli volatelným (jméno, proměnná, řetězec, magická konstanta, `)` `]` `}`), takže i
     *     `'mt_rand'()`, `$f()`, `->{'x'}()`; proměnná proměnná `$$x`, `fwrite` jinam než do `STDERR` (JSON na stdout má být shodný);
     *   - struktura, která by sáhla na neoznačené řádky kolem (výčet není úplný — jistotu dává párový běh):
     *     jednotka začínající `{`, nevyvážené `{}` / `()` / `[]` v jednotce, `if` / `foreach`
     *     bez `{`, neuzavřený komentář nebo řetězec, `?>`, `echo` / `print`, `yield`, `try` / `catch`, cykly, `switch`.
     * Deklarace vlastností `public static int $x = 0` ve třídě `DiagP444` je zápis do čítače.
     *
     * @return list<string>
     */
    private static function zakazaneZapisy(string $kod): array
    {
        $vsechny = token_get_all('<?php ' . $kod);
        $zakazane = [];
        foreach ($vsechny as $t) {
            if (is_array($t) && in_array($t[0], [T_COMMENT, T_DOC_COMMENT], true) === true && str_starts_with($t[1], '/*') && str_ends_with($t[1], '*/') === false) {
                $zakazane[] = 'neuzavřený komentář';
            }
        }
        foreach (['{' => '}', '(' => ')', '[' => ']'] as $otevrena => $zavrena) {
            $bilance = 0;
            foreach ($vsechny as $t) {
                $z = is_string($t) ? $t : (in_array($t[0], [T_CURLY_OPEN, T_DOLLAR_OPEN_CURLY_BRACES], true) === true ? '{' : '');
                $bilance += $z === $otevrena ? 1 : ($z === $zavrena ? -1 : 0);
                if ($bilance < 0) {
                    break;
                }
            }
            if ($bilance !== 0) {
                $zakazane[] = "nevyvážené {$otevrena}{$zavrena}";
            }
        }
        $tokeny = array_values(array_filter(
            $vsechny,
            static fn(array|string $t): bool => is_string($t) || in_array($t[0], [T_OPEN_TAG, T_WHITESPACE, T_COMMENT, T_DOC_COMMENT], true) === false,
        ));
        $text = static fn(int $i): string => isset($tokeny[$i]) === false ? '' : (is_string($tokeny[$i]) ? $tokeny[$i] : $tokeny[$i][1]);
        $druh = static fn(int $i): int|string => isset($tokeny[$i]) === false ? '' : (is_string($tokeny[$i]) ? $tokeny[$i]
            : (in_array($tokeny[$i][0], [T_AMPERSAND_FOLLOWED_BY_VAR_OR_VARARG, T_AMPERSAND_NOT_FOLLOWED_BY_VAR_OR_VARARG], true) === true ? '&' : $tokeny[$i][0]));
        $zapisy = ['=', T_PLUS_EQUAL, T_MINUS_EQUAL, T_MUL_EQUAL, T_DIV_EQUAL, T_CONCAT_EQUAL, T_MOD_EQUAL, T_COALESCE_EQUAL, T_POW_EQUAL, T_AND_EQUAL, T_OR_EQUAL, T_XOR_EQUAL, T_SL_EQUAL, T_SR_EQUAL];
        $zakazanePrikazy = [
            T_GLOBAL, T_THROW, T_RETURN, T_CONTINUE, T_BREAK, T_EXIT, T_GOTO, T_UNSET, T_LIST, T_NEW, T_EVAL, T_INCLUDE,
            T_INCLUDE_ONCE, T_REQUIRE, T_REQUIRE_ONCE, T_ECHO, T_PRINT, T_YIELD, T_YIELD_FROM, T_TRY, T_CATCH, T_FINALLY,
            T_FN, T_FUNCTION, T_WHILE, T_ENDWHILE, T_DO, T_FOR, T_ENDFOR, T_SWITCH, T_MATCH, T_DECLARE, T_HALT_COMPILER,
            T_CLOSE_TAG, T_INLINE_HTML, T_START_HEREDOC, T_ENCAPSED_AND_WHITESPACE, '"', '`',
        ];
        $konecZavorky = static function (int $i) use ($druh): int {   // index `)` k `(` na pozici $i
            $j = $i;
            $hloubka = 0;
            while ($druh($j) !== '') {
                $hloubka += $druh($j) === '(' ? 1 : ($druh($j) === ')' ? -1 : 0);
                if ($hloubka === 0) {
                    return $j;
                }
                $j++;
            }

            return $j;
        };
        $cil = static function (int $i) use ($text, $druh): string {
            $j = $i;
            while ($druh($j) === ']') {   // prvek pole: dohledat proměnnou před `[` (i `[…][…]`)
                for ($hloubka = 0; $druh($j) !== ''; $j--) {
                    $hloubka += $druh($j) === ']' ? 1 : ($druh($j) === '[' ? -1 : 0);
                    if ($hloubka === 0) {
                        break;
                    }
                }
                $j--;
            }
            if ($druh($j) !== T_VARIABLE) {
                return $j === $i ? ($text($i) === '' ? '?' : $text($i)) : '[…] =';   // vlastnost `->x`, destrukturování …
            }
            if ($druh($j - 1) === T_DOUBLE_COLON) {   // statická vlastnost: jen třídy čítačů
                return in_array($text($j - 2), ['DiagP444', '\\DiagP444'], true) ? 'DiagP444::' . $text($j) : $text($j - 2) . '::' . $text($j);
            }
            if (in_array($druh($j - 1), [T_OBJECT_OPERATOR, T_NULLSAFE_OBJECT_OPERATOR], true) === true) {
                return $text($j - 1) . $text($j);   // `$obj->$jmeno =` — vlastnost se jménem v proměnné (10. kolo)
            }

            return $j === $i ? $text($j) : $text($j) . '[…]';   // prvek pole proměnné simulace = zásah
        };
        // Cíl `++$x…` / `as $x…`: proměnná, za kterou je `->` `?->` `::` nebo `[`, je zápis do vlastnosti / prvku pole
        //   (9. kolo kontroly P444: `++$udalost->foo`, `++$blitzer[0]`, `as $udalost->foo` prošly) — nález, kromě
        //   prvku pole čítače `DiagP444::$x[…]`.
        $retez = static function (int $j) use ($druh, $text, $cil): string {
            $dalsi = $druh($j + 1);
            if ($druh($j) !== T_VARIABLE || in_array($dalsi, [T_OBJECT_OPERATOR, T_NULLSAFE_OBJECT_OPERATOR, T_DOUBLE_COLON, '['], true) === false) {
                return $cil($j);
            }
            $zaklad = $cil($j);

            if ($dalsi !== '[' || str_starts_with($zaklad, 'DiagP444::') === false) {
                return $text($j) . $text($j + 1) . '…';
            }
            $k = $j + 1;
            for (; $druh($k) === '['; $k++) {   // `DiagP444::$x[…][…]`, pak nesmí následovat `->` `?->` `::`
                for ($hloubka = 0; $druh($k) !== ''; $k++) {
                    $hloubka += $druh($k) === '[' ? 1 : ($druh($k) === ']' ? -1 : 0);
                    if ($hloubka === 0) {
                        break;
                    }
                }
            }

            return in_array($druh($k), [T_OBJECT_OPERATOR, T_NULLSAFE_OBJECT_OPERATOR, T_DOUBLE_COLON], true) === true ? $zaklad . '[…]' . $text($k) : $zaklad;
        };
        foreach (array_keys($tokeny) as $i) {
            $d = $druh($i);
            if (in_array($d, $zapisy, true) === true) {
                if (self::jeDeklaraceVeTride($druh, $text, $i) === true) {
                    continue;   // `public static <typ> $x = …` nebo `const X = …` ve třídě čítačů
                }
                $zakazane[] = $cil($i - 1);
                if ($text($i + 1) === '&') {
                    $zakazane[] = '&';
                }
            } elseif ($d === T_INC || $d === T_DEC) {
                $zakazane[] = match (true) {
                    in_array($druh($i - 1), [T_VARIABLE, ']'], true) === true => $cil($i - 1),   // $x++, $x[…]++
                    $druh($i + 2) === T_DOUBLE_COLON => $retez($i + 3),   // ++Trida::$x, ++DiagP444::$x[…]
                    default => $retez($i + 1),
                };
            } elseif ($d === T_AS) {
                for ($j = $i + 1; $druh($j) !== ')' && $druh($j) !== ''; $j++) {   // `as $k => $v`, `as &$v`
                    if ($druh($j) === T_VARIABLE || $druh($j) === '&' || $druh($j) === '[' || $druh($j) === T_LIST) {
                        $zakazane[] = $druh($j) === T_VARIABLE ? $retez($j) : $text($j);
                    }
                }
            } elseif (in_array($d, [T_IF, T_ELSEIF, T_FOREACH], true) === true) {
                if ($druh($konecZavorky($i + 1) + 1) !== '{') {
                    $zakazane[] = strtolower($text($i)) . ' bez {';
                }
            } elseif ($d === T_ELSE && $druh($i + 1) !== '{' && $druh($i + 1) !== T_IF) {
                $zakazane[] = 'else bez {';
            } elseif ($d === '$') {
                $zakazane[] = '$$';
            } elseif (in_array($d, [T_OBJECT_OPERATOR, T_NULLSAFE_OBJECT_OPERATOR, T_DOUBLE_COLON], true) === true && $druh($i + 1) === '{') {
                $zakazane[] = $text($i) . '{…}';   // `->{'decideAction'}()` — jméno metody výrazem (7. kolo)
            } elseif ($d === T_STATIC && self::vTrideDiag($druh, $text, $i) === false) {
                $zakazane[] = 'static mimo třídu DiagP444';   // `static $maxTurnActions;` (7. kolo)
            } elseif ($d === T_USE && ($druh($i + 2) !== ';' || in_array($druh($i + 1), [T_NAME_QUALIFIED, T_NAME_FULLY_QUALIFIED, T_STRING], true) === false)) {
                $zakazane[] = 'use jen ve tvaru `use Jmeno;`';   // `use const X as RACE_ROSTERS;` (7. kolo)
            } elseif ($d === T_STRING && $text($i) === 'fwrite' && in_array($text($i + 2), ['STDERR', '\\STDERR'], true) === false) {
                $zakazane[] = 'fwrite mimo STDERR';
            } elseif ($d === '&' && $druh($i + 1) === T_VARIABLE && in_array($druh($i - 1), ['(', ',', T_AS], true) === true) {
                $zakazane[] = '&';
            } elseif (in_array($d, $zakazanePrikazy, true) === true) {
                $zakazane[] = in_array($d, ['"', T_ENCAPSED_AND_WHITESPACE], true) === true ? 'řetězec s interpolací' : strtolower($text($i));
            }
        }
        // Volání = každá `(`, před kterou stojí něco volatelného (jméno, proměnná, řetězec `'mt_rand'()`, magická
        //   konstanta, `)` / `]` / `}`); projde jen jméno z `POVOLENA_VOLANI` (8. kolo kontroly P444: `'mt_rand'();`
        //   prošlo a změnilo zápas). Závorky za `if`, `isset`, `array`, operátorem, čárkou … voláním nejsou.
        $volatelne = [
            T_STRING, T_VARIABLE, ')', ']', '}', '"', T_CONSTANT_ENCAPSED_STRING, T_NAME_QUALIFIED, T_NAME_FULLY_QUALIFIED,
            T_NAME_RELATIVE, T_STATIC, T_FUNC_C, T_CLASS_C, T_METHOD_C, T_NS_C, T_TRAIT_C, T_DIR, T_FILE, T_LINE,
        ];
        foreach (array_keys($tokeny) as $i) {
            if ($druh($i) === '(' && in_array($druh($i - 1), $volatelne, true) === true
                && ($druh($i - 1) !== T_STRING || in_array($text($i - 1), self::POVOLENA_VOLANI, true) === false)) {
                $zakazane[] = $text($i - 1) . '()';
            }
        }

        return array_values(array_filter($zakazane, static fn(string $c): bool => self::povolenyZapis($c) === false));
    }

    /**
     * Přiřazení na pozici $i je deklarace vlastnosti (`static`, pak libovolný typ, pak proměnná) nebo konstanty
     *   **uvnitř třídy `DiagP444`** (mimo ni by `const RACE_ROSTERS = …` podvrhl soupisky — 6. kolo kontroly P444).
     *
     * @param \Closure(int): (int|string) $druh
     * @param \Closure(int): string $text
     */
    private static function jeDeklaraceVeTride(\Closure $druh, \Closure $text, int $i): bool
    {
        if (self::vTrideDiag($druh, $text, $i) === false) {
            return false;
        }
        if ($druh($i - 1) === T_VARIABLE && $druh($i - 2) === ',') {
            return true;   // `public static int $a = 0, $b = 0;` — další vlastnost téže deklarace ve třídě
        }
        if ($druh($i - 1) === T_VARIABLE) {
            $j = $i - 2;
            while (in_array($druh($j), [T_STRING, T_ARRAY, T_CALLABLE, T_NAME_QUALIFIED, T_NAME_FULLY_QUALIFIED, '?', '|', '&', '(', ')'], true) === true) {
                $j--;
            }

            return $druh($j) === T_STATIC && in_array($druh($j - 1), [T_PUBLIC, T_PRIVATE, T_PROTECTED], true) === true;
        }
        for ($j = $i - 1; $j >= 0 && in_array($druh($j), [';', '{', '}', ''], true) === false; $j--) {
            if ($druh($j) === T_CONST) {
                return true;
            }
        }

        return false;
    }

    /**
     * Token $i leží přímo v těle třídy `DiagP444` (hloubka `{` 1, ne v metodě ani jiné třídě).
     *
     * @param \Closure(int): (int|string) $druh
     * @param \Closure(int): string $text
     */
    private static function vTrideDiag(\Closure $druh, \Closure $text, int $i): bool
    {
        $vTride = false;
        $ceka = false;
        $hloubka = 0;
        for ($k = 0; $k < $i; $k++) {
            if ($druh($k) === T_CLASS && $text($k + 1) === 'DiagP444') {
                $ceka = true;
            } elseif ($druh($k) === '{' && ($ceka || $vTride)) {
                $vTride = true;
                $ceka = false;
                $hloubka++;
            } elseif ($druh($k) === '}' && $vTride) {
                $hloubka--;
                $vTride = $hloubka > 0;
            }
        }
        return $vTride === true && $hloubka === 1;
    }

    /** Cíl zápisu je čítač: `DiagP444::$x` nebo proměnná čítače (`\DiagP444::` je týž). */
    private static function povolenyZapis(string $cil): bool
    {
        return preg_match('/^\\\\?DiagP444::\\$\\w+$/', $cil) === 1 || in_array(ltrim($cil, '$'), self::PROMENNE_CITACE, true) && str_starts_with($cil, '$');
    }

    private static function bezDiag(string $text): string
    {
        $vystup = [];
        $vBloku = false;
        foreach (explode("\n", $text) as $radek) {
            $orez = trim($radek);
            if ($orez === '// DIAG P444 začátek') {
                $vBloku = true;
                continue;
            }
            if ($orez === '// DIAG P444 konec') {
                $vBloku = false;
                continue;
            }
            if ($vBloku === true || $orez === '' || str_ends_with($orez, '// DIAG P444')) {
                continue;
            }
            $vystup[] = $radek;
        }

        return implode("\n", $vystup);
    }
}
