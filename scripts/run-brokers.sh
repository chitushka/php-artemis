set -eu
work=$(mktemp -d /tmp/artemis-d9.XXXXXX)
cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag "$work/"
cp -a /project/src "$work/"
cd "$work"
results=${RESULTS_DIR:-$work}
mkdir -p "$results"
phpize > "$results/build.log" 2>&1
./configure --with-artemis >> "$results/build.log" 2>&1
make -j2 >> "$results/build.log" 2>&1 || { cat "$results/build.log"; exit 1; }
php -n -d "extension=$work/modules/artemis.so" /project/scripts/test-metadata.php /project "$work/modules/artemis.so" > "$results/metadata.txt"
php -n -d "extension=$work/modules/artemis.so" /project/tests/integration/brokers.php > "$results/brokers.log" 2>&1 || { cat "$results/brokers.log"; exit 1; }
cat "$results/metadata.txt" "$results/brokers.log"
