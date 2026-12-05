set -eu
if [ ! -f ./etc/broker.xml ]; then
    /opt/activemq-artemis/bin/artemis create --user artemis --password artemis --silent --require-login --no-autotune --no-web .
    sed -i 's@</acceptors>@<acceptor name="amqp-tls">tcp://0.0.0.0:5671?sslEnabled=true;keyStorePath=/var/lib/artemis-instance/etc/server.p12;keyStorePassword=artemis-test;keyStoreType=PKCS12;protocols=AMQP</acceptor></acceptors>@' ./etc/broker.xml
fi
cp /fixtures/artemis.p12 ./etc/server.p12
exec ./bin/artemis run
