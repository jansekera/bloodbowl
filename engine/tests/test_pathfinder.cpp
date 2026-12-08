#include <gtest/gtest.h>
#include "bb/pathfinder.h"
#include "bb/helpers.h"
#include <cmath>
#include <algorithm>
#include <random>
#include <vector>

using namespace bb;

// ===========================================================================
// REROLL Z DOVEDNOSTI DODGE VE PATHFINDERU (M6/B3(a)-follow-up, 10.09.2026).
//
// Dve RUZNE veci v jednom souboru, a testy je drzi oddelene, protoze jejich
// zamena uz jednou stala korekci (`cf8634e8`):
//   · `pathFailProb` chodi po UZ ZVOLENE ceste ⇒ EXAKTNI dvoustavovy pruchod
//     R/S, presne jako `estimateApproachFailChance`.
//   · `riskWeightedDijkstra` VYBIRA cestu a ma na uzel jediny skalar ⇒
//     APROXIMACE: dve vrstvy uzlu (reroll netknuty / utraceny), prvni
//     pripustny dodge za `p²`, kazdy dalsi za hole `p`.
// ===========================================================================

namespace {

Player& mkPlayer(GameState& s, int id, TeamSide side, Position pos, int agility) {
    Player& p = s.getPlayer(id);
    p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
    p.position = pos;
    p.stats = {6, 3, static_cast<int8_t>(agility), 8};
    p.movementRemaining = 6;
    return p;
}

constexpr Position kNoBlock{-1, -1};

// ---------------------------------------------------------------------------
// FIXTURA 1 -- KORIDOR SE TREMI DODGI (pro `pathFailProb`).
// HOME AG3 MA6 na {5,0} (horni postranni), cil {8,0}, dve AWAY znacky pod
// nim na {6,1} a {8,1}. ⭐ Rozpocet je natvrdo 3 = presna Chebyshev
// vzdalenost, takze OBCHAZKA NEEXISTUJE -- Dijkstra si nemuze tacklezony
// obejit a musi projit koridorem. To je zamer: tady se meri CENA CESTY, ne
// jeji vyber.
//   {5,0}->{6,0}  TZ 1 (jen {6,1})        cil 4+  p1 = 3/6 = 1/2
//   {6,0}->{7,0}  TZ 2 (obe znacky)       cil 5+  p2 = 4/6 = 2/3
//   {7,0}->{8,0}  TZ 1 (jen {8,1})        cil 4+  p3 = 3/6 = 1/2
// (MA6, 3 kroky ⇒ zadne GFI, cislo je cista dodge cast.)
// `tackleMarkerId`: 0 = zadny Tackle · 11 = znacka {6,1}, ktera SOUSEDI se
// vsemi tremi opoustenymi poli {5,0},{6,0},{7,0} ⇒ rusi reroll VSUDE ·
// 12 = znacka {8,1}, ktera sousedi jen s {7,0} ⇒ rusi ho jen na TRETIM kroku.
// ⚠️ POZOR PRI CTENI: tenhle koridor je NA BRANE NEZAVISLY, a proto opravu
//   vystupni brany (10.09.2026) NEPREZIL jako dukaz, ale jako shoda. Vstupni
//   model by dodge uctoval na cilech {6,0},{7,0},{8,0} (TZ 1,2,1), vystupni
//   ho uctuje na opoustenych {5,0},{6,0},{7,0} (TZ 1,1,2) -- v OBOU pripadech
//   tri dodge kroky a obtiznost se v obou bere z cile, takze p1,p2,p3 jsou
//   totozne. ⇒ Z toho, ze tenhle test prosel pred i po oprave, NEPLYNE nic
//   o tom, ktera brana je spravna; to hlida fixtura 2 a K5 sonda.
GameState makeThreeDodgeCorridor(bool moverHasDodge, int tackleMarkerId = 0) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    Player& mover = mkPlayer(s, 1, TeamSide::HOME, {5, 0}, 3);
    if (moverHasDodge) mover.skills.add(SkillName::Dodge);
    mkPlayer(s, 11, TeamSide::AWAY, {6, 1}, 3);
    mkPlayer(s, 12, TeamSide::AWAY, {8, 1}, 3);
    if (tackleMarkerId != 0) s.getPlayer(tackleMarkerId).skills.add(SkillName::Tackle);
    return s;
}

// ---------------------------------------------------------------------------
// FIXTURA 2 -- ZKRATKA PROTI OBCHAZCE (pro VYBER cesty v Dijkstre).
//
// ⛔⛔ PREPOCITANA 10.09.2026 PO OPRAVE VYSTUPNI BRANY. Dodge se uctuje pri
//   OPUSTENI pole v tacklezone (rules_bb2016.txt r. 480-486), obtiznost se
//   bere z CILE (r. 503-505). Stara podoba fixtury (mover AG4 + druha znacka
//   s Tackle na {4,10}) merila vstupni branu a po oprave uz nemerila, co
//   tvrdila -- viz odduvodneni u obou zmen nize.
//
// HOME AG3 MA6 na {5,9}, cil {9,5} -- diagonala, Chebyshev 4, takze
// 4-krokova cesta je JEDINA (kazdy krok musi ubrat dx i dy) a vede
// {6,8},{7,7},{8,6},{9,5}. AWAY znacka na {7,9} da tacklezonu PRESNE na
// {6,8} a na nic dalsiho z te diagonaly ani z obchazky.
//   zkratka: OPUSTENI {6,8} (TZ 1) je jediny dodge; cil kroku je {7,7},
//            ktere ma TZ 0 ⇒ cil = 6 - AG3 + 0 = 3+, p = 2/6 = 1/3.
//            ⭐ Vlastni pole {5,9} ma TZ 0 (od {7,9} je vzdaleno 2), takze
//              PRVNI krok je zdarma pro OBE cesty -- kdyby nebyl, obe by
//              platily totez a rozdil by se nemeril.
//   obchazka: 5 poli BEZ jednoho dodge: {5,8},{6,7},{7,6},{8,6},{9,5} --
//            zadne z opoustenych poli neni v tacklezone.
// Ceny v jednotkach klice (1 pole = 100, riziko = p*4*100, +1 za diagonalu;
// obchazka ma 3 diagonaly, zkratka 4):
//   zkratka  bez Dodge  400 + 133 + 4 = 537 · s Dodge  400 + 44 + 4 = 448
//   obchazka             500 + 3 = 503
// ⇒ bez dovednosti vyhraje OBCHAZKA (503 < 537), s dovednosti ZKRATKA
//   (448 < 503). Prvni krok se tim lisi: {5,8} proti {6,8}.
// ⭐ AG3 (drive AG4) je JEDINA zmena cisel: pri vystupni brane je cilem kroku
//   {7,7} s TZ 0, ne {6,8} s TZ 1, takze se o tu jednu tacklezonu musi
//   dorovnat obratnosti. Cena 537/448/503 je tim PRESNE tataz jako drive --
//   fixtura meri totez, jen z pravidlove spravneho duvodu.
//
// `markerHasTackle` = dovednost Tackle pro znacku na {7,9}. ⭐ Je to TATAZ
//   znacka, ktera tacklezonu na {6,8} vyroba: pri vystupni brane je
//   opoustene pole {6,8} a znacka na {7,9} je jeho SOUSED, takze reroll rusi
//   presne na tom kroku (r. 8566-8571) a rozdil MA ZMIZET.
// ⚠️ Drive tu byla samostatna znacka na {4,10} -- soused pole {5,9}, protoze
//   pri vstupni brane byl gate na {6,8}, ale kontrola Tackle na {5,9}.
//   Po oprave je oboji {6,8} a samostatna znacka uz nejde postavit: KAZDY
//   soused pole {6,8} bud lezi na jedne z cest, nebo pridava tacklezonu na
//   {5,9}/{5,8}/{6,7}/{7,7}, cimz by zdrazil kroky mimo mereny jev (overeno
//   vycerpanim vsech osmi sousedu). Tackle na uz stojici znacce nemeni ANI
//   JEDNU tacklezonu, takze cena obou cest zustava 537/448/503.
GameState makeShortcutVsDetour(bool moverHasDodge, bool markerHasTackle) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    // P170 (07.10.2026): AG 4 místo AG 3. Cena rizika ve výběru cesty stoupla ze 4 na 24 polí
    // za jistý pád („pole pohybu nestojí nic, hod ano“): úhyb 3+ s přehozem (11 %) už na jedno
    // pole zkratky nestačí ani hráči s Dodge. S AG 4 je úhyb 2+: bez dovednosti 1/6 = 4 pole
    // (obchází se), s přehozem 1/36 = 0,67 pole (zkracuje se) — fixtura měří totéž co dřív:
    //   zkratka bez Dodge 400 + 400 + 4 = 804 · s Dodge 400 + 67 + 4 = 471 · obcházka 503.
    Player& mover = mkPlayer(s, 1, TeamSide::HOME, {5, 9}, 4);
    if (moverHasDodge) mover.skills.add(SkillName::Dodge);
    Player& marker = mkPlayer(s, 11, TeamSide::AWAY, {7, 9}, 3);
    if (markerHasTackle) marker.skills.add(SkillName::Tackle);
    return s;
}

