#!/usr/bin/env bash
# Kontrola zpomalení (P349, uživatel 8.12.2026: „do měsíčních kontrol přidej kontrolu zpomalení — co bude hlídat přímo
#   tyto situace, kdy se počítá místo čtení“). Spouští `make check-speed`, měsíčně (první pátek), ne během A/B běhů.
#   1) časy všech C++ testů JEDNÍM procesem proti základně evidence/test_times_baseline.txt:
#      test > 2 s a o víc než 20 % pomalejší, nebo celá sada o víc než 10 % ⇒ NÁLEZ — příčinu najít profilem
#      (perf je na stroji zakázaný; vzorky zásobníku přes gdb jako u P346, kniha úkolů);
#   2) hlídač „počítá místo čtení“ (test OffTurnSearch.*, běží i denně v make check) a seznam jeho pojmenovaných výjimek.
#   Základnu po ZÁMĚRNÉ změně přepsat ručně (cp engine/build/test_times.txt evidence/test_times_baseline.txt) a zapsat proč.
set -u
cd "$(dirname "$0")/../.."
out=engine/build/test_times.txt
base=${CHECK_SPEED_BASE:-evidence/test_times_baseline.txt}   # jiná základna jen pro pozitivní kontrolu skriptu
log=engine/build/test_times.log

engine/build/bb_tests > "$log" 2>&1
tests_rc=$?
sed -n 's/^\[       OK \] \([^ ]*\) (\([0-9]*\) ms)$/\2 \1/p' "$log" | sort -rn > "$out"
echo "== nejpomalejší testy (ms):"
head -15 "$out"
bad=0
if [ $tests_rc -ne 0 ]; then echo "== testy NEPROŠLY (viz $log)"; bad=1; fi
if [ ! -s "$out" ]; then echo "== žádné časy testů (binárka chybí nebo spadla, viz $log)"; bad=1
elif [ -s "$base" ]; then
  awk 'FILENAME == ARGV[1] { b[$2] = $1; bt += $1; next }
       { t += $1
         if (($2 in b) && $1 > 2000 && $1 > 1.2 * b[$2]) { printf "ZPOMALENÍ %s: %d → %d ms\n", $2, b[$2], $1; bad = 1 } }
       END { printf "== celá sada: %d → %d s\n", bt / 1000, t / 1000
             if (t > 1.1 * bt) { print "ZPOMALENÍ celé sady"; bad = 1 }
             exit bad }' "$base" "$out" || bad=1
elif [ $tests_rc -eq 0 ]; then
  cp "$out" "$base"                                              # základnu zakládá jen úplný zelený běh (review P349 M2)
  echo "== základna založena: $base"
else
  echo "== základna chybí a běh není zelený — nezakládá se"; bad=1
fi
echo "== výjimky hlídače „počítá místo čtení“ (každá musí mít důvod v knize úkolů):"
grep -rnE --include='*.cpp' --include='*.h' 'OffTurnSearchAllowed[[:space:]]+[A-Za-z_][A-Za-z0-9_]*[[:space:]]*[({]' \
  engine/src engine/include || echo "   žádné"
if grep -q '^\[  FAILED  \] OffTurnSearch' "$log"; then echo "NÁLEZ: nejhorší odpověď soupeře se někde HLEDÁ"; bad=1; fi
if [ $bad -ne 0 ]; then echo "== check-speed: NÁLEZ"; exit 1; fi
echo "== check-speed: bez zpomalení"
