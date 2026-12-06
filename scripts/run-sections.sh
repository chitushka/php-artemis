set -eu
work=$(mktemp -d /tmp/artemis-sections.XXXXXX)
mkdir -p "$work/src" /results
cp /project/artemis.c /project/php_artemis.h /project/config.m4 /project/Makefile.frag "$work/"
cp -a /project/src/. "$work/src/"
cd "$work"
phpize > /results/build.log 2>&1
./configure --with-artemis >> /results/build.log 2>&1
make -j2 >> /results/build.log 2>&1
cc -std=c99 -Wall -Wextra -Werror /project/tests/integration/sections-client.c -o "$work/client" $(pkg-config --cflags --libs libqpid-proton-core libqpid-proton-proactor)
export ARTEMIS_SECTIONS_CLIENT="$work/client"
php -n -d "extension=$work/modules/artemis.so" /project/scripts/test-metadata.php /project "$work/modules/artemis.so" > /results/metadata.txt
php -n -d "extension=$work/modules/artemis.so" /project/tests/integration/sections.php > /results/sections.log 2>&1
cat /results/sections.log
