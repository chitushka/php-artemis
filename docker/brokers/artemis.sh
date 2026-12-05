set -eu
/opt/activemq-artemis/bin/artemis create --user artemis --password artemis --silent --require-login --no-autotune --no-web .
cp /fixtures/artemis.p12 ./etc/server.p12
sed -i 's@</acceptors>@<acceptor name="amqp-tls">tcp://0.0.0.0:5671?sslEnabled=true;keyStorePath=/var/lib/artemis-instance/etc/server.p12;keyStorePassword=artemis-test;keyStoreType=PKCS12;protocols=AMQP</acceptor></acceptors>@' ./etc/broker.xml
exec ./bin/artemis run
