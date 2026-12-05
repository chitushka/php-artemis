set -eu
work=$(mktemp -d /tmp/artemis-tls-workspace.XXXXXX)
cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag "$work/"
cp -a /project/src "$work/"
cd "$work"
phpize > build.log 2>&1
./configure --with-artemis >> build.log 2>&1
make -j2 >> build.log 2>&1 || { tail -n 60 build.log; exit 1; }
export ARTEMIS_EXTENSION="$work/modules/artemis.so" SOURCE_DIR=/project
exec sh /project/scripts/run-tls-check.sh
