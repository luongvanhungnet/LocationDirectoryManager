#!/usr/bin/env bash
set -euo pipefail
mkdir -p certs
openssl req -x509 -newkey rsa:3072 -nodes -days 365 -keyout certs/server.key -out certs/server.crt -subj '/CN=localhost' -addext 'subjectAltName=DNS:localhost,IP:127.0.0.1' -addext 'basicConstraints=critical,CA:TRUE'
# Docker runs as uid 10001. Keep the development key readable only by its owner.
chmod 600 certs/server.key
echo 'For Docker: sudo chown 10001:10001 certs/server.key (or use a production secret mount).'
