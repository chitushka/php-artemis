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
$testRoot=dirname(__DIR__).'/tests';$testFiles=[];
$iterator=new RecursiveIteratorIterator(new RecursiveDirectoryIterator($testRoot,FilesystemIterator::SKIP_DOTS));
foreach($iterator as $file)if($file->isFile() && in_array(strtolower($file->getExtension()),['phpt','inc','php','c','h'],true))$testFiles[]=str_replace('\\','/',$file->getPathname());
sort($testFiles);$tests=hash_init('sha256');$prefix=str_replace('\\','/',$testRoot).'/';
foreach($testFiles as $file){hash_update($tests,substr($file,strlen($prefix))."\0");hash_update_file($tests,$file);hash_update($tests,"\0");}
printf("TEST_SHA256=%s\nSTUB_SHA256=%s\n",hash_final($tests),hash_file('sha256',dirname(__DIR__).'/artemis.stub.php'));
if (($debug = getenv('EXPECTED_PHP_DEBUG')) !== false && $debug !== '' && (int) $debug !== (int) PHP_DEBUG) exit(2);
if (($zts = getenv('EXPECTED_PHP_ZTS')) !== false && $zts !== '' && (int) $zts !== (int) PHP_ZTS) exit(2);
