#!/bin/bash
# The ordinary static glibc nginx, rebuilt with one part of the enclave's OpenSSL build at a time:
#   mk-glibc.sh <name> <OpenSSL Configure options...>     -> build/glibc-<name>/nginx
# Options that start with CFLAGS= replace OpenSSL's own -O3. Versions and tarballs are mk-nginx.sh's.
set -euo pipefail
cd "$(dirname "$0")/.."; name=$1; shift
B=$PWD/build/glibc-$name; rm -rf "$B"; mkdir -p "$B"
tar -xzf build/dl/openssl-3.0.17.tar.gz -C "$B"; tar -xzf build/dl/nginx-1.26.3.tar.gz -C "$B"
( cd "$B/openssl-3.0.17"; ./Configure linux-x86_64 no-shared no-dso no-module no-tests "$@"
  make -s build_generated; make -s -j12 libcrypto.a libssl.a ) > "$B/openssl.log" 2>&1
( cd "$B/nginx-1.26.3"; ./configure --prefix=/nginx --with-http_ssl_module --without-http_rewrite_module \
	--without-http_gzip_module --with-cc-opt="-O2 -I$B/openssl-3.0.17/include" --with-ld-opt="-static -L$B/openssl-3.0.17"
  make -s -j12 ) > "$B/nginx.log" 2>&1
cp "$B/nginx-1.26.3/objs/nginx" "$B/nginx"; strip "$B/nginx"; echo "$name ok"
