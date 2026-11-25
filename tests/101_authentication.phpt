--TEST--
Неверные учётные данные и анонимный вход отклоняются
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ с обязательной аутентификацией'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
foreach ([['invalid-user', 'invalid-password'], ['', '']] as $credentials) {
    $c = new Artemis\Connection(3000, new Artemis\ConnectionOptions(['allowInsecureAuth' => true]));
    try {
        $c->open(getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_PORT') ?: 5672), ...$credentials);
        throw new RuntimeException('Неверные учётные данные приняты');
    } catch (Artemis\Exception $e) { check(!$c->isOpen()); }
}
echo "OK\n";
?>
--EXPECT--
OK
