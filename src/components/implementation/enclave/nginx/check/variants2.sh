#!/bin/bash
# The second ladder (cos-vmimg recipe enclave-split2): the rebuilt enclave's overhead, one part at a
# time. Builds into the directory given. variants.sh is the first ladder, for the old build.
#
#   g-opts     8445  the ordinary glibc nginx, OpenSSL configured with the enclave's options
#   g-optso2   8446  + OpenSSL at -O2, as in the enclave
#   w-musl     8447  + musl, the enclave's build/fast object; system calls made directly
#   w-check    8448  + enc_sys.c, without copying nginx's bytes (ENC_NOCOPY)
#   w-copy     8449  + those copies
#   w-helper   8450  + the request record and the helper's half
#   hostnginx  8444  + the register clearing and the stack switch: the enclave's exact code
#   w-time     8451  hostnginx, printing the cycles spent inside (HTIME)
set -euo pipefail
O=$(realpath "${1:?output directory}"); cd "$(dirname "$0")"
D=$PWD; N=$D/..; TOP=$(git rev-parse --show-toplevel); C=$TOP/src/components
export MUSLDIR=${MUSLDIR:-$C/lib/libc/musl-1.2.0}
R=$D/run/w; mkdir -p "$R"
A=$MUSLDIR/lib/libc.a; [ -f "$A" ] || A=$MUSLDIR/obj/lib/libc.a
F="-O2 -m64 -mcmodel=large -fno-pic -fno-pie -fno-stack-protector -D_GNU_SOURCE -DENC_HOST -nostdinc
   -isystem $MUSLDIR/include -isystem $(gcc -print-file-name=include) -I$N -I$C/interface/enclave -w"
NGX=$N/build/fast/nginx_enclave.o
OPT="no-pic no-threads no-async no-engine no-dynamic-engine no-afalgeng no-dgram no-ui-console
     no-autoload-config no-comp no-legacy no-secure-memory --with-rand-seed=rdcpu"
[ -f "$N/build/glibc-opts/nginx" ]   || ./mk-glibc.sh opts $OPT
[ -f "$N/build/glibc-optso2/nginx" ] || ./mk-glibc.sh optso2 $OPT CFLAGS=-O2
cp "$N/build/glibc-opts/nginx" "$O/g-opts"; cp "$N/build/glibc-optso2/nginx" "$O/g-optso2"

"$N/mk-files.sh"
for f in enc_sys enc_libc enclave enc_files; do gcc $F -c -o "$R/$f.o" "$N/$f.c"; done
gcc $F -DENC_NOCOPY -c -o "$R/enc_sys_nocopy.o" "$N/enc_sys.c"
link() { # <name> <the objects that differ>
	local out=$1; shift
	ld -static -s -o "$O/$out" "$@" "$R"/{enc_libc,enc_files}.o "$NGX" --start-group "$A" "$(gcc -print-libgcc-file-name)" --end-group
}
v() { gcc $F -D"$1" -DHOST_PORT="$2" -c -o "$R/$2.o" variant.c; }
v V_DIRECT 8447; v V_LAYER 8448; v V_LAYER 8449; v V_HELPER 8450
gcc $F -DHOST_PORT=8444 -c -o "$R/8444.o" hostrun.c
gcc $F -DHOST_PORT=8451 -DHOST_TIMING -c -o "$R/8451.o" hostrun.c
link w-musl    "$R/8447.o" "$R/enc_sys.o"
link w-check   "$R/8448.o" "$R/enc_sys_nocopy.o"
link w-copy    "$R/8449.o" "$R/enc_sys.o"
link w-helper  "$R/8450.o" "$R/enc_sys.o"
link hostnginx "$R/8444.o" "$R/enc_sys.o" "$R/enclave.o"
link w-time    "$R/8451.o" "$R/enc_sys.o" "$R/enclave.o"
ls -l "$O"
