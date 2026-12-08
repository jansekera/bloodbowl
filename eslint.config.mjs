// Lint frontendu (TypeScript). Kontrola: make check-lint · oprava, kde jde: npx eslint --fix frontend/src
// R18 (pátek, plán evidence/pravidla_a_postupy_20261205.md; zavedeno 8.12.2026): typové sady strictTypeChecked +
//   stylisticTypeChecked (`any`, neošetřené promisy, zbytečné podmínky). Nálezy opraveny hned (uživatel 8.12.: „proč
//   něco dáváš do suppress a ne opravíš?“) — žádné potlačení.
import js from '@eslint/js';
import tseslint from 'typescript-eslint';

export default tseslint.config(
  { ignores: ['public/dist/**', 'node_modules/**', 'vendor/**', 'venv/**', 'engine/**', 'python/**'] },
  {
    files: ['frontend/src/**/*.ts'],
    extends: [js.configs.recommended, ...tseslint.configs.strictTypeChecked, ...tseslint.configs.stylisticTypeChecked],
    languageOptions: {
      parserOptions: { project: './tsconfig.eslint.json', tsconfigRootDir: import.meta.dirname },
    },
    rules: {
      // číslo v šablonovém řetězci (`${x}`) není vada; any, null/undefined, objekty a boolean dál hlídané
      '@typescript-eslint/restrict-template-expressions': ['error', { allowNumber: true }],
    },
  },
);
