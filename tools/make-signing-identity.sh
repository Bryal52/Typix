#!/bin/sh
# Makes a local code signing identity "Typix Local Signing" in the login keychain, once.
# build.sh then signs Typix with it, and macOS keeps the Accessibility permission across updates
# while no other app can claim it. macOS asks for the password to trust the certificate.
set -e
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
cat > "$WORK/cert.cnf" <<'CNF'
[req]
distinguished_name = dn
x509_extensions = ext
prompt = no
[dn]
CN = Typix Local Signing
[ext]
basicConstraints = critical,CA:false
keyUsage = critical,digitalSignature
extendedKeyUsage = critical,codeSigning
CNF
openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -config "$WORK/cert.cnf" \
    -keyout "$WORK/key.pem" -out "$WORK/cert.pem" 2>/dev/null
openssl pkcs12 -export -inkey "$WORK/key.pem" -in "$WORK/cert.pem" -out "$WORK/id.p12" -passout pass:typix -legacy 2>/dev/null \
    || openssl pkcs12 -export -inkey "$WORK/key.pem" -in "$WORK/cert.pem" -out "$WORK/id.p12" -passout pass:typix
security import "$WORK/id.p12" -k ~/Library/Keychains/login.keychain-db -P typix -T /usr/bin/codesign
security add-trusted-cert -p codeSign -k ~/Library/Keychains/login.keychain-db "$WORK/cert.pem"
security find-identity -v -p codesigning | grep "Typix Local Signing"
