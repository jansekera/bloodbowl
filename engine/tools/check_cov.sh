#!/usr/bin/env bash
# R14 (8.12.2026): pokrytí řádků C++ (engine/src) nesmí klesnout. Základna evidence/cpp_coverage_baseline.txt
#   (jedno číslo, procento řádků); první úplný běh ji založí. Po záměrném zvýšení ji přepsat (cp) a zapsat do knihy.
set -u
cd "$(dirname "$0")/../.."
report=${1:-engine/build-cov/coverage.txt}
base=evidence/cpp_coverage_baseline.txt
now=$(sed -n 's/^lines: \([0-9.]*\)%.*/\1/p' "$report" | head -1)
if [ -z "$now" ]; then echo "== check-cov: v přehledu chybí řádek 'lines:' ($report)"; exit 1; fi
if [ ! -s "$base" ]; then
  echo "$now" > "$base"
  echo "== check-cov: základna založena: $now % řádků"
  exit 0
fi
was=$(cat "$base")
if awk -v n="$now" -v w="$was" 'BEGIN { exit !(n + 0.05 < w) }'; then
  echo "== check-cov: POKLES pokrytí řádků $was % → $now %"
  exit 1
fi
echo "== check-cov: pokrytí řádků $now % (základna $was %)"