// ⭐⭐⭐ POZITIVNI KONTROLA FIXTURY 2 -- volat ji MUSI kazdy test, ktery na
//   fixture stoji. Tvrdi VYSTUPNI geometrii pole po poli, tedy presne to, co
//   se pri prepocitani 10.09. zmenilo. Bez teto kontroly by test prosel i
//   tehdy, kdyby se brana vratila na vstupni pole a fixtura merila neco
//   jineho (10.09. tenhle repozitar vyrobil ctyri testy, ktere prosly a
//   nemerily nic -- vsechny ctyri odhalily prave takove kontroly fixtury).
void assertShortcutFixtureGeometry(const GameState& s) {
    const Player& mover = s.getPlayer(1);
    // (a) Vlastni pole je MIMO tacklezony ⇒ prvni krok je zdarma pro OBE
    //     cesty. Kdyby v TZ bylo, platily by dodge obe a rozdil by zmizel.
    ASSERT_EQ(countTacklezones(s, mover.position, TeamSide::HOME), 0)
        << "vlastni pole {5,9} je v tacklezone -- pak plati obe cesty a "
           "fixtura nemeri rozdil";
    // (b) Jediny dodge zkratky: OPOUSTI se {6,8} (TZ 1) do {7,7} (TZ 0).
    ASSERT_EQ(countTacklezones(s, Position{6, 8}, TeamSide::HOME), 1)
        << "{6,8} nema presne jednu tacklezonu -- zkratka nema svuj dodge";
    ASSERT_EQ(countTacklezones(s, Position{7, 7}, TeamSide::HOME), 0)
        << "{7,7} ma tacklezonu -- obtiznost dodge i pocet dodge kroku "
           "zkratky by byly jine";
    ASSERT_EQ(calculateDodgeTarget(s, mover, Position{7, 7}, Position{6, 8}), 2)
        << "dodge ze {6,8} na {7,7} neni 2+ ⇒ p != 1/6 a cela cenova "
           "aritmetika 804/471/503 nesedi";
    // (c) Obchazka NESMI mit ani jeden dodge: zadne z jejich opoustenych poli
    //     nesmi byt v tacklezone (posledni pole {9,5} se neopousti).
    for (const Position sq : {Position{5, 8}, Position{6, 7}, Position{7, 6},
                             Position{8, 6}}) {
        ASSERT_EQ(countTacklezones(s, sq, TeamSide::HOME), 0)
            << "obchazkove pole {" << int(sq.x) << "," << int(sq.y)
            << "} je v tacklezone -- obchazka by dostala dodge a nesla by "
               "srovnat se zkratkou";
    }
}

}  // namespace

// ===========================================================================
// CAST 1 -- `pathFailProb` MUSI BYT EXAKTNI
// ===========================================================================

TEST(PathFailProb, DodgeSkillRerollIsPricedByTheExactTwoStateWalk) {
    GameState plain = makeThreeDodgeCorridor(/*moverHasDodge=*/false);
    GameState dodgy = makeThreeDodgeCorridor(/*moverHasDodge=*/true);
    const Position target{8, 0};

    // ⭐⭐ POZITIVNI KONTROLA FIXTURY -- BEZ NI BY TEST TISE MERIL NECO JINEHO.
    //   09.09. tady prave takhle jedna fixtura vyrobila JEDEN dodge misto
    //   dvou (Dijkstra i hladovy picker se tacklezonam samy vyhybaji) a test
    //   by prosel pod spravnym i pod spatnym vzorcem.
    ASSERT_EQ(pathStepsToward(plain, plain.getPlayer(1), target, 3, kNoBlock), 3)
        << "cesta nema tri kroky -- fixtura nemeri, co tvrdi";
    Position firstStep{-1, -1};
    ASSERT_TRUE(nextStepToward(plain, plain.getPlayer(1), target, 3, kNoBlock, firstStep));
    ASSERT_EQ(firstStep, (Position{6, 0}))
        << "cesta nejde koridorem po y=0 -- fixtura nemeri, co tvrdi";

    const double p1 = 1.0 / 2.0, p2 = 2.0 / 3.0, p3 = 1.0 / 2.0;
    const double q1 = 1 - p1, q2 = 1 - p2, q3 = 1 - p3;

    // HOLA CENA (bez dovednosti): 1 - Pi(1-p_i) = 1 - 1/12 = 11/12.
    // Tohle je zaroven regresni kotva -- hrac bez Dodge nesmi videt zmenu.
    const double bare = pathFailProb(plain, plain.getPlayer(1), target, 3, kNoBlock);
    ASSERT_NEAR(bare, 1.0 - q1 * q2 * q3, 1e-12)
        << "hola cena nesedi -- fixtura nema prave ty tri dodge kroky";
    ASSERT_NEAR(bare, 11.0 / 12.0, 1e-12);

    // ⭐ EXAKTNI DVOUSTAVOVY PRUCHOD. Vsechny tri kroky jsou pripustne (zadny
    //   Tackle), takze se to musi zredukovat na uzavreny tvar
    //   Pi(1-p_i)*(1+Sum p_i) = (1/12)*(8/3) = 2/9 preziti ⇒ 7/9 riziko.
    const double exactSurvive = q1 * q2 * q3 * (1.0 + p1 + p2 + p3);
    const double withDodge = pathFailProb(dodgy, dodgy.getPlayer(1), target, 3, kNoBlock);
    EXPECT_NEAR(withDodge, 1.0 - exactSurvive, 1e-12)
        << "dvoustavovy pruchod nesedi na uzavreny tvar Pi(1-p_i)*(1+Sum p_i)";
    EXPECT_NEAR(withDodge, 7.0 / 9.0, 1e-12);

    // ⛔ A TRI HODNOTY, KTERYM SE TO NESMI ROVNAT -- kazda je jeden ze
    //   spatnych vzorcu, ktere by testem prosly, kdyby se neuvedly jmenem:
    // (1) zadny reroll (stav pred touhle zmenou) = 11/12
    EXPECT_GT(std::abs(withDodge - bare), 0.05)
        << "cena vysla jako bez dovednosti -- reroll se do ni nedostal";
    // (2) "kazdy dodge ma svuj reroll" = 1 - Pi(1-p_i²) = 0,6875. Prehnane
    //     zlevneni: reroll je JEDEN NA TAH, ne jeden na krok.
    const double naiveEveryStep = 1.0 - (1 - p1 * p1) * (1 - p2 * p2) * (1 - p3 * p3);
    EXPECT_NEAR(naiveEveryStep, 0.6875, 1e-12);
    EXPECT_GT(std::abs(withDodge - naiveEveryStep), 0.05)
        << "reroll se rozdal kazdemu kroku -- limit 'jeden za tah' zmizel";
    // (3) APROXIMACE Z DIJKSTRY (prvni pripustny dodge za p², dal hole p)
    //     = 1 - (1-p1²)q2q3 = 7/8. ⛔ Tohle je hodnota, kterou vraci VYBER
    //     cesty, a `pathFailProb` ji vratit NESMI -- je to jina uloha.
    const double dijkstraApprox = 1.0 - (1 - p1 * p1) * q2 * q3;
    EXPECT_NEAR(dijkstraApprox, 7.0 / 8.0, 1e-12);
    EXPECT_GT(std::abs(withDodge - dijkstraApprox), 0.05)
        << "pathFailProb pocita aproximaci z Dijkstry -- dve ulohy se zamenily";
    EXPECT_LT(withDodge, bare);
}

