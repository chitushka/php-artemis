set -eu
phase=$1
if [ ! -f /work/modules/artemis.so ]; then
    mkdir -p /work/src
    cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag /work/
    cp -a /project/src/. /work/src/
    cd /work
    phpize > "/results/$phase-build.log" 2>&1
    ./configure --with-artemis >> "/results/$phase-build.log" 2>&1
    make -j2 >> "/results/$phase-build.log" 2>&1 || { tail -n 40 "/results/$phase-build.log"; exit 1; }
fi
php_bin=/opt/php/bin/php
if [ "$phase" = https ]; then
    php_bin=/usr/local/bin/php
    sh /project/scripts/tls-fixtures.sh /tmp/d11-management-tls
    export ARTEMIS_TLS_FIXTURES=/tmp/d11-management-tls
fi
"$php_bin" -n -d extension=/work/modules/artemis.so /project/scripts/test-metadata.php /work /work/modules/artemis.so > "/results/$phase-metadata.txt"
case "$phase" in
    management) program=/project/tests/integration/management.php ;;
    https) program=/project/tests/integration/management-tls.php ;;
    disabled) program=/project/tests/integration/management-disabled.php ;;
    *) exit 2 ;;
esac
"$php_bin" -n -d extension=/work/modules/artemis.so "$program" > "/results/$phase.log" 2>&1 || { cat "/results/$phase.log"; exit 1; }
cat "/results/$phase.log"
