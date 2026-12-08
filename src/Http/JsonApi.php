<?php

declare(strict_types=1);

namespace App\Http;

use App\ValueObject\Raw;

/**
 * R37 (8.12.2026, duplicity): JSON odpověď a tělo požadavku pro API kontrolery — dřív třikrát tytéž metody.
 * Tělo musí být JSON objekt (dřív jen anotace @var; teď kontrola ⇒ ValidationException ⇒ 4xx).
 */
trait JsonApi
{
    /**
     * @return array<string, mixed>
     */
    private function getJsonBody(): array
    {
        $raw = file_get_contents('php://input');
        if ($raw === false || $raw === '') {
            return [];
        }
        $data = json_decode($raw, true);

        return $data === null ? [] : Raw::toMap($data, 'tělo požadavku');
    }

    /**
     * @param array<string, mixed> $data
     */
    private function json(array $data, int $statusCode = 200): void
    {
        http_response_code($statusCode);
        header('Content-Type: application/json');
        echo json_encode($data, JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE);
    }
}