TEST(PathFailProb, TackleNegatesTheRerollPerSquareNotForTheWholePath) {
    const Position target{8, 0};
    const double p1 = 1.0 / 2.0, p2 = 2.0 / 3.0, p3 = 1.0 / 2.0;
    const double q1 = 1 - p1, q2 = 1 - p2, q3 = 1 - p3;

    // (i) Tackle na {8,1} -- sousedi JEN s {7,0}, tedy s vychozim polem
    //     TRETIHO kroku ⇒ pripustnost e = [ano, ano, NE].
    //     R/S pruchod: preziti 13/72 ⇒ riziko 59/72.
    GameState lateT = makeThreeDodgeCorridor(/*moverHasDodge=*/true,  /*tackleMarkerId=*/12);
    GameState latePlain = makeThreeDodgeCorridor(false, 12);
    ASSERT_NEAR(pathFailProb(latePlain, latePlain.getPlayer(1), target, 3, kNoBlock),
                1.0 - q1 * q2 * q3, 1e-12)
        << "fixtura s Tackle zmenila cestu -- meri se neco jineho";
    const double late = pathFailProb(lateT, lateT.getPlayer(1), target, 3, kNoBlock);
    EXPECT_NEAR(late, 59.0 / 72.0, 1e-12)
        << "Tackle se neuplatnil PO POLICH -- bud rusi moc, nebo malo";
    // ⭐ PRISNE MEZI: kdyby se Tackle bral jako vlastnost CELE cesty, vyslo by
    //   bud 11/12 = 66/72 (rusi vsude) nebo 7/9 = 56/72 (nerusi nikde).
    EXPECT_GT(late, 7.0 / 9.0)  << "treti krok slevu dostat NEMEL";
    EXPECT_LT(late, 11.0 / 12.0) << "prvni dva kroky slevu dostat MELY";

    // (ii) Tackle na {6,1} -- sousedi se VSEMI tremi opoustenymi poli ⇒
    //      e = [ne, ne, ne], reroll se neuplatni ani raz a cena musi spadnout
    //      PRESNE na holou hodnotu bez dovednosti.
    GameState allT = makeThreeDodgeCorridor(/*moverHasDodge=*/true, /*tackleMarkerId=*/11);
    EXPECT_NEAR(pathFailProb(allT, allT.getPlayer(1), target, 3, kNoBlock),
                11.0 / 12.0, 1e-12)
        << "Tackle u kazdeho opousteneho pole a sleva se presto uplatnila";
}

TEST(PathFailProb, TackleNextToTheLeftSquareRemovesTheDodgeDiscount) {
    // Fixtura 2 s Tackle znackou: cesta je 5 poli BEZ dodge, takze cislo je
    // 0,0 pro oba -- a ta shoda je prave to tvrzeni. Rozdil mezi hraci se
    // meri na DELCE cesty (test nize), ne na pravdepodobnosti.
    GameState plain = makeShortcutVsDetour(/*moverHasDodge=*/false, /*markerHasTackle=*/false);
    GameState dodgy = makeShortcutVsDetour(/*moverHasDodge=*/true,  /*markerHasTackle=*/false);
    const Position target{9, 5};
    ASSERT_NO_FATAL_FAILURE(assertShortcutFixtureGeometry(plain));
    ASSERT_NO_FATAL_FAILURE(assertShortcutFixtureGeometry(dodgy));

    // Bez Tackle: hrac s Dodge veme ZKRATKU pres jeden dodge p = 1/3.
    // Dvoustavove s jedinym pripustnym dodgem: preziti = q*(1+p) = 8/9
    // (= 1 - p², u JEDNOHO dodge se exaktni tvar a p² potkavaji).
    const double shortcut = pathFailProb(dodgy, dodgy.getPlayer(1), target, 8, kNoBlock);
    ASSERT_EQ(pathStepsToward(dodgy, dodgy.getPlayer(1), target, 8, kNoBlock), 4)
        << "hrac s Dodge nevzal zkratku -- fixtura nemeri, co tvrdi";
    EXPECT_NEAR(shortcut, 1.0 / 36.0, 1e-12);   // 2+ s přehozem (P170: fixtura má AG 4)

    // Bez dovednosti se jde OBCHAZKOU, ktera dodge nema vubec.
    ASSERT_EQ(pathStepsToward(plain, plain.getPlayer(1), target, 8, kNoBlock), 5)
        << "hrac bez Dodge nevzal obchazku -- fixtura nemeri, co tvrdi";
    EXPECT_NEAR(pathFailProb(plain, plain.getPlayer(1), target, 8, kNoBlock), 0.0, 1e-12);

    // A TED TACKLE: znacka na {7,9} sousedi s OPOUSTENYM polem {6,8}, takze
    // reroll na tom kroku neplati (r. 8566-8571). Zkratka zdrazi na plnou
    // cenu a hrac s Dodge musi skoncit na TEZE obchazce jako trpaslik.
    // ⭐ Tackle je na TEZE znacce, ktera tacklezonu vyroba ⇒ geometrie se
    //   nezmenila ani o pole, coz kontrola fixtury nize tvrdi znovu.
    GameState tPlain = makeShortcutVsDetour(false, /*markerHasTackle=*/true);
    GameState tDodgy = makeShortcutVsDetour(true,  /*markerHasTackle=*/true);
    ASSERT_NO_FATAL_FAILURE(assertShortcutFixtureGeometry(tDodgy));
    EXPECT_EQ(pathStepsToward(tDodgy, tDodgy.getPlayer(1), target, 8, kNoBlock), 5)
        << "Tackle u opousteneho pole slevu za Dodge nezrusil";
    EXPECT_EQ(pathStepsToward(tPlain, tPlain.getPlayer(1), target, 8, kNoBlock), 5);
    EXPECT_NEAR(pathFailProb(tDodgy, tDodgy.getPlayer(1), target, 8, kNoBlock), 0.0, 1e-12);
}

// ===========================================================================
// CAST 2 -- DVOUVRSTVOVA DIJKSTRA MENI VYBER CESTY
// ===========================================================================

TEST(RiskWeightedPath, DodgeSkillMakesTheShortcutWorthTakingAndChangesTheRoute) {
    GameState plain = makeShortcutVsDetour(/*moverHasDodge=*/false, /*markerHasTackle=*/false);
    GameState dodgy = makeShortcutVsDetour(/*moverHasDodge=*/true,  /*markerHasTackle=*/false);
    const Position target{9, 5};
    ASSERT_NO_FATAL_FAILURE(assertShortcutFixtureGeometry(plain));
    ASSERT_NO_FATAL_FAILURE(assertShortcutFixtureGeometry(dodgy));

    Position sPlain{-1, -1}, sDodge{-1, -1};
    ASSERT_TRUE(nextStepToward(plain, plain.getPlayer(1), target, 8, kNoBlock, sPlain));
    ASSERT_TRUE(nextStepToward(dodgy, dodgy.getPlayer(1), target, 8, kNoBlock, sDodge));

    // ⭐ POZITIVNI KONTROLA FIXTURY: obchazka MUSI byt o presne jedno pole
    //   delsi a bez dodge, jinak test nemeri prevahu ceny, ale neco jineho.
    ASSERT_EQ(pathStepsToward(plain, plain.getPlayer(1), target, 8, kNoBlock), 5)
        << "obchazka nema pet poli -- fixtura nemeri, co tvrdi";
    ASSERT_NEAR(pathFailProb(plain, plain.getPlayer(1), target, 8, kNoBlock), 0.0, 1e-12)
        << "obchazka neni bez dodge -- fixtura nemeri, co tvrdi";

    // Trpaslik obchazi, elf s Dodge zkracuje. RUZNY PRVNI KROK, ne jen ruzna
    // celkova cena -- na tomhle stoji cely bod zdvojeneho stavu.
    EXPECT_EQ(sPlain, (Position{5, 8})) << "bez dovednosti se melo obchazet";
    EXPECT_EQ(sDodge, (Position{6, 8})) << "s dovednosti se mela vzit zkratka";
    EXPECT_NE(sPlain, sDodge);
    EXPECT_EQ(pathStepsToward(dodgy, dodgy.getPlayer(1), target, 8, kNoBlock), 4);
}

