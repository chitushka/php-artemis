set -eu
source_dir=${SOURCE_DIR:-/src}
work=$(mktemp -d /tmp/artemis-fuzz.XXXXXX)
cc -std=c99 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$source_dir/src" "$source_dir/tests/fuzz/wire_fuzz.c" "$source_dir/src/artemis_wire.c" "$source_dir/src/artemis_wire_scan.c" \
    -o "$work/wire-fuzz" $(pkg-config --cflags --libs libqpid-proton-core)
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 "$work/wire-fuzz"
