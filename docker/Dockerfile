ARG PHP_VERSION=8.3
ARG PHP_IMAGE=php:${PHP_VERSION}-cli
FROM ${PHP_IMAGE} AS php_source
FROM ${PHP_IMAGE} AS base
RUN apt-get update && apt-get install -y --no-install-recommends libqpid-proton11-dev pkg-config valgrind cmake libssl-dev libsasl2-dev \
    && rm -rf /var/lib/apt/lists/*
RUN if ! pkg-config --atleast-version=0.37 libqpid-proton-core; then \
      curl -fsSL https://archive.apache.org/dist/qpid/proton/0.40.0/qpid-proton-0.40.0.tar.gz -o /tmp/proton.tar.gz \
      && curl -fsSL https://archive.apache.org/dist/qpid/proton/0.40.0/qpid-proton-0.40.0.tar.gz.sha512 -o /tmp/proton.sha512 \
      && printf '%s  /tmp/proton.tar.gz\n' "$(awk '{print $1}' /tmp/proton.sha512)" | sha512sum -c - \
      && mkdir /tmp/proton && tar -xzf /tmp/proton.tar.gz --strip-components=1 -C /tmp/proton \
      && cmake -S /tmp/proton -B /tmp/proton-build -DBUILD_CPP=OFF -DBUILD_PYTHON=OFF -DBUILD_TESTING=OFF \
      && cmake --build /tmp/proton-build -j2 > /tmp/proton-build.log 2>&1 \
      && cmake --install /tmp/proton-build && ldconfig; fi
WORKDIR /build
COPY . /src
RUN cp -a /src/. /build/ && phpize && ./configure --with-artemis \
    && make -j2 && cp modules/artemis.so /usr/local/lib/php/extensions/ \
    && echo 'extension=/usr/local/lib/php/extensions/artemis.so' > /usr/local/etc/php/conf.d/artemis.ini
ENV NO_INTERACTION=1 REPORT_EXIT_STATUS=1
CMD ["sh", "-c", "php run-tests.php -q --show-diff tests"]

FROM php:8.3-cli@sha256:628102249d93494233b54490b785f12db9cd60f4dc89416dfca15973f2125f10 AS debug_toolchain
RUN apt-get update && apt-get install -y --no-install-recommends libqpid-proton11-dev pkg-config valgrind cmake libssl-dev libsasl2-dev \
    && rm -rf /var/lib/apt/lists/*
FROM debug_toolchain AS debug_php
COPY --from=php_source /usr/src/php.tar.xz /usr/src/php.tar.xz
RUN --mount=type=tmpfs,target=/work mkdir /work/php \
    && tar -xJf /usr/src/php.tar.xz --strip-components=1 -C /work/php && cd /work/php \
    && ./configure --prefix=/opt/php-debug --enable-debug --disable-all --enable-cli \
    && make -j2 > /tmp/php-debug-build.log 2>&1 && make install > /dev/null
FROM debug_php AS debug
COPY . /src
WORKDIR /build-debug
RUN cp -a /src/. /build-debug/ && /opt/php-debug/bin/phpize \
    && ./configure --with-php-config=/opt/php-debug/bin/php-config --with-artemis \
    && make -j2
WORKDIR /build-debug
CMD ["sh", "-c", "TEST_PHP_EXECUTABLE=/opt/php-debug/bin/php /opt/php-debug/bin/php run-tests.php -n -d extension=/build-debug/modules/artemis.so -q --show-diff tests"]