TEST(RiskWeightedPath, TackleNextToTheLeftSquareSuppressesTheRouteChange) {
    GameState plain = makeShortcutVsDetour(/*moverHasDodge=*/false, /*markerHasTackle=*/true);
    GameState dodgy = makeShortcutVsDetour(/*moverHasDodge=*/true,  /*markerHasTackle=*/true);
    const Position target{9, 5};
    ASSERT_NO_FATAL_FAILURE(assertShortcutFixtureGeometry(plain));
    ASSERT_NO_FATAL_FAILURE(assertShortcutFixtureGeometry(dodgy));
    // ⭐ A pozitivni kontrola samotneho Tackle: znacka sousedi s OPOUSTENYM
    //   polem {6,8}, takze na TOM kroku reroll rusi. Bez teto radky by test
    //   prosel i tehdy, kdyby Tackle nesedelo u spravneho pole.
    ASSERT_TRUE(tackleNegatesDodgeReroll(dodgy, dodgy.getPlayer(1), Position{6, 8}))
        << "Tackle nesousedi s opoustenym polem {6,8} -- test by nemeril "
           "zruseni rerollu, ale neco jineho";
    ASSERT_FALSE(tackleNegatesDodgeReroll(dodgy, dodgy.getPlayer(1), Position{5, 9}))
        << "Tackle sousedi i s vlastnim polem {5,9} -- tam ale zadny dodge "
           "neni (TZ 0), takze by to jen zamlzilo, co se meri";

    Position sPlain{-1, -1}, sDodge{-1, -1};
    ASSERT_TRUE(nextStepToward(plain, plain.getPlayer(1), target, 8, kNoBlock, sPlain));
    ASSERT_TRUE(nextStepToward(dodgy, dodgy.getPlayer(1), target, 8, kNoBlock, sDodge));

    // ⭐ Znacka s Tackle nesmi zdrazit ani obchazku, ani zkratku -- jen zrusit
    //   reroll na kroku z {6,8}. Overeno tim, ze bez dovednosti se nic
    //   nezmenilo proti fixture bez Tackle.
    ASSERT_EQ(sPlain, (Position{5, 8}))
        << "znacka s Tackle zmenila i cestu bez dovednosti -- meri se neco jineho";
    ASSERT_EQ(pathStepsToward(plain, plain.getPlayer(1), target, 8, kNoBlock), 5);

    EXPECT_EQ(sDodge, sPlain)
        << "Tackle u opousteneho pole zlevneni zkratky nezrusil";
    EXPECT_EQ(pathStepsToward(dodgy, dodgy.getPlayer(1), target, 8, kNoBlock), 5);
}

// ===========================================================================
// CAST 3 -- REGRESNI ZAMEK NA HRACE BEZ DOVEDNOSTI
//
// ⛔⛔ `nextStepTowardAdjacent` je NASAZENA A UZ ZMERENA cesta M14b (parove
//   A/B, 4 800 dvojic dw-dw). Trpaslici (a vubec vsichni bez Dodge) se nesmi
//   pohnout ani o jednotku klice, jinak by zmena tise premerila neco, co uz
//   je zmerene. Layer 1 je pro ne nedosazitelna (prechod je za `hasDodge`),
//   takze to MA byt bit za bitem tentyz jednovrstvovy Dijkstra.
// ⭐ Zamek je PLOSNY, ne bodovy: prochazi CELE hriste jako cil a michá
//   vysledky vsech ctyr vstupnich bodu do jednoho kontrolniho souctu. Jedna
//   literalni konstanta chrani stovky dotazu. Poridila se spustenim TOHOTO
//   testu proti binarce PRED zmenou.
// ===========================================================================
TEST(RiskWeightedPath, NonDodgeMoverIsBitIdenticalAcrossTheWholePitch) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    mkPlayer(s, 1, TeamSide::HOME, {9, 7}, 3);        // BEZ dovednosti Dodge
    mkPlayer(s, 2, TeamSide::HOME, {8, 5}, 3);        // vlastni telo v ceste
    mkPlayer(s, 11, TeamSide::AWAY, {11, 6}, 3);
    mkPlayer(s, 12, TeamSide::AWAY, {11, 8}, 3);
    mkPlayer(s, 13, TeamSide::AWAY, {7, 9}, 3);
    mkPlayer(s, 14, TeamSide::AWAY, {13, 7}, 3);
    const Player& mover = s.getPlayer(1);

    uint64_t acc = 1469598103934665603ull;
    auto mix = [&acc](int64_t v) { acc = (acc ^ static_cast<uint64_t>(v)) * 1099511628211ull; };

    for (int y = 0; y < Position::PITCH_HEIGHT; ++y) {
        for (int x = 0; x < Position::PITCH_WIDTH; ++x) {
            const Position tgt{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            mix(pathStepsToward(s, mover, tgt, 8, kNoBlock));
            const double pf = pathFailProb(s, mover, tgt, 8, kNoBlock);
            mix(std::llround(pf * 1e9));
            Position st{-1, -1};
            mix(nextStepToward(s, mover, tgt, 8, kNoBlock, st) ? (st.y * 100 + st.x) : -1);
            Position adj{-1, -1};
            mix(nextStepTowardAdjacent(s, mover, tgt, adj) ? (adj.y * 100 + adj.x) : -1);
        }
    }
    (void)takeBlitzPathPicksInSearch();   // citac ramene se tu nesmi vlecet dal

    // ⭐⭐ RE-BASELINE 10.09.2026 -- ZAMERNY, NE TICHY DRIFT.
    //   Puvodni konstanta 10758018192652500411 byla zmerena na binarce
    //   z `f4237f57` (PRED zdvojenim stavu). Zmenila se, protoze se opravila
    //   BRANA dodge v `riskWeightedDijkstra`/`pathFailProb`: dodge se uctuje
    //   pri OPUSTENI pole v tacklezone, ne pri vstupu do ni
    //   (rules_bb2016.txt r. 480-486; obtiznost z cile, r. 503-505).
    //   To je zmena CENIKU pro VSECHNY hrace, tedy i pro tyhle bez Dodge --
    //   pohyb konstanty je tim padem korektni a ocekavany.
    // ⛔ UCEL ZAMKU PRESTO PLATI DAL A JE TO TENTYZ: hlida, ze do vrstvy 0
    //   neprosakuje logika REROLLU (zdvojeny stav). Hrac bez Dodge se pres
    //   `hasDodge` do vrstvy 1 nedostane, takze to MA byt bit za bitem
    //   jednovrstvovy Dijkstra. Posunula se JEN cenova baze, ne to, co zamek
    //   chrani -- kdyby reroll zacal prosakovat, spadne to znovu.
    // ⚠️ Nova konstanta je zmerena na binarce S opravou (dva behy, shodne)
    //   a rucne opsana, ne odvozena z kodu za behu.
    // P170 (07.10.2026): konstanta přepsána podruhé — cena rizika ve výběru cesty stoupla ze 4
    // na 24 polí za jistý pád (záměrná změna, viz `kRiskSafeFirst`). Co zámek hlídá, se nemění.
    // Dřív 4592050832043868488.
    // P349 (8.12.2026): potřetí — `pathFailProb` skládá GFI správně (úspěch (5/6)^n, pravidla ř. 1701-1703; dřív součin
    //   přírůstků selhání). Ověřeno: se starým vzorcem GFI dává přepsaný kód (DodgeRolls) přesně starou konstantu.
    // Dřív 4991738763181773338.
    EXPECT_EQ(acc, 176206099868003409ull)
        << "chovani hrace BEZ dovednosti Dodge se zmenilo -- zdvojeny stav "
           "prosakuje do vrstvy 0 a nasazena cesta M14b se tise premerila";
}

