<?php

declare(strict_types=1);

namespace App\Tests\Support;

use App\Database;
use PHPUnit\Framework\Attributes\After;
use PHPUnit\Framework\Attributes\Before;

/**
 * Každý test zapisující do sdílené PostgreSQL běží v transakci, která se na konci vrátí.
 *
 * Proč: souběžné běhy téže sady (Infection s více vlákny, paralelní phpunit) vkládají stejná
 * jména a e-maily ⇒ unikátní klíče kolidovaly a `tearDown` jednoho běhu mazal data druhého
 * (naměřeno 9. 12. 2026: 34 z 35 souběžných běhů DB testů selhalo). Nepotvrzená data jiný běh
 * nevidí a druhý zápis téhož unikátního klíče počká na rollback prvního.
 *
 * Funguje, protože `src/` vlastní transakce neotevírá a vše jde přes `Database::getConnection()`.
 * Pořadí: transakce začne PŘED `setUp` (priorita 1 > 0 u setUp) a vrátí se PO `tearDown` (priorita -1).
 */
trait DatabaseTransaction
{
    #[Before(1)]
    protected function zacitTransakci(): void
    {
        Database::getConnection()->beginTransaction();
    }

    #[After(-1)]
    protected function vratitTransakci(): void
    {
        $pdo = Database::getConnection();
        if ($pdo->inTransaction() === true) {
            $pdo->rollBack();
        }
    }
}
