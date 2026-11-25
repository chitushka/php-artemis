<?php
$directory = $argv[1];
$context = hash_init('sha256');
$files = [$directory . '/artemis.c', $directory . '/php_artemis.h'];
$files = array_merge($files, glob($directory . '/src/*.c'), glob($directory . '/src/*.h'));
sort($files);
foreach ($files as $file) hash_update_file($context, $file);
printf("PHP_VERSION=%s\nPHP_DEBUG=%d\nPHP_ZTS=%d\nARTEMIS_VERSION=%s\nPROTON_VERSION=%s\nSOURCE_SHA256=%s\nARTIFACT_SHA256=%s\n",
    PHP_VERSION, PHP_DEBUG, PHP_ZTS, ARTEMIS_VERSION, ARTEMIS_PROTON_VERSION,
    hash_final($context), hash_file('sha256', $argv[2]));
if (($debug = getenv('EXPECTED_PHP_DEBUG')) !== false && $debug !== '' && (int) $debug !== (int) PHP_DEBUG) exit(2);
if (($zts = getenv('EXPECTED_PHP_ZTS')) !== false && $zts !== '' && (int) $zts !== (int) PHP_ZTS) exit(2);
