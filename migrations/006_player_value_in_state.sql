-- Blood Bowl: migrace 006 -- hodnota hráče v uloženém stavu zápasu        (08.12.2026, P351)
--
-- MatchPlayerDTO nese od P351 `cost` = hodnotu hráče (cena pozice + naučené skilly: 20 tis. normal, 30 tis.
-- double; rules_bb2016.txt ř. 2513-2522) — bomba podle ní váží zásah (uživatel 8.12.: „cena pole se měří podle
-- ceny hráče“). Rozehrané zápasy mají stav uložený bez ní; GameState::fromArray ji vyžaduje (bez fallbacku), proto
-- ji doplní tahle migrace z týchž tabulek, ze kterých ji počítá MatchService při založení zápasu.
-- Opakovatelné: cenu přepočítá vždy znovu z tabulek (stejný výsledek jako App\Roster\PlayerValue, dokud databáze
-- odpovídá katalogu) — první verze přičítala 30 tis. i hráči bez naučeného skillu (NULL z LEFT JOIN spadl do ELSE).
UPDATE matches m
SET game_state = jsonb_set(m.game_state, '{players}', (
    SELECT jsonb_agg(
        e.v || jsonb_build_object('cost', (
            SELECT pt.cost + COALESCE(SUM(CASE WHEN s.id IS NULL THEN 0   -- hráč bez naučených skillů (LEFT JOIN)
                                               WHEN position(LEFT(s.category, 1) IN pt.normal_access) > 0 THEN 20000
                                               ELSE 30000 END), 0)
            FROM players p
            JOIN positional_templates pt ON pt.id = p.positional_template_id
            LEFT JOIN player_skills ps ON ps.player_id = p.id AND ps.is_starting = FALSE
            LEFT JOIN skills s ON s.id = ps.skill_id
            WHERE p.id = (e.v->>'playerId')::int
            GROUP BY pt.cost)) ORDER BY e.i)
    FROM jsonb_array_elements(m.game_state->'players') WITH ORDINALITY AS e(v, i)))
WHERE m.game_state IS NOT NULL
  AND jsonb_typeof(m.game_state->'players') = 'array';