// ===========================================================================
// CAST 4 -- ODSUN OD NOSICE JAKO TIEBREAK VE VYBERU POLE DOSEDNUTI
//          (B-ROUND / pripad 1, 10.09.2026)
//
// Uzivatel: "predřaď ten blitz s vyberem odkud, at jej odsuneš od nosiče."
// Pole dosednuti urcuje UTOCNOU LINII, a odstrceni jde po ni dozadu ⇒ pole
// fixuje MNOZINU kandidatu na odsun, mezi kterymi az potom vybira `P9c`
// (`pushDestScore`, block_handler.cpp). Do dneska se pole dosednuti vybiralo
// VYHRADNE podle ceny cesty a to, k cemu je pole potom dobre, nevazilo nic.
//
// ⛔⛔ ROZSAH JE NOSNY: `nextStepTowardAdjacent` je NASAZENA A ZMERENA cesta
//   M14b. Nova preference smi rozhodovat VYHRADNE pri PRESNE STEJNE cene
//   (`key`), nikdy cenu neprebijet. Test `CheaperSquareWinsEvenWhenItPushesWorse`
//   je presne ten, ktery to hlida -- bez nej je zmena neomezena.
// ===========================================================================

// Sourozenec plosneho zamku vyse, ale s micem V RUKACH SOUPERE: vlastni nosic
// neexistuje ⇒ nova preference nesmi vratit ani jeden krok jinak.
// ⭐⭐ RE-BASELINE 10.09.2026 -- ZAMERNY, tytez duvody jako u zamku vyse.
//   Puvodni konstanta 10651955102882326157 byla zmerena na binarce z
//   `734e34e7`. Opravou brany dodge (uctuje se pri OPUSTENI pole
//   v tacklezone, rules_bb2016.txt r. 480-486; obtiznost z cile r. 503-505)
//   se zmenil CENIK cesty pro vsechny hrace, takze konstanta legitimne
//   putuje.
// ⛔ UCEL ZAMKU JE NEDOTCENY: hlida, ze preference „odsun od NASEHO nosice"
//   nesmi hnout vyberem pole dosednuti, kdyz vlastni nosic NEEXISTUJE (mic
//   drzi souper). Posunula se JEN cenova baze; kdyby ta preference zacala
//   sahat i na cizi mic, spadne to znovu.
// ⚠️ Nova konstanta zmerena na binarce S opravou (dva behy, shodne).
TEST(RiskWeightedPath, EnemyHeldBallDoesNotMoveTheBlitzApproach) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    mkPlayer(s, 1, TeamSide::HOME, {9, 7}, 3);        // BEZ dovednosti Dodge
    mkPlayer(s, 2, TeamSide::HOME, {8, 5}, 3);
    mkPlayer(s, 11, TeamSide::AWAY, {11, 6}, 3);
    mkPlayer(s, 12, TeamSide::AWAY, {11, 8}, 3);
    mkPlayer(s, 13, TeamSide::AWAY, {7, 9}, 3);
    mkPlayer(s, 14, TeamSide::AWAY, {13, 7}, 3);
    s.ball = BallState::carried({11, 6}, 11);         // mic nese SOUPER
    const Player& mover = s.getPlayer(1);

    // Pojistka na fixturu: mic je drzeny, ale NE nasim hracem -- jinak by tenhle
    // zamek merily jinou vetev, nez o ktere tvrdi, ze se nesmi hnout.
    ASSERT_TRUE(s.ball.isHeld);
    ASSERT_EQ(s.getPlayer(s.ball.carrierId).teamSide, TeamSide::AWAY);

    uint64_t acc = 1469598103934665603ull;
    auto mix = [&acc](int64_t v) { acc = (acc ^ static_cast<uint64_t>(v)) * 1099511628211ull; };
    for (int y = 0; y < Position::PITCH_HEIGHT; ++y) {
        for (int x = 0; x < Position::PITCH_WIDTH; ++x) {
            Position adj{-1, -1};
            const Position tgt{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            mix(nextStepTowardAdjacent(s, mover, tgt, adj) ? (adj.y * 100 + adj.x) : -1);
        }
    }
    (void)takeBlitzPathPicksInSearch();

    // P170 (07.10.2026): konstanta přepsána spolu s cenou rizika (4 → 24), dřív 14228315721395697305.
    EXPECT_EQ(acc, 16467411822568785236ull)
        << "mic v rukach SOUPERE zmenil vyber pole dosednuti -- podminka "
           "'nosic je NAS' nedrzi a nasazena cesta M14b se tise premerila";
}

namespace {
// ---------------------------------------------------------------------------
// FIXTURA 4 -- PRSTENEC S DVEMA DIRAMI.
// AWAY cil na {10,7} je obstoupen SESTI nasimi tely, volna zustavaji jen dve
// pole dosednuti: {10,6} (na sever od cile) a {10,8} (na jih). Blitzujici
// startuje z `from`, nas nosic stoji na {10,11}, tedy JIZNE od cile:
//   · dosednuti na {10,8} tlaci cil na SEVER  ({10,6}/{11,6}/{9,6}) -- PRYC
//   · dosednuti na {10,6} tlaci cil na JIH    ({10,8}/{9,8}/{11,8}) -- K NAM
// ⭐ Prstenec je z NASICH hracu zamerne: vlastni telo netvori tacklezonu, takze
//   obe zbyla pole maji tacklezonu PRESNE JEDNU (jen cil sam) a jsou tedy
//   cenove na roven -- rozdil ceny by tiebreak nikdy nepustil ke slovu.
GameState makeRingWithTwoHoles(Position from, bool withCarrier) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    mkPlayer(s, 1, TeamSide::HOME, from, 3);
    const Position ring[6] = {{9,6},{9,7},{9,8},{11,6},{11,7},{11,8}};
    for (int i = 0; i < 6; ++i) mkPlayer(s, 2 + i, TeamSide::HOME, ring[i], 3);
    mkPlayer(s, 11, TeamSide::AWAY, {10, 7}, 3);
    if (withCarrier) {
        mkPlayer(s, 8, TeamSide::HOME, {10, 11}, 3);
        s.ball = BallState::carried({10, 11}, 8);
    }
    return s;
}

// Kolik poli sousedicich s cilem je vubec volnych -- pojistka, ze fixtura
// postavila to, co si o ni myslim (⭐ pravidlo projektu: fixtura se overuje,
// jinak muze test projit i pri spatnem vzorci).
int freeAdjacentCount(const GameState& s, Position target) {
    int n = 0;
    for (Position p : target.getAdjacent())
        if (p.isOnPitch() && !s.getPlayerAtPosition(p)) ++n;
    return n;
}

}  // namespace

// TEST 1: pri STEJNE cene rozhodne smer odsunu.
TEST(BlitzApproach, EqualCostPicksTheSquareThatPushesAwayFromOurCarrier) {
    const Position kFrom{13, 7}, kTarget{10, 7};
    GameState noBall = makeRingWithTwoHoles(kFrom, /*withCarrier=*/false);
    GameState withBall = makeRingWithTwoHoles(kFrom, /*withCarrier=*/true);

    // --- POJISTKY NA FIXTURU ---
    ASSERT_EQ(freeAdjacentCount(noBall, kTarget), 2)
        << "prstenec nema presne dve diry -- test meri jinou geometrii";
    const Player& mover = noBall.getPlayer(1);
    // Ceny na obe diry se musi ROVNAT (delka i riziko), jinak tiebreak nema co
    // rozhodovat a test by prosel i pro spatny vzorec.
    const int stepsN = pathStepsToward(noBall, mover, {10, 6}, 8, kTarget);
    const int stepsS = pathStepsToward(noBall, mover, {10, 8}, 8, kTarget);
    ASSERT_EQ(stepsN, 3);
    ASSERT_EQ(stepsS, 3) << "cesty na obe diry nejsou stejne dlouhe";
    ASSERT_DOUBLE_EQ(pathFailProb(noBall, mover, {10, 6}, 8, kTarget),
                     pathFailProb(noBall, mover, {10, 8}, 8, kTarget))
        << "riziko obou cest se lisi -- klice tedy nejsou shodne";

    // Bez nosice vyhrava porad prvni nalezene minimum (severni dira {10,6},
    // prvni krok {12,6}) -- kontrolni strana paru.
    Position stepNoBall{-1, -1};
    ASSERT_TRUE(nextStepTowardAdjacent(noBall, mover, kTarget, stepNoBall));
    EXPECT_EQ(stepNoBall, Position(12, 6));

    // S nasim nosicem na JIHU se ma vzit JIZNI dira {10,8}, protoze odtud
    // odstrceni miri na sever, PRYC od nosice.
    Position step{-1, -1};
    ASSERT_TRUE(nextStepTowardAdjacent(withBall, withBall.getPlayer(1), kTarget, step));
    EXPECT_EQ(step, Position(12, 8))
        << "blitzujici dosedl na stranu, ze ktere tlaci cil NA nosice";
}

