set -eu
work=$(mktemp -d /tmp/artemis-d9.XXXXXX)
cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag "$work/"
cp -a /project/src "$work/"
cd "$work"
phpize > build.log 2>&1
./configure --with-artemis >> build.log 2>&1
make -j2 >> build.log 2>&1 || { cat build.log; exit 1; }
php -n -d "extension=$work/modules/artemis.so" /project/scripts/test-metadata.php /project "$work/modules/artemis.so"
php -n -d "extension=$work/modules/artemis.so" /project/tests/integration/brokers.php
