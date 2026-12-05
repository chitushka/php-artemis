set -eu
if [ -f /fixtures/ready ]; then exit 0; fi
sh /project/scripts/tls-fixtures.sh /fixtures
openssl pkcs12 -export -in /fixtures/server.crt -inkey /fixtures/server.key -certfile /fixtures/ca.crt -out /fixtures/server.p12 -passout pass:changeit
openssl pkcs12 -export -in /fixtures/server.crt -inkey /fixtures/server.key -certfile /fixtures/ca.crt -out /fixtures/artemis.p12 -passout pass:artemis-test
openssl pkcs12 -export -in /fixtures/expired.crt -inkey /fixtures/server.key -certfile /fixtures/ca.crt -out /fixtures/expired.p12 -passout pass:artemis-test
openssl pkcs12 -export -in /fixtures/ca.crt -nokeys -out /fixtures/trust.p12 -passout pass:changeit
chmod -R a+rX /fixtures
touch /fixtures/ready