// ⭐⭐ CITAC TIEBREAKU: musi tiknout, KDYZ se volba zmenila -- a jen tehdy.
// ⛔ Poucení z B2 a P35 (`macro_actions.cpp:664-670`): citac, ktery tika i tam,
//   kde se volba nezmenila, hlasi „rameno jednalo" o rameni, ktere se jen
//   divalo. Proto se tu meri OBOJI strana paru na TYCH SAMYCH fixturach:
//   s nosicem se volba meni (flip), bez nosice se nemeni (eligible ani flip).
// ⭐ A `Eligible` je jmenovatel: kdyby `Flips` byly nekdy 0, teprve on odlisi
//   „shody cen nejsou" od „citac je rozbity".
TEST(BlitzApproach, TiebreakCounterTicksOnlyWhenThePickActuallyChanged) {
    const Position kFrom{13, 7}, kTarget{10, 7};

    // (a) BEZ nosice: tiebreak se nesmi ani zapocitat do jmenovatele
    takeBlitzPushTieEligibleInSearch();
    takeBlitzPushTieFlipsInSearch();
    GameState noBall = makeRingWithTwoHoles(kFrom, /*withCarrier=*/false);
    Position s1{-1, -1};
    ASSERT_TRUE(nextStepTowardAdjacent(noBall, noBall.getPlayer(1), kTarget, s1));
    EXPECT_EQ(takeBlitzPushTieEligibleInSearch(), 0)
        << "bez naseho nosice nema co byt „eligible“";
    EXPECT_EQ(takeBlitzPushTieFlipsInSearch(), 0);

    // (b) S nosicem na jihu: volba se PROKAZATELNE meni (viz test vyse),
    //     takze musi tiknout i jmenovatel i flip
    GameState withBall = makeRingWithTwoHoles(kFrom, /*withCarrier=*/true);
    Position s2{-1, -1};
    ASSERT_TRUE(nextStepTowardAdjacent(withBall, withBall.getPlayer(1), kTarget, s2));
    ASSERT_EQ(s2, Position(12, 8)) << "fixtura uz nemeni volbu -- citac by merl neco jineho";
    EXPECT_EQ(takeBlitzPushTieEligibleInSearch(), 1);
    EXPECT_EQ(takeBlitzPushTieFlipsInSearch(), 1)
        << "volba se zmenila, ale citac to nezaznamenal";

    // (c) POZITIVNI KONTROLA JMENOVATELE: nosic je, ale volba se NEMENI
    //     (nosic na SEVERU => vyhrava tataz severni dira jako bez nosice)
    //     ⇒ eligible tiká, flip NE. Bez tehle strany by test prosel i pro
    //     citac, ktery tika pri kazdem volani s nosicem.
    GameState north = makeRingWithTwoHoles(kFrom, /*withCarrier=*/true);
    north.getPlayer(8).position = Position{10, 3};      // nosic je hrac 8
    north.ball = BallState::carried({10, 3}, 8);
    Position s3{-1, -1};
    ASSERT_TRUE(nextStepTowardAdjacent(north, north.getPlayer(1), kTarget, s3));
    ASSERT_EQ(s3, Position(12, 6)) << "nosic na severu ma nechat vyhrat SEVERNI diru";
    EXPECT_EQ(takeBlitzPushTieEligibleInSearch(), 1);
    EXPECT_EQ(takeBlitzPushTieFlipsInSearch(), 0)
        << "volba se nezmenila, a presto citac tikl -- meri pritomnost nosice, ne ucinek";
}

// TEST 2: ⛔ TENHLE TEST DRZI ROZSAH. Kdyz se ceny LISI, vyhrava LEVNEJSI pole,
// i kdyz tlaci hur -- jinak by z tiebreaku byla nova optimalizace a nasazena
// cesta M14b by se tise premerila.
TEST(BlitzApproach, CheaperSquareWinsEvenWhenItPushesTowardOurCarrier) {
    const Position kFrom{13, 7}, kTarget{10, 7};
    GameState s = makeRingWithTwoHoles(kFrom, /*withCarrier=*/true);
    // Jedno telo navic na {12,8} zdrazi JIZNI (lepe tlacici) cestu o pole.
    mkPlayer(s, 9, TeamSide::HOME, {12, 8}, 3);

    // --- POJISTKY NA FIXTURU ---
    ASSERT_EQ(freeAdjacentCount(s, kTarget), 2);
    const Player& mover = s.getPlayer(1);
    const int stepsN = pathStepsToward(s, mover, {10, 6}, 8, kTarget);
    const int stepsS = pathStepsToward(s, mover, {10, 8}, 8, kTarget);
    ASSERT_EQ(stepsN, 3);
    ASSERT_EQ(stepsS, 4)
        << "ceny se nelisi -- test by pak nemohl dokazat, ze cena je primarni";

    Position step{-1, -1};
    ASSERT_TRUE(nextStepTowardAdjacent(s, mover, kTarget, step));
    EXPECT_EQ(step, Position(12, 6))
        << "odsun prebil CENU cesty -- z tiebreaku se stala optimalizace";
}

// ---------------------------------------------------------------------------
// P77-review (30.09.2026): Break Tackle je 1x za kolo, takze v ceste se dvema
// uhyby plati Sila jen pro PRVNI. `pathFailProb` ho dosud pocital na oba.
// Koridor: start (10,7) v zonach (10,6)+(10,8); kazde prostredni pole je
// v zone, cil (12,7) ne => kazda cesta ma presne dva uhyby.
//   1. uhyb se Silou 4: 7-4-1 + 1 zona = 3+  => P(uspech) 4/6
//   2. uhyb uz s AG2:   7-2-1 + 0 zon  = 4+  => P(uspech) 3/6
//   P(neuspech) = 1 - 12/36 = 2/3. S chybou (oba se Silou) 1 - 20/36 = 0,444.
// ---------------------------------------------------------------------------
TEST(Pathfinder, P77BreakTackleIsPricedOnTheFirstDodgeOnly) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    Player& p = mkPlayer(gs, 1, TeamSide::HOME, {10, 7}, 2);
    p.stats.strength = 4;
    p.skills.add(SkillName::BreakTackle);
    mkPlayer(gs, 12, TeamSide::AWAY, {10, 6}, 3);
    mkPlayer(gs, 13, TeamSide::AWAY, {10, 8}, 3);

    const double pf = pathFailProb(gs, gs.getPlayer(1), {12, 7}, 2, kNoBlock);
    EXPECT_NEAR(pf, 2.0 / 3.0, 1e-9);
}

// ---------------------------------------------------------------------------
// Uživatel 07.10.2026: „elfové by měli umět dodge na volné pole — což je 2 plus — zkontroluj, že
// umějí volit cestu tak, aby uskočili do volného pole, i když cesta není tím přímo vpřed — a toto
// by měli umět všichni — dodge je pro všechny agilní hráče“.
// Pravidla (úhyb): hází se při ODCHODU ze zóny, cíl 7 − AG, +1 za úhyb, −1 za každou zónu na
// CÍLOVÉM poli ⇒ AG 4 do volného pole 2+, do pole v jedné zóně 3+; AG 3 do volného 3+, do zóny 4+.
// Pozice: hráč (10,7), soupeř hned před ním (11,7), cíl (14,7). Přímo vpřed vede každý první krok
// do soupeřovy zóny a z ní se uhýbá podruhé; ústup na sloupec x=9 je úhyb do volného pole a zbytek
// cesty jde obloukem mimo zónu: (9,6) (10,5) (11,5) (12,5) (13,6) (14,7) = 6 polí.
// ---------------------------------------------------------------------------
TEST(RiskWeightedPath, DodgesIntoAFreeSquareAndGoesAroundEvenWhenThatIsNotStraightAhead) {
    for (int agility : {4, 3}) {
        GameState s;
        s.phase = GamePhase::PLAY;
        s.activeTeam = TeamSide::HOME;
        Player& mover = mkPlayer(s, 1, TeamSide::HOME, {10, 7}, agility);
        mover.stats.movement = 7;
        mover.movementRemaining = 7;
        mkPlayer(s, 12, TeamSide::AWAY, {11, 7}, 3);
        const Position target{14, 7};

        const double oneDodgeIntoFree = (agility == 4) ? 1.0 / 6.0 : 2.0 / 6.0;
        EXPECT_NEAR(pathFailProb(s, mover, target, 7, kNoBlock), oneDodgeIntoFree, 1e-9)
            << "AG " << agility << ": jediný hod cesty je úhyb do volného pole";

        Position first{-1, -1};
        ASSERT_TRUE(nextStepToward(s, mover, target, 7, kNoBlock, first));
        EXPECT_EQ(countTacklezones(s, first, TeamSide::HOME, 1), 0)
            << "AG " << agility << ": první krok (" << int(first.x) << "," << int(first.y)
            << ") vede do pole bez soupeřovy zóny, ne přímo vpřed";
    }
}

