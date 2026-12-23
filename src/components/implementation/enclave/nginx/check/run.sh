#!/bin/bash
# Host checks, no boot: (1) enc_sys.c against a lying kernel; (2) the whole enclave as a Linux
# process, serving TLS. Needs build/nginx_enclave.o. Writes only under check/run/.
set -euo pipefail
cd "$(dirname "$0")"
D=$PWD; N=$D/..; TOP=$(git rev-parse --show-toplevel); C=$TOP/src/components
export MUSLDIR=${MUSLDIR:-$C/lib/libc/musl-1.2.0}
R=$D/run; mkdir -p "$R"
A=$MUSLDIR/lib/libc.a; [ -f "$A" ] || A=$MUSLDIR/obj/lib/libc.a
F="-O2 -g -m64 -mcmodel=large -fno-pic -fno-pie -fno-stack-protector -D_GNU_SOURCE -DENC_HOST -nostdinc
   -isystem $MUSLDIR/include -isystem $(gcc -print-file-name=include) -I$N -I$C/interface/enclave -w"

"$N/mk-files.sh"
for f in enc_sys enc_libc enclave enc_files; do gcc $F -c -o "$R/$f.o" "$N/$f.c"; done
gcc $F -c -o "$R/iago.o" iago.c
"$N/build/enc-cc" -o iago "$R/iago.o" "$R/enc_sys.o"
./iago | tee "$R/iago.txt" | tail -1; grep FAIL "$R/iago.txt" && exit 1

gcc $F -c -o "$R/hostrun.o" hostrun.c
ld -static -o hostrun "$R"/{hostrun,enclave,enc_sys,enc_libc,enc_files}.o "$N/build/nginx_enclave.o" --start-group "$A" "$(gcc -print-libgcc-file-name)" --end-group
echo "thread-pointer (%fs) users left in the binary:"
objdump -d hostrun | awk '/^[0-9a-f]+ <.*>:$/{f=$2} /%fs:/{print "   " f}' | sort | uniq -c


# the binary is static, so a user-namespace chroot gives it the enclave's fixed /nginx prefix
# without root; the network stays the host's loopback, port 8443
rm -rf "$R/root"; mkdir -p "$R/root/nginx/html" "$R/root/nginx/logs"; cp hostrun "$R/root/"
for s in 1 4 16 64; do head -c $((s * 1024)) /dev/urandom > "$R/root/nginx/html/${s}k.bin"; done
unshare -Ur chroot "$R/root" /hostrun > "$R/serve.txt" 2>&1 & P=$!
trap 'kill $P 2>/dev/null || true' EXIT
for i in $(seq 50); do ss -ltn | grep -q '127.0.0.1:8443 ' && break; kill -0 $P 2>/dev/null || break; sleep 0.1; done
fail=0
for s in 1 4 16 64; do
	curl -sk --max-time 5 "https://127.0.0.1:8443/${s}k.bin" | cmp - "$R/root/nginx/html/${s}k.bin" && echo "SERVE ${s} KB: identical" || fail=1
done
[ "$(curl -sk --max-time 5 -o /dev/null -w '%{http_code}' https://127.0.0.1:8443/none)" = 404 ] && echo "SERVE missing file: 404" || fail=1
curl -sk --max-time 5 https://127.0.0.1:8443/../conf/key.pem --path-as-is -o /dev/null -w 'SERVE ../conf/key.pem: %{http_code}\n'
cat "$R/serve.txt" "$R/root/nginx/logs/enclave.log" 2>/dev/null
[ $fail = 0 ] && echo "HOSTRUN: PASS" || { echo "HOSTRUN: FAIL"; exit 1; }
