#include "bb/pass_handler.h"
#include "bb/block_handler.h"   // P225: čítač odmítnutých Stand Firm
#include "bb/macro_actions.h"   // P157: čítač stropu úhybu
#include "bb/pathfinder.h"   // P395a: čítač Sure Feet v odhadu GFI
#include "bb/game_simulator.h"
#include "bb/kickoff_handler.h"   // P407 čítač výkopů
#include "bb/policies.h"
#include "bb/roster.h"
#include "bb/value_function.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <cstring>
#include <chrono>
#include <memory>

using namespace bb;

namespace {

struct Options {
    std::string homeAI = "random";
    std::string awayAI = "random";
    int games = 100;
    int timeBudgetMs = 1000;
    std::string weightsPath;
    double explorationC = 1.41;
    uint32_t seed = 42;
    std::string homeRoster = "human";
    std::string awayRoster = "human";
    bool verbose = false;
};

// OPRAVENO 01.10.2026 — tady byl tichý návrat na Humany: překlep v názvu soupisky v nočním skriptu by
// změřil jiný tým a nikdo by to nepoznal (výpis ukáže jen „Human“). Neznámé jméno = chyba a konec.
const TeamRoster& getRoster(const std::string& name) {
    const TeamRoster* r = getRosterByName(name);
    if (r) return *r;
    std::cerr << "Neznámá soupiska: \"" << name << "\" (viz --help)\n";
    std::exit(1);
}

void printUsage() {
    std::cout << "Usage: mcts_cli [options]\n"
              << "\nOptions:\n"
              << "  --home=POLICY     Home AI: random, greedy, mcts (default: random)\n"
              << "  --away=POLICY     Away AI: random, greedy, mcts (default: random)\n"
              << "  --games=N         Number of games (default: 100)\n"
              << "  --time=MS         MCTS time budget in ms (default: 1000)\n"
              << "  --weights=PATH    Path to weights JSON file\n"
              << "  --exploration=C   UCT exploration constant (default: 1.41)\n"
              << "  --seed=N          RNG seed (default: 42)\n"
              << "  --home-roster=R   Home roster: human, orc, skaven, dwarf, wood-elf, chaos,\n"
              << "                    undead, lizardmen, dark-elf, halfling, norse, high-elf,\n"
              << "                    vampire, amazon, necromantic, bretonnian, khemri, goblin,\n"
              << "                    chaos-dwarf, ogre, nurgle, pro-elf, slann, underworld,\n"
              << "                    khorne, chaos-pact (default: human)\n"
              << "  --away-roster=R   Same roster options as --home-roster (default: human)\n"
              << "  --verbose         Print per-game results\n"
              << "  --help            Show this help\n";
}

Options parseArgs(int argc, char* argv[]) {
    Options opts;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.find("--home=") == 0) opts.homeAI = arg.substr(7);
        else if (arg.find("--away=") == 0) opts.awayAI = arg.substr(7);
        else if (arg.find("--games=") == 0) opts.games = std::stoi(arg.substr(8));
        else if (arg.find("--time=") == 0) opts.timeBudgetMs = std::stoi(arg.substr(7));
        else if (arg.find("--weights=") == 0) opts.weightsPath = arg.substr(10);
        else if (arg.find("--exploration=") == 0) opts.explorationC = std::stod(arg.substr(14));
        else if (arg.find("--seed=") == 0) opts.seed = static_cast<uint32_t>(std::stoul(arg.substr(7)));
        else if (arg.find("--home-roster=") == 0) opts.homeRoster = arg.substr(14);
        else if (arg.find("--away-roster=") == 0) opts.awayRoster = arg.substr(14);
        else if (arg == "--verbose") opts.verbose = true;
        else if (arg == "--help") { printUsage(); exit(0); }
        else { std::cerr << "Unknown option: " << arg << "\n"; printUsage(); exit(1); }
    }
    return opts;
}

} // anonymous namespace

