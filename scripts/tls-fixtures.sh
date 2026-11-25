set -eu
directory=$1
mkdir -p "$directory"
cat > "$directory/request.cnf" <<EOF
[req]
distinguished_name=names
x509_extensions=ca_extensions
[names]
[ca_extensions]
basicConstraints=critical,CA:TRUE
keyUsage=critical,keyCertSign,cRLSign
subjectKeyIdentifier=hash
EOF
export OPENSSL_CONF="$directory/request.cnf"
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$directory/ca.key" -out "$directory/ca.crt" -subj /CN=Artemis-Test-CA -days 2 > /dev/null 2>&1
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$directory/other.key" -out "$directory/other.crt" -subj /CN=Other-Test-CA -days 2 > /dev/null 2>&1
openssl req -new -newkey rsa:2048 -nodes -keyout "$directory/server.key" -out "$directory/server.csr" -subj /CN=localhost > /dev/null 2>&1
printf 'subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\n' > "$directory/server.ext"
openssl x509 -req -in "$directory/server.csr" -CA "$directory/ca.crt" -CAkey "$directory/ca.key" -CAcreateserial -out "$directory/server.crt" -days 2 -extfile "$directory/server.ext" > /dev/null 2>&1
mkdir -p "$directory/certs"
: > "$directory/index.txt"
printf '01\n' > "$directory/serial"
cat > "$directory/openssl.cnf" <<EOF
[ca]
default_ca=authority
[authority]
database=$directory/index.txt
serial=$directory/serial
new_certs_dir=$directory/certs
certificate=$directory/ca.crt
private_key=$directory/ca.key
default_md=sha256
default_days=2
policy=names
unique_subject=no
[names]
commonName=supplied
[server]
subjectAltName=DNS:localhost
extendedKeyUsage=serverAuth
EOF
openssl ca -batch -config "$directory/openssl.cnf" -in "$directory/server.csr" -out "$directory/expired.crt" -startdate 20200101000000Z -enddate 20210101000000Z -extensions server -notext > /dev/null 2>&1
openssl req -new -newkey rsa:2048 -nodes -keyout "$directory/client.key" -out "$directory/client.csr" -subj /CN=Artemis-Test-Client > /dev/null 2>&1
printf 'extendedKeyUsage=clientAuth\n' > "$directory/client.ext"
openssl x509 -req -in "$directory/client.csr" -CA "$directory/ca.crt" -CAkey "$directory/ca.key" -CAcreateserial -out "$directory/client.crt" -days 2 -extfile "$directory/client.ext" > /dev/null 2>&1
