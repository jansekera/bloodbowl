<?php

declare(strict_types=1);

namespace App\Container;

use App\AI\AICoachInterface;
use App\AI\GreedyAICoach;
use App\AI\LearningAICoach;
use App\Controller\ApiController;
use App\Controller\MatchApiController;
use App\Controller\MatchPageController;
use App\Controller\PageController;
use App\Controller\TeamApiController;
use App\Controller\TeamPageController;
use App\Engine\ActionResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\Pathfinder;
use App\Engine\RandomDiceRoller;
use App\Engine\RulesEngine;
use App\Engine\TacklezoneCalculator;
use App\Repository\CoachRepository;
use App\Repository\MatchEventRepository;
use App\Repository\MatchPlayerRepository;
use App\Repository\MatchRepository;
use App\Repository\PlayerRepository;
use App\Repository\RaceRepository;
use App\Repository\SkillRepository;
use App\Repository\TeamRepository;
use App\Event\EventDispatcher;
use App\Event\EventDispatcherInterface;
use App\Event\GameEventOccurred;
use App\Event\Listener\EventCollector;
use App\Event\Listener\GameLogListener;
use App\Exception\ValidationException;
use App\Service\AuthService;
use App\Service\MatchService;
use App\Service\SPPService;
use App\Service\TeamService;
use App\Validation\RosterValidator;
use Twig\Environment;
use Twig\Loader\FilesystemLoader;
use Twig\TwigFunction;
use App\Twig\AssetUrl;

final class ServiceProvider
{
    public static function register(Container $container): void
    {
        // Twig
        $container->set(Environment::class, function () {
            $loader = new FilesystemLoader(__DIR__ . '/../../templates');
            $twig = new Environment($loader, ['cache' => false]);
            $twig->addFunction(new TwigFunction('asset', new AssetUrl(__DIR__ . '/../../public')));   // P313

            return $twig;
        });

        // Repositories
        $container->set(CoachRepository::class, fn() => new CoachRepository());
        $container->set(RaceRepository::class, fn() => new RaceRepository());
        $container->set(SkillRepository::class, fn() => new SkillRepository());
        $container->set(TeamRepository::class, fn() => new TeamRepository());
        $container->set(PlayerRepository::class, fn() => new PlayerRepository());
        $container->set(MatchRepository::class, fn() => new MatchRepository());
        $container->set(MatchPlayerRepository::class, fn() => new MatchPlayerRepository());
        $container->set(MatchEventRepository::class, fn() => new MatchEventRepository());

        // Engine
        $container->set(DiceRollerInterface::class, fn() => new RandomDiceRoller());
        $container->set(TacklezoneCalculator::class, fn() => new TacklezoneCalculator());
        $container->set(Pathfinder::class, fn(Container $c) => new Pathfinder(
            $c->get(TacklezoneCalculator::class),
        ));
        // Resolvery s kostkami staví ActionResolver sám nad záznamem hodů (recenze 30.10. C/1).
        $container->set(ActionResolver::class, fn(Container $c) => new ActionResolver(
            $c->get(DiceRollerInterface::class),
        ));
        $container->set(RulesEngine::class, fn(Container $c) => new RulesEngine(
            $c->get(Pathfinder::class),
        ));

        // Validation
        $container->set(RosterValidator::class, fn(Container $c) => new RosterValidator(
            $c->get(PlayerRepository::class),
        ));

        // AI — use LearningAICoach if trained weights exist, otherwise GreedyAICoach
        $container->set(AICoachInterface::class, fn() => self::aiKoucZeSouboruVah(dirname(__DIR__, 2) . '/weights.json'));

        // Event system
        $container->set(EventDispatcherInterface::class, function (Container $c) {
            $dispatcher = new EventDispatcher();
            $dispatcher->subscribe(GameEventOccurred::class, new GameLogListener(
                $c->get(MatchEventRepository::class),
            ));
            return $dispatcher;
        });

        // Services
        $container->set(AuthService::class, fn(Container $c) => new AuthService(
            $c->get(CoachRepository::class),
        ));
        $container->set(SPPService::class, fn() => new SPPService());
        $container->set(TeamService::class, fn(Container $c) => new TeamService(
            $c->get(TeamRepository::class),
            $c->get(PlayerRepository::class),
            $c->get(RaceRepository::class),
            $c->get(RosterValidator::class),
            $c->get(SkillRepository::class),
            $c->get(SPPService::class),
        ));
        $container->set(MatchService::class, function (Container $c) {
            $service = new MatchService(
                $c->get(MatchRepository::class),
                $c->get(MatchPlayerRepository::class),
                $c->get(MatchEventRepository::class),
                $c->get(TeamRepository::class),
                $c->get(RulesEngine::class),
                $c->get(DiceRollerInterface::class),
                $c->get(AICoachInterface::class),
                $c->get(SPPService::class),
                $c->get(PlayerRepository::class),
            );
            $service->setLogDir(__DIR__ . '/../../logs/games');
            return $service;
        });

        // Controllers
        $container->set(ApiController::class, fn(Container $c) => new ApiController(
            $c->get(RaceRepository::class),
            $c->get(SkillRepository::class),
        ));
        $container->set(TeamApiController::class, fn(Container $c) => new TeamApiController(
            $c->get(AuthService::class),
            $c->get(TeamService::class),
            $c->get(TeamRepository::class),
        ));
        $container->set(TeamPageController::class, fn(Container $c) => new TeamPageController(
            $c->get(AuthService::class),
            $c->get(TeamService::class),
            $c->get(TeamRepository::class),
            $c->get(RaceRepository::class),
            $c->get(Environment::class),
        ));
        $container->set(MatchApiController::class, fn(Container $c) => new MatchApiController(
            $c->get(AuthService::class),
            $c->get(MatchService::class),
        ));
        $container->set(MatchPageController::class, fn(Container $c) => new MatchPageController(
            $c->get(AuthService::class),
            $c->get(MatchService::class),
            $c->get(TeamRepository::class),
            $c->get(MatchRepository::class),
            $c->get(Environment::class),
        ));
        $container->set(PageController::class, fn(Container $c) => new PageController(
            $c->get(AuthService::class),
            $c->get(RaceRepository::class),
            $c->get(Environment::class),
        ));
    }

    /**
     * Kouč webové hry: LearningAICoach, když soubor vah existuje, jinak GreedyAICoach.
     * P459 (31.12.2026): vadný soubor vah je chyba konfigurace serveru, ne vstupu hráče — `ValidationException`
     * (od P459 s cestou k souboru) by `ErrorResponse` ukázal jako 422 s textem; jako `RuntimeException` je to
     * obecná 500 a celý text i s cestou jde jen do logu (P115).
     */
    public static function aiKoucZeSouboruVah(string $weightsFile): AICoachInterface
    {
        if (file_exists($weightsFile) === true) {
            try {
                return new LearningAICoach($weightsFile, 0.0);
            } catch (ValidationException $e) {
                throw new \RuntimeException('Soubor vah AI kouče na serveru je vadný.', 0, $e);
            }
        }
        return new GreedyAICoach();
    }
}