int main(int argc, char* argv[]) {
    Options opts = parseArgs(argc, argv);

    // Load value function if specified
    std::unique_ptr<ValueFunction> valueFn;
    if (!opts.weightsPath.empty()) {
        valueFn = loadValueFunction(opts.weightsPath);
        if (!valueFn) {
            std::cerr << "Failed to load weights from: " << opts.weightsPath << "\n";
            return 1;
        }
        std::cout << "Loaded weights from " << opts.weightsPath << "\n";
    }

    const TeamRoster& homeRoster = getRoster(opts.homeRoster);
    const TeamRoster& awayRoster = getRoster(opts.awayRoster);

    MCTSConfig mctsConfig;
    mctsConfig.timeBudgetMs = opts.timeBudgetMs;
    mctsConfig.explorationC = opts.explorationC;
    mctsConfig.verbose = opts.verbose;

    std::cout << "Match: " << opts.homeAI << " (" << homeRoster.name << ") vs "
              << opts.awayAI << " (" << awayRoster.name << ")\n";
    std::cout << "Games: " << opts.games << "\n";
    if (opts.homeAI == "mcts" || opts.awayAI == "mcts") {
        std::cout << "MCTS time budget: " << opts.timeBudgetMs << "ms\n";
    }

    int homeWins = 0, awayWins = 0, draws = 0;
    int totalHomeScore = 0, totalAwayScore = 0;

    auto benchStart = std::chrono::steady_clock::now();

    for (int g = 0; g < opts.games; ++g) {
        uint32_t gameSeed = opts.seed + g;
        DiceRoller dice(gameSeed);

        // Create policies
        // For MCTS, each game gets its own policy instance with unique seed
        std::unique_ptr<MCTSPolicy> homeMCTS, awayMCTS;

        ActionSelector homePolicy;
        if (opts.homeAI == "mcts") {
            homeMCTS = std::make_unique<MCTSPolicy>(valueFn.get(), mctsConfig, gameSeed * 31);
            homePolicy = [&](const GameState& s) { return (*homeMCTS)(s); };
        } else if (opts.homeAI == "greedy") {
            homePolicy = [&dice](const GameState& s) { return greedyPolicy(s, dice); };
        } else {
            homePolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };
        }

        ActionSelector awayPolicy;
        if (opts.awayAI == "mcts") {
            awayMCTS = std::make_unique<MCTSPolicy>(valueFn.get(), mctsConfig, gameSeed * 37);
            awayPolicy = [&](const GameState& s) { return (*awayMCTS)(s); };
        } else if (opts.awayAI == "greedy") {
            awayPolicy = [&dice](const GameState& s) { return greedyPolicy(s, dice); };
        } else {
            awayPolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };
        }

        GameResult result = simulateGame(homeRoster, awayRoster,
                                          homePolicy, awayPolicy, dice);

        totalHomeScore += result.homeScore;
        totalAwayScore += result.awayScore;

        if (result.homeScore > result.awayScore) homeWins++;
        else if (result.awayScore > result.homeScore) awayWins++;
        else draws++;

        if (opts.verbose) {
            std::cout << "Game " << (g + 1) << ": "
                      << result.homeScore << "-" << result.awayScore
                      << " (" << result.totalActions << " actions)\n";
        }
    }

    auto benchEnd = std::chrono::steady_clock::now();
    double totalSec = std::chrono::duration<double>(benchEnd - benchStart).count();

    std::cout << "\n=== Results ===\n";
    std::cout << "Home wins: " << homeWins << " (" << (100.0 * homeWins / opts.games) << "%)\n";
    std::cout << "Away wins: " << awayWins << " (" << (100.0 * awayWins / opts.games) << "%)\n";
    std::cout << "Draws:     " << draws << " (" << (100.0 * draws / opts.games) << "%)\n";
    std::cout << "Avg score: " << (1.0 * totalHomeScore / opts.games)
              << " - " << (1.0 * totalAwayScore / opts.games) << "\n";
    std::cout << "Time:      " << totalSec << "s ("
              << (opts.games / totalSec) << " games/sec)\n";
    // Animosity (ř. 7796-7811): hody, z nich 1 (míč zůstal / přesměrován), přesměrování kouče (kumulativně, i v hledání).
    long anim[3]; takeAnimosityCounts(anim);
    std::cout << "Animosity: hodů " << anim[0] << ", odmítnuto (1) " << anim[1] << ", přesměrováno " << anim[2] << "\n";
    // P225: pozitivní kontrola mechanismu (u mcts tiká i v simulacích hledání, u greedy jen v partiích).
    std::cout << "P225 Stand Firm odmítnut (past na Frenzy): " << takeStandFirmDeclinedForFrenzy() << "\n";
    // P309: četnost volby Juggernautu (Both Down útočníka s Juggernautem v blitzu; ponecháno = nepřevedeno na Pushed).
    const JuggernautBothDowns jugg = takeJuggernautBothDowns();
    std::cout << "P309 Juggernaut Both Down v blitzu: " << jugg.total << ", ponecháno: " << jugg.kept << "\n";
    // P310: Piling On — kolikrát se smělo (skill, stojí vedle, přehoz v tahu) a kolikrát ho AI použila.
    const PilingOnCounts po = takePilingOnCounts();
    std::cout << "P310 Piling On nabídnuto: " << po.offered << ", brnění: " << po.armour << ", zranění: " << po.injury << "\n";
    // P149/P157: strop úhybu — zastavená chůze, vyřazený blitzující, tah bez nabídky blitzu kvůli stropu (tiká i v hledání).
    long cap[3]; takeDodgeCapStops(cap);
    std::cout << "P157 strop: chůze " << cap[0] << ", blitzující " << cap[1] << ", blitz bez nabídky " << cap[2] << "\n";

    // P379 / P379b: příprava surfu a surfy samotné (přímo blokovaný obránce v davu; u greedy jen v partiích).
    long surf[4]; takeSurfSetups(surf);
    std::cout << "P379 surf: follow-up vynechán " << surf[0] << ", blitz na pole rány do davu " << surf[1]
              << "; v davu po bloku " << surf[2] << ", po blitzu " << surf[3] << "\n";

    // P407: výkopy — s Kickem (na povoleném místě), půleno, touchback.
    long p407[4]; takeP407Kickoffs(p407);
    std::cout << "P407 výkop: výkopů " << p407[0] << ", s Kick " << p407[1] << ", půleno " << p407[2] << ", touchback "
              << p407[3] << "\n";
    // Leader (25.12.2026): poločasů s Leader přehozem a z nich využitých, po stranách.
    long leader[4]; takeLeaderRerolls(leader);
    std::cout << "Leader: domácí poločasů s přehozem " << leader[0] << ", využito " << leader[1] << " | hosté poločasů "
              << leader[2] << ", využito " << leader[3] << "\n";
    // P404: náhradníci z lavičky po rozestavení (uživatel 22.12.2026: „umíme zkontrolovat, že při zranění nastoupí náhradník?“)
    long p404[3]; takeP404BenchSubs(p404);
    std::cout << "P404 lavička: rozestavení " << p404[0] << ", s náhradníkem " << p404[1] << ", náhradníků na hřišti " << p404[2] << "\n";
    // Halfling Master Chef (25.12.2026): po stranách poločasů / získáno / odebráno soupeři / propadlo; histogram úspěchů.
    long chef[12]; takeMasterChef(chef);
    std::cout << "Kuchař: domácí poločasů " << chef[0] << ", získáno " << chef[1] << ", odebráno soupeři " << chef[2]
              << ", propadlo " << chef[3] << " | hosté poločasů " << chef[4] << ", získáno " << chef[5]
              << ", odebráno soupeři " << chef[6] << ", propadlo " << chef[7] << " | úspěchů 0/1/2/3: " << chef[8]
              << "/" << chef[9] << "/" << chef[10] << "/" << chef[11] << "\n";
    // P389: blitz do pruhu klece ve skutečném tahu makro AI (greedy/mcts tu makra nehrají ⇒ 0; Python `take_p389`).
    long p389[kP389Counters]; takeP389LaneHelper(p389);
    std::cout << "P389 pruh klece: napřed pomocník " << p389[0] << " (padl " << p389[1] << "), na 2+ kostky " << p389[2]
              << ", pojistka " << p389[3] << "\n";

    // P395a: Sure Feet v odhadu GFI — skutečný tah (rozbalení) a všude (i hledání, kumulativně).
    long p395r[kP395aCounters], p395all[kP395aCounters]; takeP395a(p395r); p395aSnapshot(p395all);
    std::cout << "P395a Sure Feet: odhady GFI " << p395r[0] << ", se Sure Feet " << p395r[1] << "; převrácená rozhodnutí: pruh "
              << p395r[2] << ", blok ze dvora " << p395r[3] << ", GFI přesunu " << p395r[4] << ", odskok " << p395r[5]
              << ", nosič přes GFI " << p395r[6] << ", klec přes GFI " << p395r[7]
              << " | vč. hledání: odhady " << p395all[0] << ", se SF " << p395all[1] << ", pruh " << p395all[2] << ", dvůr "
              << p395all[3] << ", přesun " << p395all[4] << ", odskok " << p395all[5] << ", nosič " << p395all[6]
              << ", klec " << p395all[7] << "\n";

    // P381: obrana před surfem — na konci tahu strany: hráči na kraji, z nich v dosahu soupeřova blitzu do davu; surfy dostané.
    long p381[2 * kP381PerSide]; takeP381(p381);
    for (int k = 0; k < 2; ++k) {
        const long* v = p381 + kP381PerSide * k;
        std::cout << "P381 " << (k == 0 ? "domácí" : "hosté") << ": tahů " << v[0] << ", na kraji " << v[1]
                  << ", v dosahu surfu " << v[2] << " (došel " << v[6] << ", jednal bez pohybu " << v[7] << ", nejednal v zóně "
                  << v[8] << ", nejednal volný " << v[9] << "; po turnoveru " << v[10] << "), nosič na kraji " << v[3]
                  << ", nosič v dosahu " << v[4] << ", surfů dostal " << v[5] << "\n";
    }

    return 0;
}
