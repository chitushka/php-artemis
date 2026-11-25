<?php
function connection(): Artemis\Connection
{
    $connection = new Artemis\Connection(PHP_OS_FAMILY === 'Windows' ? 15000 : 5000,
        new Artemis\ConnectionOptions(['allowInsecureAuth' => true]));
    $connection->open(getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_PORT') ?: 5672),
        getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis');
    return $connection;
}
function address(): string
{
    return 'php-artemis-' . bin2hex(random_bytes(12));
}
function check($condition): void
{
    if (!$condition) throw new RuntimeException('Проверка не выполнена');
}
