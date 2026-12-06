set -eu
mkdir -p /results
SOURCE_DIR=/project sh /project/scripts/fuzz.sh > /results/fuzz.log 2>&1
sha256sum /project/artemis.c /project/php_artemis.h /project/src/*.c /project/src/*.h > /results/sources.sha256
sha256sum /project/tests/fuzz/wire_fuzz.c /project/tests/peer/sections.h > /results/fixtures.sha256
cat /results/fuzz.log
