set -eu
sed -i s/127.0.0.1/0.0.0.0/g /opt/apache-activemq/conf/jetty.xml
printf '\nreader=test\ndenied=test\n' >> /opt/apache-activemq/conf/users.properties
printf '\nusers=reader\n' >> /opt/apache-activemq/conf/groups.properties
exec /opt/apache-activemq/bin/activemq console
