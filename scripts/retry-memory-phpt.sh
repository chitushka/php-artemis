set -eu
# Повторяется только успешный обмен: его таймаут расширен для инструментирования Valgrind.
set -- /tmp/artemis-workspace.*/modules/artemis.so
test "$#" = 1
extension=$1
build=${extension%/modules/artemis.so}
work=$(mktemp -d /tmp/artemis-memory-retry.XXXXXX)
cp -a /project/tests "$work/tests"
cc -std=c99 -Wall -Wextra -Werror /project/tests/peer/peer.c -o "$work/peer" $(pkg-config --cflags --libs libqpid-proton-core libqpid-proton-proactor)
export ARTEMIS_PEER_PROGRAM="$work/peer" TEST_PHP_EXECUTABLE=/opt/php/bin/php
export REPORT_EXIT_STATUS=1 NO_INTERACTION=1 USE_ZEND_ALLOC=0 ZEND_DONT_UNLOAD_MODULES=1 VALGRIND=1
mkdir -p /results/retry207
php -n -d "extension=$extension" /project/scripts/test-metadata.php /project "$extension" > /results/retry207/metadata.txt
php -n "$build/run-tests.php" -n -d "extension=$extension" -q -m --show-diff "$work/tests/207_independent_proton.phpt" > /results/retry207/phpt.log 2>&1
cat /results/retry207/phpt.log
