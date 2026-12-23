#!/bin/bash
# Build the variants of the enclave's nginx that take its software cost apart (cos-vmimg recipe
# enclave-split), into the directory given. Each differs from the next in one thing:
#
#   v-small   8445  nginx and OpenSSL with ordinary compiler flags, glibc's copy routines, direct calls
#   v-large   8446  + the component's compiler flags (large code model, frame pointers)
#   v-musl    8447  + musl's memcpy, memmove and memset
#   v-layer   8448  + enc_sys.c: the copies through the shared buffer and the checks
#   hostnginx 8444  + the request record, the guest's loop, the register clearing and stack switch
#   v-hfast   8449  hostnginx with glibc's copy routines: what replacing them would give
set -euo pipefail
O=$(realpath "${1:?output directory}"); cd "$(dirname "$0")"
D=$PWD; N=$D/..; TOP=$(git rev-parse --show-toplevel); C=$TOP/src/components
export MUSLDIR=${MUSLDIR:-$C/lib/libc/musl-1.2.0}
R=$D/run/v; mkdir -p "$R"
A=$MUSLDIR/lib/libc.a; [ -f "$A" ] || A=$MUSLDIR/obj/lib/libc.a
F="-O2 -m64 -mcmodel=large -fno-pic -fno-pie -fno-stack-protector -D_GNU_SOURCE -DENC_HOST -nostdinc
   -isystem $MUSLDIR/include -isystem $(gcc -print-file-name=include) -I$N -I$C/interface/enclave -w"

[ -f "$N/build/nginx_enclave.o" ] || "$N/mk-nginx.sh" # the component's flags

# nginx and OpenSSL again, same versions and options, ordinary flags
SMALL=$N/build/small; mkdir -p "$SMALL/dl"; cp -n "$N"/build/dl/*.tar.gz "$SMALL/dl/"
[ -f "$SMALL/nginx_enclave.o" ] || BUILDDIR=$(realpath "$SMALL") CG="-m64 -O2 -fno-pic -fno-pie -fno-stack-protector" "$N/mk-nginx.sh"

# glibc's AVX copy routines under the plain names, with the thresholds glibc sets for 32-byte vectors
G=$(gcc -print-file-name=libc.a)
(cd "$R" && ar x "$G" memmove-avx-unaligned-erms.o memset-avx2-unaligned-erms.o)
objcopy --redefine-sym __memmove_avx_unaligned_erms=memmove "$R/memmove-avx-unaligned-erms.o"
objcopy --redefine-sym __memset_avx2_unaligned_erms=memset "$R/memset-avx2-unaligned-erms.o"
cat > "$R/fast.S" <<'E'
	.globl memcpy
memcpy:	jmp memmove
	.data
	.globl __x86_shared_non_temporal_threshold, __x86_rep_movsb_threshold, __x86_rep_movsb_stop_threshold, __x86_rep_stosb_threshold
__x86_shared_non_temporal_threshold: .quad 0x180000
__x86_rep_movsb_threshold:           .quad 8192
__x86_rep_movsb_stop_threshold:      .quad 0x180000
__x86_rep_stosb_threshold:           .quad 2048
	.globl __x86_string_control
__x86_string_control: .quad 0
	.section .note.GNU-stack,"",@progbits
E
gcc -c -o "$R/fast.o" "$R/fast.S"
FAST="$R/memmove-avx-unaligned-erms.o $R/memset-avx2-unaligned-erms.o $R/fast.o"

"$N/mk-files.sh"
for f in enc_sys enc_libc enclave enc_files; do gcc $F -c -o "$R/$f.o" "$N/$f.c"; done
link() { # <name> <nginx object> <own objects and copy routines>
	local out=$1 ngx=$2; shift 2
	ld -static -s -o "$O/$out" "$@" "$R"/{enc_sys,enc_libc,enc_files}.o "$ngx" --start-group "$A" "$(gcc -print-libgcc-file-name)" --end-group
}
v() { gcc $F -D"$1" -DHOST_PORT="$2" -c -o "$R/$2.o" variant.c; }
v V_DIRECT 8445; v V_DIRECT 8446; v V_DIRECT 8447; v V_LAYER 8448
for p in 8444 8449; do gcc $F -DHOST_PORT=$p -c -o "$R/$p.o" hostrun.c; done
link v-small   "$SMALL/nginx_enclave.o"   "$R/8445.o" $FAST
link v-large   "$N/build/nginx_enclave.o" "$R/8446.o" $FAST
link v-musl    "$N/build/nginx_enclave.o" "$R/8447.o"
link v-layer   "$N/build/nginx_enclave.o" "$R/8448.o"
link hostnginx "$N/build/nginx_enclave.o" "$R/8444.o" "$R/enclave.o"
link v-hfast   "$N/build/nginx_enclave.o" "$R/8449.o" "$R/enclave.o" $FAST
ls -l "$O"
