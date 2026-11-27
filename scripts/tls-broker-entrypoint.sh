set -eu
/opt/activemq-artemis/bin/artemis create --user artemis --password artemis \
    --silent --require-login --no-autotune --no-web .
cp /fixtures/server.p12 ./etc/server.p12
cp /fixtures/expired.p12 ./etc/expired.p12
keytool -importcert -noprompt -alias test-ca -file /fixtures/ca.crt \
    -keystore ./etc/trust.p12 -storetype PKCS12 -storepass artemis-test
sed -i 's@</acceptors>@<acceptor name="amqp-tls">tcp://0.0.0.0:5671?sslEnabled=true;keyStorePath=/var/lib/artemis-instance/etc/server.p12;keyStorePassword=artemis-test;keyStoreType=PKCS12;protocols=AMQP</acceptor><acceptor name="amqp-mtls">tcp://0.0.0.0:5673?sslEnabled=true;keyStorePath=/var/lib/artemis-instance/etc/server.p12;keyStorePassword=artemis-test;keyStoreType=PKCS12;trustStorePath=/var/lib/artemis-instance/etc/trust.p12;trustStorePassword=artemis-test;trustStoreType=PKCS12;needClientAuth=true;protocols=AMQP</acceptor><acceptor name="amqp-expired">tcp://0.0.0.0:5674?sslEnabled=true;keyStorePath=/var/lib/artemis-instance/etc/expired.p12;keyStorePassword=artemis-test;keyStoreType=PKCS12;protocols=AMQP</acceptor></acceptors>@' ./etc/broker.xml
exec ./bin/artemis run