// Uživatel 07.10.2026: „zkontroluj zároveň, že se takto nově správně cesta počítá pro volbu
// i stejně provede pohyb“. Tatáž pozice jako výše: ocenění cesty (`pathFailProb`, podle něj se
// volí) říká „jeden úhyb na 2+“ — a chůze, krok po kroku přes `nextStepToward` s ubývajícím
// rozpočtem (tak chodí `movePlayerToward`), musí projít přesně takovou cestu: z kontaktu odejde
// jednou, do volného pole, a pak už žádné pole v soupeřově zóně neopustí.
TEST(RiskWeightedPath, TheWalkFollowsTheSameRouteThatWasPriced) {
    for (int agility : {4, 3}) {
        GameState s;
        s.phase = GamePhase::PLAY;
        s.activeTeam = TeamSide::HOME;
        Player& mover = mkPlayer(s, 1, TeamSide::HOME, {10, 7}, agility);
        mover.stats.movement = 7;
        mover.movementRemaining = 7;
        mkPlayer(s, 12, TeamSide::AWAY, {11, 7}, 3);
        const Position target{14, 7};
        const double priced = pathFailProb(s, mover, target, 7, kNoBlock);

        double survive = 1.0;
        int dodges = 0, steps = 0;
        for (int budget = 7; budget > 0 && mover.position != target; --budget) {
            Position next{-1, -1};
            ASSERT_TRUE(nextStepToward(s, mover, target, budget, kNoBlock, next)) << "AG " << agility;
            if (countTacklezones(s, mover.position, TeamSide::HOME, 1) > 0) {
                ++dodges;
                survive *= 1.0 - (calculateDodgeTarget(s, mover, next, mover.position) - 1) / 6.0;
                EXPECT_EQ(countTacklezones(s, next, TeamSide::HOME, 1), 0) << "úhyb vede do volného pole";
            }
            mover.position = next;
            ++steps;
        }
        EXPECT_EQ(mover.position, target) << "AG " << agility << ": chůze došla";
        EXPECT_EQ(dodges, 1) << "AG " << agility;
        EXPECT_EQ(steps, 6) << "AG " << agility << ": oblouk o dvě pole delší než přímá cesta";
        EXPECT_NEAR(1.0 - survive, priced, 1e-9) << "AG " << agility << ": prošlá cesta = oceněná cesta";
    }
}

// ===========================================================================
// P242 (partie 2, 30.10.2026: catcher lidí „tam a zpět“ (17,6)↔(18,6) 4× v plánu tahu; uživatel 2.11.:
// „prověřit“). Příčina: cíl přesunu (18,7) mezitím obsadil spoluhráč, hráč stál vedle něj (vzdálenost 1)
// a `nextStepToward` bral za „nejlepší“ i pole ve STEJNÉ vzdálenosti jako teď ⇒ krok do strany, zpět,
// do strany… až do konce pohybu. Krok, který k cíli nepřiblíží, nemá smysl: prohledávání už vidělo
// všechna dosažitelná pole, a když žádné není blíž, další kroky to nezmění.
// ===========================================================================
TEST(NextStepToward, NoStepWhenNothingReachableIsCloser) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    mkPlayer(s, 1, TeamSide::HOME, {19, 6}, 3);          // cíl (18,7) je vedle
    mkPlayer(s, 2, TeamSide::HOME, {18, 7}, 3);          // spoluhráč na cíli
    Position step{-1, -1};
    EXPECT_FALSE(nextStepToward(s, s.getPlayer(1), {18, 7}, 6, kNoBlock, step))
        << "krok do strany na (" << int(step.x) << "," << int(step.y) << ") k cíli nepřiblíží";

    // pozitivní kontrola: volný cíl — krok na něj
    s.getPlayer(2).position = {10, 10};
    ASSERT_TRUE(nextStepToward(s, s.getPlayer(1), {18, 7}, 6, kNoBlock, step));
    EXPECT_EQ(step, (Position{18, 7}));

    // obcházka zůstává: cíl za soupeřovou zdí, první krok může jít do strany, když cesta pak vede BLÍŽ
    GameState w;
    w.phase = GamePhase::PLAY;
    w.activeTeam = TeamSide::HOME;
    mkPlayer(w, 1, TeamSide::HOME, {10, 7}, 3);
    for (int y = 5; y <= 9; ++y) mkPlayer(w, y - 3, TeamSide::HOME, {11, static_cast<int8_t>(y)}, 3);   // vlastní zeď
    ASSERT_TRUE(nextStepToward(w, w.getPlayer(1), {13, 7}, 6, kNoBlock, step));
    EXPECT_EQ(step.x, 10) << "obchází zeď (krok do strany), protože dál vede blíž";
}

// Review R11 8.12.2026 (nález 5): hráč MIMO HŘIŠTĚ (KO, dav — MCTS replay ho tak potká, viz
// MacroActions.MacroOfAPlayerOffThePitchDoesNothing) nikam nedojde. Dřív hledání startovalo z gridIdx(-1,-1) = -27:
// zápis mimo pole na zásobníku (ASan) a sousedé (0,0), (0,1)… vypadali dosažitelní. Pojistka byla jen u jednoho
// volajícího; test projde veřejné vstupy pathfinderu. Pozitivní kontrola: týž hráč na (1,1) na (0,0) dojde.
TEST(Pathfinder, APlayerOffThePitchReachesNothing) {
    GameState s;
    Player& p = mkPlayer(s, 1, TeamSide::HOME, {1, 1}, 3);
    ASSERT_EQ(pathStepsToward(s, p, {0, 0}, 6, kNoBlock), 1) << "pozitivní kontrola na hřišti";
    p.position = {-1, -1};
    p.state = PlayerState::KO;
    Position step{-1, -1};
    std::vector<Position> reach;
    EXPECT_EQ(pathStepsToward(s, p, {0, 0}, 6, kNoBlock), -1);
    EXPECT_EQ(pathFailProb(s, p, {0, 0}, 6, kNoBlock), -1.0);
    EXPECT_FALSE(nextStepToward(s, p, {0, 0}, 6, kNoBlock, step));
    EXPECT_FALSE(nextStepTowardAdjacent(s, p, {1, 1}, step));
    EXPECT_EQ(optimalPathStepsToAdjacent(s, p, {1, 1}), -1);
    diceFreeReach(s, p, reach);
    EXPECT_TRUE(reach.empty()) << "první z " << reach.size() << ": (" << int(reach.empty() ? 0 : reach[0].x) << ","
                               << int(reach.empty() ? 0 : reach[0].y) << ")";
}

