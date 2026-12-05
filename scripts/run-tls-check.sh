set -eu
php_bin=${PHP_BIN:-/opt/php/bin/php}
extension=${ARTEMIS_EXTENSION:-/build/modules/artemis.so}
openssl_extension=
if [ "${ARTEMIS_TEST_WSS:-0}" = 1 ]; then
    work=$(mktemp -d /tmp/artemis-openssl.XXXXXX)
    tar -xJf /usr/src/php.tar.xz --strip-components=3 --wildcards -C "$work" '*/ext/openssl/*'
    cd "$work"
    if [ ! -f config.m4 ]; then cp config0.m4 config.m4; fi
    "$(dirname "$php_bin")/phpize" > build.log 2>&1
    ./configure --with-openssl --with-php-config="$(dirname "$php_bin")/php-config" >> build.log 2>&1
    if ! make -j2 >> build.log 2>&1; then tail -n 80 build.log; exit 1; fi
    openssl_extension=$work/modules/openssl.so
    echo 'PHP OpenSSL built with matching PHP headers'
    sha256sum "$openssl_extension"
fi
if [ -n "$openssl_extension" ]; then
    "$php_bin" -n -d "extension=$openssl_extension" -d "extension=$extension" /project/scripts/test-metadata.php "${SOURCE_DIR:-/src}" "$extension"
    exec "$php_bin" -n -d "extension=$openssl_extension" -d "extension=$extension" /project/tests/integration/tls-broker.php
fi
exec "$php_bin" -n -d "extension=$extension" /project/tests/integration/tls-broker.php
