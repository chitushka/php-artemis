ARG PHP_VERSION=8.3
ARG PHP_IMAGE=php:${PHP_VERSION}-cli
FROM ${PHP_IMAGE} AS php_source
FROM ${PHP_IMAGE} AS base
RUN apt-get update && apt-get install -y --no-install-recommends libqpid-proton11-dev pkg-config valgrind cmake libssl-dev libsasl2-dev \
    && rm -rf /var/lib/apt/lists/*
RUN if ! pkg-config --atleast-version=0.37 libqpid-proton-core; then \
      curl --retry 3 --retry-all-errors --connect-timeout 15 --max-time 120 -fsSL https://archive.apache.org/dist/qpid/proton/0.40.0/qpid-proton-0.40.0.tar.gz -o /tmp/proton.tar.gz \
      && curl -fsSL https://archive.apache.org/dist/qpid/proton/0.40.0/qpid-proton-0.40.0.tar.gz.sha512 -o /tmp/proton.sha512 \
      && printf '%s  /tmp/proton.tar.gz\n' "$(awk '{print $1}' /tmp/proton.sha512)" | sha512sum -c - \
      && mkdir /tmp/proton && tar -xzf /tmp/proton.tar.gz --strip-components=1 -C /tmp/proton \
      && apt-get update -qq && apt-get install -y --no-install-recommends python3 libsasl2-modules \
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

FROM debug_toolchain AS verify_php
COPY --from=php_source /usr/src/php.tar.xz /usr/src/php.tar.xz
ARG PHP_DEBUG=yes
ARG PHP_ZTS=no
ARG PHP_SANITIZERS=
RUN --mount=type=tmpfs,target=/work mkdir /work/php \
    && tar -xJf /usr/src/php.tar.xz --strip-components=1 -C /work/php && cd /work/php \
    && debug_flag= && zts_flag= \
    && if [ "$PHP_DEBUG" = yes ]; then debug_flag=--enable-debug; fi \
    && if [ "$PHP_ZTS" = yes ]; then \
         if grep -q 'PHP_MAJOR_VERSION 7' main/php_version.h; then zts_flag=--enable-maintainer-zts; else zts_flag=--enable-zts; fi; fi \
    && if [ -n "$PHP_SANITIZERS" ]; then export CFLAGS="-O1 -g -fsanitize=$PHP_SANITIZERS -fno-sanitize-recover=all" LDFLAGS="-fsanitize=$PHP_SANITIZERS"; fi \
    && ./configure --prefix=/opt/php --disable-all --enable-cli $debug_flag $zts_flag > /tmp/php-configure.log 2>&1 \
    && (make -j2 > /tmp/php-build.log 2>&1 || { tail -n 80 /tmp/php-build.log; exit 1; }) \
    && make install > /dev/null
ENV PATH=/opt/php/bin:$PATH

FROM scratch AS proton_archive
COPY docker/proton-0.40.0.sha512 /expected.sha512

FROM verify_php AS verify
ARG PROTON_VERSION=system
ARG PHP_SANITIZERS=
COPY docker/proton-0.40.0.sha512 /tmp/proton.sha512
RUN --mount=type=bind,from=proton_archive,source=/,target=/proton-source \
    if [ "$PROTON_VERSION" = 0.40.0 ]; then \
      if [ -f /proton-source/proton.tar.gz ]; then cp /proton-source/proton.tar.gz /tmp/proton.tar.gz; \
      else curl --retry 3 --retry-all-errors --connect-timeout 15 --max-time 120 -fsSL https://archive.apache.org/dist/qpid/proton/0.40.0/qpid-proton-0.40.0.tar.gz -o /tmp/proton.tar.gz; fi \
      && printf '%s  /tmp/proton.tar.gz\n' "$(cat /tmp/proton.sha512)" | sha512sum -c - \
      && mkdir /tmp/proton && tar -xzf /tmp/proton.tar.gz --strip-components=1 -C /tmp/proton \
      && apt-get update -qq && apt-get install -y --no-install-recommends python3 libsasl2-modules \
      && cmake -S /tmp/proton -B /tmp/proton-build -DBUILD_CPP=OFF -DBUILD_PYTHON=OFF -DBUILD_TESTING=OFF \
      && cmake --build /tmp/proton-build -j2 > /tmp/proton-build.log 2>&1 \
      && cmake --install /tmp/proton-build && ldconfig; \
    elif [ "$PROTON_VERSION" != system ]; then exit 2; fi
COPY . /src
WORKDIR /build
RUN cp -a /src/. /build/ \
    && (phpize > /tmp/phpize.log 2>&1 || { cat /tmp/phpize.log; exit 1; }) \
    && if [ -n "$PHP_SANITIZERS" ]; then export CFLAGS="-g -O1 -fsanitize=$PHP_SANITIZERS -fno-sanitize-recover=all" LDFLAGS="-fsanitize=$PHP_SANITIZERS"; fi \
    && (./configure --with-artemis --with-php-config=/opt/php/bin/php-config > /tmp/extension-configure.log 2>&1 || { tail -n 60 /tmp/extension-configure.log; exit 1; }) \
    && make -j2
ENV PHP_BIN=/opt/php/bin/php ARTEMIS_EXTENSION=/build/modules/artemis.so PHP_TEST_RUNNER=/build/run-tests.php
CMD ["sh", "/src/scripts/run-tests.sh"]
