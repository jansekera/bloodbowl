-- Blood Bowl: migrace 005 -- kategorie čtyř skillů podle pravidel        (08.12.2026, P351)
--
-- seed.php je vkládal se špatnou kategorií a `ON CONFLICT (name) DO NOTHING` opravu seedu do už založené
-- databáze nepropíše. Kategorie řídí, co SPPService nabídne při postupu (normal / double přístup), takže
-- web nabízel Sure Feet hráčům s přístupem jen ke General a Strong Arm hráčům s Passing.
--   Sure Feet        General       -> Agility   (rules_bb2016.txt ř. 8539)
--   Leader           General       -> Passing   (ř. 8257)
--   Strong Arm       Passing       -> Strength  (ř. 8522)
--   Foul Appearance  Extraordinary -> Mutation  (ř. 8127)
-- Opakovatelné (migrate.php pouští všechny soubory pokaždé).
UPDATE skills SET category = 'Agility'  WHERE name = 'Sure Feet';
UPDATE skills SET category = 'Passing'  WHERE name = 'Leader';
UPDATE skills SET category = 'Strength' WHERE name = 'Strong Arm';
UPDATE skills SET category = 'Mutation' WHERE name = 'Foul Appearance';
