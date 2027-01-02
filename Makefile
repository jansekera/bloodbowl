# Jedna brána před „hotovo“ i před commitem: make check
# Jednotlivě: make check-php · make check-front · make check-cpp
# C++ se staví v engine/build (CMake už nakonfigurovaný). bb_engine_py = Python modul pro měření —
# `make bb_engine` ho NEPŘESTAVÍ, proto se staví výslovně (jinak měření běží na starém kódu).

JOBS ?= 6

.PHONY: check check-all check-php check-front check-cpp check-lint check-smoke check-py check-e2e check-asan check-speed install-hooks check-cov check-mutation

# R29 (8.12.2026): pre-commit hook z gitu (tools/git-hooks) — rychlé kontroly souborů ve stagingu
install-hooks:
	git config core.hooksPath tools/git-hooks
	@echo "== hook zapnutý: tools/git-hooks/pre-commit"

check: check-lint check-php check-front check-cpp check-smoke
	@echo "== check: vše zelené"

check-php:
	vendor/bin/phpstan analyse --no-progress
	vendor/bin/phpunit

check-front:
	npx tsc --noEmit -p .
	npx vitest run
	@# P296 (11.11.2026): web servíruje sestavený public/dist (v gitu) -- dřív se přestavoval ručně a od 26.10.
	@#   v něm chyběly dialogy P291/P292. Sestavuje se při každé kontrole, takže commit nese aktuální bundle.
	npx vite build --logLevel warn

check-lint:
	vendor/bin/php-cs-fixer fix --dry-run --diff
	npx eslint frontend/src
	@# R22 (8.12.2026): lint Pythonu nad soubory v gitu (ruff.toml: pyflakes, bugbear, isort)
	git ls-files -z '*.py' | xargs -0 venv/bin/ruff check --quiet
	@# R37 (8.12.2026): duplicitní kód (.jscpd.json) — klon se opravuje; při nálezu vypíše, kde
	npx jscpd --silent || { npx jscpd; exit 1; }
	@# R51 (2.1.2027): značka úkolu v kódu jen s číslem úkolu z knihy (tools/check_todo_ids.py)
	venv/bin/python tools/check_todo_ids.py

check-cpp:
	$(MAKE) -C engine/build -j$(JOBS) bb_tests mcts_cli bb_engine_py
	@# R42 (19.12.2026): náhodné pořadí testů (skrytá závislost); semínko vypíše gtest ("Note: Randomizing tests' orders with a seed of N")
	engine/build/bb_tests --gtest_brief=1 --gtest_shuffle

# R11 (6.12.2026): ASan + UBSan nad C++ testy ve zvláštním buildu engine/build-asan (vytíží stroj; ne během A/B běhů).
#   Spouští se ručně v sobotu / měsíčně, není součástí `check`.
#   7.12.: -O1 -g místo -O0 (doporučení ASan; Debug bez NDEBUG ⇒ asserty zůstávají) a $(JOBS) gtest shardů paralelně —
#   s -O0 v jednom procesu by sada (běžně 34 min) běžela přes 10 h. Log každého shardu: engine/build-asan/shard_N.log.
check-asan:
	cmake -S engine -B engine/build-asan -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS_DEBUG="-O1 -g" -DBB_SANITIZE=ON -DCMAKE_DISABLE_FIND_PACKAGE_pybind11=ON
	$(MAKE) -C engine/build-asan -j$(JOBS) bb_tests
	@fail=0; pids=""; \
	for i in $$(seq 0 $$(($(JOBS)-1))); do \
	  GTEST_TOTAL_SHARDS=$(JOBS) GTEST_SHARD_INDEX=$$i ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=print_stacktrace=1 \
	    engine/build-asan/bb_tests --gtest_brief=1 > engine/build-asan/shard_$$i.log 2>&1 & pids="$$pids $$!"; \
	done; \
	for p in $$pids; do wait $$p || fail=1; done; \
	grep -hE "PASSED|FAILED|runtime error|ERROR: (Address|Leak)Sanitizer" engine/build-asan/shard_*.log; \
	if [ $$fail -ne 0 ]; then echo "== check-asan: NÁLEZ (viz engine/build-asan/shard_*.log)"; exit 1; fi; \
	echo "== check-asan: vše zelené"