// ============================================================================
// P349 (uživatel 8.12.2026, „1 ano“): nejhorší odpověď soupeře se ČTE — `readArrivalFail` počítá jen hody, kterým se
//   žádná cesta nevyhne. Pravidla: GFI ř. 1701-1703 (každé pole navíc D6, na 1 pád); úhyb ř. 480-486 (hází se při
//   VÝSTUPU z tacklezóny); AG3 úhyb 4+, +1 za úhyb, −1 za každou zónu na cílovém poli.
// ============================================================================
TEST(ReadArrival, TwoGfiSucceedOnFiveSixthsSquared) {
    GameState s;
    s.phase = GamePhase::PLAY;
    const Player& p = mkPlayer(s, 1, TeamSide::HOME, {5, 7}, 3);   // MA6, volné hřiště
    const double want = 1.0 - (5.0 / 6.0) * (5.0 / 6.0);
    EXPECT_NEAR(readArrivalFail(s, p, {13, 7}, 8), want, 1e-12);
    // OPRAVENO 8.12. i v hledané cestě: dřív 1 − 5/6 · (1 − 5/36) = 0,282 místo 0,306
    EXPECT_NEAR(pathFailProb(s, p, {13, 7}, 8, kNoBlock), want, 1e-12);
    EXPECT_EQ(readArrivalFail(s, p, {14, 7}, 8), -1.0) << "9 polí s rozpočtem 8 nedojde";
}

TEST(ReadArrival, LeavingAMarkCostsTheEasiestDodge) {
    GameState s;
    s.phase = GamePhase::PLAY;
    const Player& p = mkPlayer(s, 12, TeamSide::AWAY, {5, 7}, 3);
    mkPlayer(s, 1, TeamSide::HOME, {6, 7}, 3);                        // markuje ho
    // nejlehčí první krok vede mimo zónu: AG3 na 3+, selže 2/6
    EXPECT_NEAR(readArrivalFail(s, p, {9, 7}, 6), 2.0 / 6.0, 1e-12);
    s.getPlayer(1).position = {7, 7};                                 // pozitivní kontrola: nemarkuje ⇒ žádný hod
    EXPECT_EQ(readArrivalFail(s, p, {9, 7}, 6), 0.0);
}

TEST(ReadArrival, TheGapOfACageCostsADodgeOnlyWhenEveryWayInIsMarked) {
    GameState s;
    s.phase = GamePhase::PLAY;
    const Player& p = mkPlayer(s, 12, TeamSide::AWAY, {2, 7}, 3);
    mkPlayer(s, 1, TeamSide::HOME, {5, 6}, 3);
    mkPlayer(s, 2, TeamSide::HOME, {5, 8}, 3);
    // na (5,7) se vstupuje jen z polí v zóně a samo má 2 zóny: AG3 4+, +1, −2 = 5+, selže 4/6
    EXPECT_NEAR(readArrivalFail(s, p, {5, 7}, 6), 4.0 / 6.0, 1e-12);
    s.getPlayer(2).position = {9, 12};                                // (4,8) a (6,8) bez zóny ⇒ vstoupí bez úhybu
    EXPECT_EQ(readArrivalFail(s, p, {5, 7}, 6), 0.0);
}

// Soupeř stojí u mezery a sám je markovaný: buď vkročí rovnou (úhyb do mezery), nebo uhne jinam — a pak ho úhyb
//   do mezery čeká stejně. Úhyb ven na volné pole sám nestačí.
TEST(ReadArrival, AMarkedPlayerNextToTheGapStillDodgesIntoIt) {
    GameState s;
    s.phase = GamePhase::PLAY;
    mkPlayer(s, 1, TeamSide::HOME, {5, 6}, 3);
    mkPlayer(s, 2, TeamSide::HOME, {5, 8}, 3);
    const Player& p = mkPlayer(s, 12, TeamSide::AWAY, {6, 7}, 3);     // v zóně obou
    // rovnou: (5,7) má 2 zóny ⇒ 5+, selže 4/6; oklikou: ven na 3+ a pak stejně 5+ ⇒ horší. Nejlepší pro něj 4/6.
    EXPECT_NEAR(readArrivalFail(s, p, {5, 7}, 6), 4.0 / 6.0, 1e-12);
}

TEST(ReadArrival, BodiesInTheWayDoNotLowerTheThreat) {
    GameState s;
    s.phase = GamePhase::PLAY;
    const Player& p = mkPlayer(s, 12, TeamSide::AWAY, {5, 7}, 3);
    for (int x = 0; x <= 10; ++x) mkPlayer(s, 13 + x, TeamSide::AWAY, {static_cast<int8_t>(x), 4}, 3);   // vlastní zeď
    ASSERT_EQ(pathFailProb(s, p, {5, 1}, 6, kNoBlock), -1.0) << "pozitivní kontrola: hledání zeď obejít nestihne";
    EXPECT_EQ(readArrivalFail(s, p, {5, 1}, 6), 0.0) << "čtení objížďky nepočítá — nejhorší případ";
}

// Slib čtení: nikdy méně nebezpečné než hledaná cesta (selhání ≤ hledané), a kam hledání dojde, tam čtení taky.
TEST(ReadArrival, NeverSaferThanTheSearchedPath) {
    std::mt19937 rng(349);
    int compared = 0, lower = 0;
    for (int board = 0; board < 100; ++board) {
        GameState s;
        s.phase = GamePhase::PLAY;
        std::vector<Position> used;
        auto freeSquare = [&]() {
            for (;;) {
                const Position q{static_cast<int8_t>(rng() % 12), static_cast<int8_t>(rng() % Position::PITCH_HEIGHT)};
                if (std::find(used.begin(), used.end(), q) == used.end()) { used.push_back(q); return q; }
            }
        };
        for (int id = 1; id <= 16; ++id) {
            const TeamSide side = id <= 8 ? TeamSide::HOME : TeamSide::AWAY;
            Player& q = mkPlayer(s, id <= 8 ? id : 3 + id, side, freeSquare(), 1 + static_cast<int>(rng() % 5));
            if (rng() % 4 == 0) q.skills.add(SkillName::Dodge);
            if (rng() % 5 == 0) q.skills.add(SkillName::Tackle);
            if (rng() % 9 == 0) q.skills.add(SkillName::BreakTackle);
            if (rng() % 7 == 0) q.state = PlayerState::PRONE;
        }
        const Player& mover = s.getPlayer(12);
        if (mover.state != PlayerState::STANDING) continue;
        for (int budget = 1; budget <= 8; budget += 3)
            for (int x = 0; x < 12; ++x) for (int y = 0; y < Position::PITCH_HEIGHT; ++y) {
                const Position t{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                if (s.getPlayerAtPosition(t)) continue;
                const double searched = pathFailProb(s, mover, t, budget, kNoBlock);
                if (searched < 0.0) continue;
                const double read = readArrivalFail(s, mover, t, budget);
                ++compared;
                ASSERT_GE(read, 0.0) << "deska " << board << " cíl (" << x << "," << y << ") rozpočet " << budget;
                EXPECT_LE(read, searched + 1e-12) << "deska " << board << " cíl (" << x << "," << y << ") rozpočet " << budget;
                if (read < searched - 1e-9) ++lower;
            }
    }
    EXPECT_GT(compared, 1500);
    EXPECT_GT(lower, 30) << "pozitivní kontrola: čtení se od hledání někde liší (jinak test nic neměří)";
}

// P349 (review M1): brána P245 bod 3 („nosič by stejně skóroval“) se čte — šance nikdy pod hledanou (nejhorší případ).
TEST(ReadArrival, TheCarriersTouchdownChanceIsReadAndNeverBelowTheSearch) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::AWAY;
    Player& c = mkPlayer(s, 1, TeamSide::HOME, {17, 7}, 3);           // 8 polí do zóny x = 25, MA 6 ⇒ 2× GFI
    EXPECT_NEAR(readCarrierTdChance(s, c), (5.0 / 6.0) * (5.0 / 6.0), 1e-12);
    EXPECT_GE(readCarrierTdChance(s, c) + 1e-12, carrierNextTurnOutlook(s, c, 1.0 / 3.0).tdChance);
    for (int y = 3; y <= 11; ++y) mkPlayer(s, 9 + y, TeamSide::AWAY, {21, static_cast<int8_t>(y)}, 3);   // zeď v cestě
    EXPECT_GE(readCarrierTdChance(s, c) + 1e-12, carrierNextTurnOutlook(s, c, 1.0 / 3.0).tdChance);
    EXPECT_GT(readCarrierTdChance(s, c), carrierNextTurnOutlook(s, c, 1.0 / 3.0).tdChance + 0.05)
        << "pozitivní kontrola: zeď hledání zdrží, čtení ne";
    c.position = {16, 7};                                             // 9 polí: nedoběhne
    EXPECT_EQ(readCarrierTdChance(s, c), 0.0);
}
