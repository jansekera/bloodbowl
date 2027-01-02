#!/usr/bin/env python3
"""R51 (sobotní dávka, plán evidence/pravidla_a_postupy_20261205.md; zavedeno 2.1.2027).

TODO / FIXME v kódu jen s číslem úkolu, který v knize (evidence/task_queue.md) opravdu je, např. „TODO P465: …“.
Poznámka bez čísla se neřeší nikdy — kniha je jediný seznam práce. Na řádku musí mít číslo KAŽDÁ značka.

Kontroluje soubory s kódem v gitu i nové, ještě nepřidané (ne ty v .gitignore) — i přejmenované bez `git mv`;
nepřidaný rozepsaný soubor se značkou bez čísla tedy shodí check-lint taky (pokus mimo práci: .git/info/exclude).
Cizí kód (third_party, vendor, _deps), buildy engine/build/, engine/build-*/, engine/build_*/ a kopie v scratchpad/
ne. Tento soubor sám je z kontroly vyňatý (značky vysvětluje). S argumenty kontroluje jen zadané soubory
(pozitivní kontrola na sondě).
Číslo úkolu: P12, P0.6, PHP14, dílčí P427a (platí přes základ P427). Platí jen číslo na ZAČÁTKU první buňky řádku
knihy („| **P58 = FÁZE-3** |“, „| P0.6 |“), i rozsah „P174–P176“.
Známé meze: řetězec "TODO" v kódu je planý poplach (dnes žádný); malá písmena `todo` se neberou (jména proměnných);
rozsah v knize se rozvine jen ve tvaru Pa–Pb s a ≤ b; u „TODO P12-P14“ se ověří jen P12.

Exit: 0 v pořádku, 1 nález, 2 měřidlo nic nevidí / soubor nebo kniha nejde číst.
(V Pythonu, ne v bashi: verze v bashi 2.1.2027 náhodně hlásila platné číslo jako chybějící — SIGPIPE u `grep -q`
pod `pipefail` — a četla čísla i uprostřed buňky, „PHP14“ jako P14.)
"""
from __future__ import annotations

import os
import re
import subprocess
import sys

KNIHA = os.environ.get('KNIHA', 'evidence/task_queue.md')
PRIPONY = ('*.php', '*.cpp', '*.h', '*.hpp', '*.ts', '*.vue', '*.py', '*.js', '*.mjs', '*.sh', '*.twig', '*.sql',
           'Makefile', '*/Makefile')
VYNECHAT = re.compile(
    r'(^|/)(third_party|vendor|node_modules|_deps)/|^scratchpad/|^engine/build([-_][^/]*)?/|^tools/check_todo_ids\.py$')

ID = r'(?:PHP|P)\d+(?:\.\d+)?[a-z]?'
ZNACKA = re.compile(r'\b(?:TODO|FIXME)\b')
S_CISLEM = re.compile(r'\b(?:TODO|FIXME)\b[^A-Za-z0-9]{0,3}(' + ID + r')\b')
ZACATEK_BUNKY = re.compile(r'^(' + ID + r')(?:\s*[–-]\s*(' + ID + r'))?')


def soubory_z_gitu() -> list[str] | None:
    try:
        vystup = subprocess.run(['git', '-c', 'core.quotepath=off', 'ls-files', '-z', '--cached', '--others',
                                 '--exclude-standard', '--', *PRIPONY],
                                check=True, capture_output=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        print(f'R51: git ls-files selhal (běh mimo repo?): {e}', file=sys.stderr)
        return None
    # os.fsdecode: název s bajty mimo UTF-8 se nesmí ztratit ani shodit kontrolu
    # dict.fromkeys: soubor v konfliktu merge vypíše ls-files víckrát (stupně indexu) — nález se má hlásit jednou
    return list(dict.fromkeys(s for s in (os.fsdecode(b) for b in vystup.split(b'\0')) if s and not VYNECHAT.search(s)))


def znama_cisla(text: str) -> set[str]:
    znama: set[str] = set()
    for radek in text.splitlines():
        if not radek.startswith('|'):
            continue
        bunka = radek[1:].split('|', 1)[0].strip().lstrip('*').strip()
        m = ZACATEK_BUNKY.match(bunka)
        if m is None:
            continue
        od, do = m.group(1), m.group(2)
        znama.add(od)
        if do is not None:
            znama.add(do)
            a, b = re.fullmatch(r'P(\d+)', od), re.fullmatch(r'P(\d+)', do)
            if a and b:
                znama.update(f'P{i}' for i in range(int(a.group(1)), int(b.group(1)) + 1))
    return znama


def main(argv: list[str]) -> int:
    z_gitu = not argv
    soubory = argv or soubory_z_gitu()
    if soubory is None:
        return 2
    if not soubory:
        print('R51: žádné soubory ke kontrole — měřidlo nic nevidí', file=sys.stderr)
        return 2
    try:
        with open(KNIHA, encoding='utf-8-sig') as f:
            znama = znama_cisla(f.read())
    except (OSError, UnicodeDecodeError) as e:
        print(f'R51: kniha úkolů {KNIHA} nejde číst: {e}', file=sys.stderr)
        return 2
    if not znama:
        print(f'R51: v knize {KNIHA} se nenašlo žádné číslo úkolu — měřidlo nic nevidí', file=sys.stderr)
        return 2

    bez_cisla: list[str] = []
    neznama: dict[str, str] = {}
    for soubor in soubory:
        try:
            with open(soubor, encoding='utf-8', errors='replace') as f:
                radky = f.read().splitlines()
        except FileNotFoundError:
            if z_gitu:
                continue  # smazaný, ale ještě sledovaný soubor: značku mít nemůže, check-lint kvůli němu nestojí
            print(f'R51: soubor neexistuje: {soubor}', file=sys.stderr)
            return 2
        except OSError as e:
            print(f'R51: soubor nejde číst: {soubor}: {e}', file=sys.stderr)
            return 2
        for cislo, radek in enumerate(radky, 1):
            if ZNACKA.search(radek) is None:
                continue
            misto = f'{soubor}:{cislo}:{radek}'
            if ZNACKA.search(S_CISLEM.sub('', radek)) is not None:
                bez_cisla.append(misto)
            for m in S_CISLEM.finditer(radek):
                uid = m.group(1)
                if uid not in znama and re.sub(r'[a-z]$', '', uid) not in znama:
                    neznama.setdefault(uid, misto)

    if bez_cisla:
        print(f'R51: TODO/FIXME bez čísla úkolu z knihy (napiš např. „TODO P465: …“ a řádek do {KNIHA}):',
              file=sys.stderr)
        print('\n'.join(bez_cisla), file=sys.stderr)
    if neznama:
        print(f'R51: úkol v TODO/FIXME v knize {KNIHA} není (číslo musí začínat první buňku řádku):', file=sys.stderr)
        print('\n'.join(f'{uid}: {misto}' for uid, misto in sorted(neznama.items())), file=sys.stderr)
    return 1 if bez_cisla or neznama else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
