set -eu
lock=${ARTEMIS_BROKER_LOCK:-/acceptance/broker.lock}
attempt=0
until mkdir "$lock" 2>/dev/null; do
    attempt=$((attempt + 1))
    test "$attempt" -lt 300 || exit 1
    sleep 1
done
trap 'rmdir "$lock"' EXIT
"$@"
