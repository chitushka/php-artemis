set -eu
source_dir=${SOURCE_DIR:-/project}
php_bin=${PHP_BIN:-/opt/php-debug/bin/php}
baseline=${BASELINE_EXTENSION:?Set BASELINE_EXTENSION to the 0.1.0 module}
current=${ARTEMIS_EXTENSION:?Set ARTEMIS_EXTENSION to the 0.2.0 module}
repeats=${BENCH_REPEATS:-3}
export BENCH_COUNT=${BENCH_COUNT:-500}
trap 'tc qdisc del dev eth0 root 2>/dev/null || true' EXIT HUP INT TERM
iteration=1
while [ "$iteration" -le "$repeats" ]; do
    for delay in 0 5; do
        if [ "$delay" = 0 ]; then tc qdisc del dev eth0 root 2>/dev/null || true
        else tc qdisc replace dev eth0 root netem delay "${delay}ms"; fi
        for mode in baseline current batch; do
            module=$current
            label=0.2.0
            batch=0
            if [ "$mode" = baseline ]; then module=$baseline; label=0.1.0; fi
            if [ "$mode" = batch ]; then batch=1; fi
            BENCH_ITERATION=$iteration BENCH_EXTENSION=$module BENCH_DELAY_MS=$delay BENCH_LABEL=$label BENCH_BATCH=$batch \
                "$php_bin" -n -d "extension=$module" "$source_dir/benchmarks/roundtrip.php"
        done
    done
    iteration=$((iteration + 1))
done
