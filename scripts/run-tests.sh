set -eu
source_dir=${SOURCE_DIR:-/src}
php_bin=${PHP_BIN:-/opt/php/bin/php}
extension=${ARTEMIS_EXTENSION:-/build/modules/artemis.so}
runner=${PHP_TEST_RUNNER:-/build/run-tests.php}
work=$(mktemp -d /tmp/artemis-verify.XXXXXX)
results=${RESULTS_DIR:-$work/results}
mkdir -p "$results" "$work/tests"
cp -a "$source_dir/tests/." "$work/tests/"
cc -std=c99 -Wall -Wextra -Werror "$source_dir/tests/peer/peer.c" -o "$work/peer" $(pkg-config --cflags --libs libqpid-proton-core libqpid-proton-proactor)
sh "$source_dir/scripts/tls-fixtures.sh" "$work/tls"
export ARTEMIS_PEER_PROGRAM="$work/peer" ARTEMIS_TLS_FIXTURES="$work/tls"
export TEST_PHP_EXECUTABLE="$php_bin" REPORT_EXIT_STATUS=1 NO_INTERACTION=1
"$php_bin" -n -d "extension=$extension" "$source_dir/scripts/test-metadata.php" "$source_dir" "$extension" > "$results/metadata.txt"
ldd "$extension" > "$results/libraries.txt"
ldd "$php_bin" > "$results/php-libraries.txt"
if [ -n "${EXPECTED_SANITIZERS:-}" ]; then
    nm -D "$extension" > "$results/sanitizer-symbols.txt"
    grep -q '__ubsan_' "$results/sanitizer-symbols.txt"
    if [ "$EXPECTED_SANITIZERS" = address,undefined ]; then
        grep -q '__asan_' "$results/sanitizer-symbols.txt"
        grep -q libasan "$results/php-libraries.txt"
    fi
fi
"$php_bin" -n "$source_dir/scripts/api-signature.php" > "$work/stub.api"
"$php_bin" -n -d "extension=$extension" "$source_dir/scripts/api-signature.php" > "$work/native.api"
"$php_bin" -n "$source_dir/scripts/api-signature.php" compare "$work/stub.api" "$work/native.api" > "$results/api.txt"
"$php_bin" -n -d "extension=$extension" "$source_dir/scripts/preflight.php"
"$php_bin" -n -d "extension=$extension" "$source_dir/tests/integration/failure-timing.php" > "$results/failure-timing.log"
status=0
if [ "${VALGRIND:-0}" = 1 ]; then
    export USE_ZEND_ALLOC=0 ZEND_DONT_UNLOAD_MODULES=1
    "$php_bin" -n "$runner" -n -d "extension=$extension" -q -m --show-diff "$work/tests" > "$results/phpt.log" 2>&1 || status=$?
else
    "$php_bin" -n "$runner" -n -d "extension=$extension" -q --show-diff "$work/tests" > "$results/phpt.log" 2>&1 || status=$?
fi
find "$work/tests" -type f \( -name '*.diff' -o -name '*.out' -o -name '*.mem' -o -name '*.log' \) -exec cp '{}' "$results/" \;
cat "$results/metadata.txt"
tail -n 14 "$results/phpt.log"
"$php_bin" -n "$source_dir/scripts/check-report.php" "$results/phpt.log" "$work/tests"
exit "$status"
