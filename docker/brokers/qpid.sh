set -eu
# Memory virtual host восстанавливается из исходной конфигурации при каждом запуске стенда.
cp /qpid-broker-j/work-override/config.json /qpid-broker-j/work/config.json
if [ "${ARTEMIS_MANAGEMENT_DISABLED:-0}" = 1 ]; then
    sed -i '/"plugins":/d; /"name": "HTTP"/d' /qpid-broker-j/work/config.json
fi
if [ -f /d11-qpid.acl ]; then
    sed -i '2i "accesscontrolproviders": [{"name":"d11","type":"AclFile","path":"/d11-qpid.acl"}],' /qpid-broker-j/work/config.json
fi
exec /qpid-broker-j/entrypoint.sh
