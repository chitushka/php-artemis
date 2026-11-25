set -eu
work=$(mktemp -d /tmp/artemis-build.XXXXXX)
mkdir -p "$work/src"
cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag /project/artemis.stub.php "$work/"
cp -a /project/src/. "$work/src/"
cp -a /project/scripts /project/tests "$work/"
cd "$work"
/opt/php-debug/bin/phpize > /results/build.log 2>&1
./configure --with-artemis --with-php-config=/opt/php-debug/bin/php-config >> /results/build.log 2>&1
make -j2 >> /results/build.log 2>&1
SOURCE_DIR="$work" PHP_BIN=/opt/php-debug/bin/php ARTEMIS_EXTENSION="$work/modules/artemis.so" PHP_TEST_RUNNER="$work/run-tests.php" RESULTS_DIR=/results sh "$work/scripts/run-tests.sh"
