set -eu
sed '/<import resource="jetty.xml"\/>/d' /opt/apache-activemq/conf/activemq.xml > /tmp/activemq-no-management.xml
exec /opt/apache-activemq/bin/activemq console xbean:file:/tmp/activemq-no-management.xml