# R14 (8.12.2026): pokrytí C++ testy (gcov + gcovr) ve zvláštním buildu engine/build-cov, $(JOBS) shardů paralelně.
#   Měsíčně / po větší změně. Pokrytí řádků nesmí klesnout pod evidence/cpp_coverage_baseline.txt (první běh ji založí).
#   HTML přehled: engine/build-cov/coverage.html
check-cov:
	cmake -S engine -B engine/build-cov -DCMAKE_BUILD_TYPE=Debug -DBB_COVERAGE=ON -DCMAKE_DISABLE_FIND_PACKAGE_pybind11=ON
	$(MAKE) -C engine/build-cov -j$(JOBS) bb_tests
	find engine/build-cov -name '*.gcda' -delete
	@fail=0; pids=""; \
	for i in $$(seq 0 $$(($(JOBS)-1))); do \
	  GTEST_TOTAL_SHARDS=$(JOBS) GTEST_SHARD_INDEX=$$i engine/build-cov/bb_tests --gtest_brief=1 > engine/build-cov/shard_$$i.log 2>&1 & pids="$$pids $$!"; \
	done; \
	for p in $$pids; do wait $$p || fail=1; done; \
	if [ $$fail -ne 0 ]; then echo "== check-cov: testy NEPROŠLY (engine/build-cov/shard_*.log)"; exit 1; fi
	venv/bin/gcovr --root engine --filter engine/src --object-directory engine/build-cov -j $(JOBS) \
	  --html-details engine/build-cov/coverage.html --txt-summary --print-summary > engine/build-cov/coverage.txt
	@tail -3 engine/build-cov/coverage.txt
	@bash engine/tools/check_cov.sh engine/build-cov/coverage.txt

# P339 (8.12.2026): mutační testy PHP — měsíčně moduly změněné za měsíc (`make check-mutation`), celé src
#   `make check-mutation ALL=1`; MSI nesmí klesnout pod evidence/php_msi_baseline.txt. Log: var/infection.log
check-mutation:
	bash engine/tools/check_mutation.sh $(if $(ALL),all,)

# P349 (8.12.2026): kontrola zpomalení — měsíčně (první sobota). Časy C++ testů proti evidence/test_times_baseline.txt
#   a hlídač „počítá místo čtení“ (OffTurnSearch.*) s výpisem jeho výjimek. Podrobnosti v engine/tools/check_speed.sh.
check-speed:
	$(MAKE) -C engine/build -j$(JOBS) bb_tests
	bash engine/tools/check_speed.sh

# Kouř enginu: 6 celých her greedy × greedy (~2,5 s). Chytí pád nebo zacyklení (timeout 120 s), které unit testy nevidí.
# Pevné semínko ⇒ stejný běh pokaždé; výsledek her se nekontroluje (pravidlová oprava se neměří zlepšením).
check-smoke: check-cpp
	timeout 120 engine/build/mcts_cli --home=greedy --away=greedy --games=6 --home-roster=wood-elf --away-roster=orc --seed=42 > /dev/null
	@echo "== smoke: 6 her bez pádu"

# Delší sady — před dávkou commitů / jednou za den, ne před každým commitem (make check-all ≈ 4 min).
check-all: check check-py check-e2e
	@echo "== check-all: vše zelené"

# Python nástroje (měření, trénink) — venv na Pythonu 3.8, viz requirements-py38.txt (P118).
check-py: check-cpp
	venv/bin/python -m pytest python/tests -q -p no:cacheprovider

# Prohlížeč: registrace → týmy → najímání → zápas proti AI. Vlastní server na :8000, po testu ho ukončí.
check-e2e:
	@php -S localhost:8000 -t public >/tmp/bb-e2e-server.log 2>&1 & echo $$! > /tmp/bb-e2e-server.pid; \
	for i in $$(seq 1 30); do curl -s -o /dev/null localhost:8000/ && break; sleep 0.3; done; \
	timeout 600 node e2e_human_vs_ai_smoke.mjs; rc=$$?; kill $$(cat /tmp/bb-e2e-server.pid); exit $$rc

