set -eu
if [ ! -f ./etc/broker.xml ]; then
    /opt/activemq-artemis/bin/artemis create --user artemis --password artemis --silent --require-login --no-autotune --http-host 0.0.0.0 .
    sed -i 's@</acceptors>@<acceptor name="amqp-tls">tcp://0.0.0.0:5671?sslEnabled=true;keyStorePath=/var/lib/artemis-instance/etc/server.p12;keyStorePassword=artemis-test;keyStoreType=PKCS12;protocols=AMQP</acceptor></acceptors>@' ./etc/broker.xml
fi
cp /fixtures/artemis.p12 ./etc/server.p12
if [ "${ARTEMIS_MANAGEMENT_DISABLED:-0}" = 1 ]; then
    sed -i '/<web /,/<\/web>/d' ./etc/bootstrap.xml
fi
if [ -f /d11-management.xml ]; then
    cp /d11-management.xml ./etc/management.xml
    printf '\nreader=test\ndenied=test\n' >> ./etc/artemis-users.properties
    printf '\nview=reader\ndenied=denied\n' >> ./etc/artemis-roles.properties
    sed -i "s/HAWTIO_ROLES='amq'/HAWTIO_ROLES='amq,view,denied'/" ./etc/artemis.profile
fi
export JAVA_ARGS="$JAVA_ARGS -Dhawtio.disableProxy=true -Dhawtio.realm=activemq -Dhawtio.offline=true -Dhawtio.rolePrincipalClasses=org.apache.activemq.artemis.spi.core.security.jaas.RolePrincipal -Djolokia.policyLocation=classpath:jolokia-access.xml"
exec ./bin/artemis run
