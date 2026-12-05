set -eu
work=$(mktemp -d /tmp/artemis-workspace.XXXXXX)
mkdir -p "$work/src" /results
cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag /project/artemis.stub.php "$work/"
cp -a /project/src/. "$work/src/"
cp -a /project/scripts /project/tests "$work/"
cd "$work"
phpize > /results/build.log 2>&1
./configure --with-artemis >> /results/build.log 2>&1
make -j2 >> /results/build.log 2>&1 || { tail -n 60 /results/build.log; exit 1; }
SOURCE_DIR="$work" ARTEMIS_EXTENSION="$work/modules/artemis.so" PHP_TEST_RUNNER="$work/run-tests.php" RESULTS_DIR=/results sh "$work/scripts/run-tests.sh"
