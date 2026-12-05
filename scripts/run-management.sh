set -eu
work=$(mktemp -d /tmp/artemis-management.XXXXXX)
cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag "$work/"
cp -a /project/src "$work/"
cd "$work"
phpize > build.log 2>&1
./configure --with-artemis >> build.log 2>&1
make -j2 >> build.log 2>&1 || { tail -n 40 build.log; exit 1; }
php -n -d "extension=$work/modules/artemis.so" /project/scripts/test-metadata.php /project "$work/modules/artemis.so"
if [ "${ARTEMIS_MANAGEMENT_DISABLED:-0}" = 1 ]; then
    php -n -d "extension=$work/modules/artemis.so" /project/tests/integration/management-disabled.php
else
    php -n -d "extension=$work/modules/artemis.so" /project/tests/integration/management.php
fi
