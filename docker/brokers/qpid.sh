set -eu
# Memory virtual host восстанавливается из исходной конфигурации при каждом запуске стенда.
cp /qpid-broker-j/work-override/config.json /qpid-broker-j/work/config.json
exec /qpid-broker-j/entrypoint.sh
