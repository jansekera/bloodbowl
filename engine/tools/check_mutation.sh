#!/usr/bin/env bash
# P339 (8.12.2026): mutační testy PHP (Infection). Bez argumentu moduly změněné za poslední měsíc, `all` = celé src.
#   MSI pokrytého kódu nesmí klesnout pod evidence/php_msi_baseline.txt (8.12.: 83 %). Přeživší mutant = chybějící test.
set -u
cd "$(dirname "$0")/../.."
base=evidence/php_msi_baseline.txt
min=$(cat "$base" 2>/dev/null || echo 0)
args=(--threads=7 --no-progress --show-mutations=0 "--min-covered-msi=$min")
if [ "${1:-}" != "all" ]; then
  since=$(git log --since="1 month ago" --format=%H --reverse | head -1)
  [ -n "$since" ] && args+=("--git-diff-base=${since}~1" --git-diff-filter=AM)
fi
vendor/bin/infection "${args[@]}"
