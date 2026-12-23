#!/bin/bash
# Build nginx 1.26.3 and OpenSSL 3.0.17 (the guest image's versions and hashes) against the tree's
# musl, and link them into one relocatable object, build/nginx_enclave.o, for the component.
#
#   MUSLDIR   lib/libc/musl-1.2.0 of this tree, already built
#   BUILDDIR, CG   another build directory and other compiler flags (Makefile, check/variants.sh)
#   COPY=glibc     put glibc's AVX memcpy, memmove and memset into the object, ahead of musl's
#   DLDIR     where the two tarballs are (default: third_party/ of the tree, then build/dl)
#
# nginx's configure compiles, links and *runs* small programs. The component's musl has no
# system-call instruction, so those programs are linked with hostsys.o, which supplies one. The
# results describe musl's API, which is what the component has; nothing of hostsys.o is kept.
# nginx itself is not patched: main is renamed in its object file.
set -euo pipefail
cd "$(dirname "$0")"
: "${MUSLDIR:?}"
TOP=$(git rev-parse --show-toplevel)
DLDIR=${DLDIR:-$TOP/third_party}
B=${BUILDDIR:-$PWD/build}; mkdir -p "$B/dl"
NGX=nginx-1.26.3; OSSL=openssl-3.0.17
OSSL_SHA=dfdd77e4ea1b57ff3a6dbde6b0bdc3f31db5ac99e7fdd4eaf9e1fbb6ec2db8ce
NGX_SHA=69ee2b237744036e61d24b836668aad3040dda461fe6f570f1787eab570c75aa
J=$(( $(nproc) > 16 ? 16 : $(nproc) ))

get() { # <file> <url>
	[ -f "$B/dl/$1" ] && return
	if [ -f "$DLDIR/$1" ]; then cp "$DLDIR/$1" "$B/dl/$1"; else curl -fsSL -o "$B/dl/$1" "$2"; fi
}
get $OSSL.tar.gz https://github.com/openssl/openssl/releases/download/$OSSL/$OSSL.tar.gz
get $NGX.tar.gz https://nginx.org/download/$NGX.tar.gz
echo "$OSSL_SHA  $B/dl/$OSSL.tar.gz" | sha256sum -c - > /dev/null
echo "$NGX_SHA  $B/dl/$NGX.tar.gz" | sha256sum -c - > /dev/null

GCCINC=$(gcc -print-file-name=include)
CG=${CG:-"-m64 -mcmodel=large -O2 -fno-pic -fno-pie -fno-stack-protector -fno-omit-frame-pointer -fno-merge-constants"}
INC="-nostdinc -isystem $MUSLDIR/include -isystem $GCCINC"

# --- OpenSSL: as lib/openssl/configure-cos.sh, plus files, sockets and libssl
if [ ! -f "$B/$OSSL/libssl.a" ]; then
	rm -rf "${B:?}/$OSSL"; tar -xzf "$B/dl/$OSSL.tar.gz" -C "$B"
	( cd "$B/$OSSL"
	  ./Configure linux-x86_64 no-shared no-dso no-module no-pic no-threads no-async no-engine \
		no-dynamic-engine no-afalgeng no-dgram no-ui-console no-autoload-config no-comp no-tests \
		no-legacy no-secure-memory --with-rand-seed=rdcpu --openssldir=/nginx/conf \
		CC=gcc CFLAGS="$CG $INC" LDFLAGS= LDLIBS=
	  make -s build_generated
	  make -s -j"$J" libcrypto.a libssl.a ) > "$B/openssl.log" 2>&1 || { tail -20 "$B/openssl.log"; exit 1; }
fi

# --- a compiler whose programs link against the component's musl and run on this host
cat > "$B/hostsys.c" <<'EOC'
long __attribute__((regparm(1)))
__cos_syscall(int nr, long a, long b, long c, long d, long e, long f, long g)
{
	register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
	long ret;
	__asm__ __volatile__("syscall" : "=a"(ret) : "a"((long)nr), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
			     : "rcx", "r11", "memory");
	return ret;
}
EOC
gcc $CG -c -o "$B/hostsys.o" "$B/hostsys.c"
cat > "$B/enc-cc" <<EOC
#!/bin/bash
# compile: the component's flags; link: static, the component's musl, host system calls
for x in "\$@"; do case \$x in -c|-E|-M|-MM) exec gcc $CG $INC "\$@" ;; esac; done
L=$MUSLDIR/lib; [ -f \$L/crt1.o ] || L=$MUSLDIR/obj/lib; [ -f \$L/crt1.o ] || L=$MUSLDIR/obj/crt
A=$MUSLDIR/lib/libc.a; [ -f \$A ] || A=$MUSLDIR/obj/lib/libc.a
exec gcc $CG $INC -static -no-pie -nostdlib \$L/crt1.o "\$@" $B/hostsys.o -Wl,--start-group \$A -lgcc -Wl,--end-group
EOC
chmod +x "$B/enc-cc"

# --- nginx, the guest build's modules
if [ ! -f "$B/$NGX/objs/nginx.built" ]; then
	rm -rf "${B:?}/$NGX"; tar -xzf "$B/dl/$NGX.tar.gz" -C "$B"
	( cd "$B/$NGX"
	  ./configure --with-cc="$B/enc-cc" --prefix=/nginx --with-http_ssl_module \
		--without-http_rewrite_module --without-http_gzip_module \
		--with-cc-opt="-I$B/$OSSL/include" --with-ld-opt="-L$B/$OSSL" ) > "$B/nginx-configure.log" 2>&1 \
		|| { tail -20 "$B/nginx-configure.log"; exit 1; }
	( cd "$B/$NGX" && make -s -j"$J" && touch objs/nginx.built ) > "$B/nginx-build.log" 2>&1 \
		|| { grep -m8 -E "error|undefined" "$B/nginx-build.log"; exit 1; }
fi

# --- one object: nginx whole, OpenSSL's members as needed; main becomes ngx_main
cp "$B/$NGX/objs/src/core/nginx.o" "$B/nginx_main.o"
objcopy --redefine-sym main=ngx_main "$B/nginx_main.o"
OBJS=$(find "$B/$NGX/objs" -name '*.o' ! -path '*/src/core/nginx.o' | sort)
ld -r -o "$B/nginx_enclave.o" "$B/nginx_main.o" $OBJS --start-group "$B/$OSSL/libssl.a" "$B/$OSSL/libcrypto.a" --end-group
objcopy --redefine-sym strftime=enc_strftime "$B/nginx_enclave.o" # see enc_libc.c

# musl functions that read the thread pointer (%fs) and that nginx or OpenSSL calls directly. A
# component has no musl thread block. The five listed are on paths one nginx process never takes
# (dying, dlopen, fork) or are replaced in enc_libc.c (strerror); a new one stops the build.
A=$MUSLDIR/lib/libc.a; [ -f "$A" ] || A=$MUSLDIR/obj/lib/libc.a
FS=$(comm -12 <(nm -u "$B/nginx_enclave.o" | awk '{print $2}' | sort -u) \
	<(objdump -dr "$A" | awk '/^[0-9a-f]+ <.*>:$/{gsub(/[<>:]/,"",$2); f=$2} /%fs:0x0/{print f}' | sort -u) \
	| grep -vxE 'abort|raise|dlerror|fork|strerror' || true)
[ -z "$FS" ] || { echo "thread-pointer users to replace in enc_libc.c:" $FS; rm -f "$B/nginx_enclave.o"; exit 1; }

# glibc's AVX copy routines under the plain names, with the thresholds glibc sets for 32-byte
# vectors. They use no thread pointer and no processor detection of their own.
if [ "${COPY:-}" = glibc ]; then
	mkdir -p "$B/copy"
	( cd "$B/copy"
	  ar x "$(gcc -print-file-name=libc.a)" memmove-avx-unaligned-erms.o memset-avx2-unaligned-erms.o
	  objcopy --redefine-sym __memmove_avx_unaligned_erms=memmove --rename-section .text.avx=.text.copy memmove-avx-unaligned-erms.o
	  objcopy --redefine-sym __memset_avx2_unaligned_erms=memset --rename-section .text.avx=.text.copy memset-avx2-unaligned-erms.o
	  cat > fast.S <<'E'
	.globl memcpy
memcpy:	jmp memmove
	.data
	.globl __x86_shared_non_temporal_threshold, __x86_rep_movsb_threshold, __x86_rep_movsb_stop_threshold
	.globl __x86_rep_stosb_threshold, __x86_string_control
	.balign 8
__x86_shared_non_temporal_threshold: .quad 0x180000
__x86_rep_movsb_threshold:           .quad 8192
__x86_rep_movsb_stop_threshold:      .quad 0x180000
__x86_rep_stosb_threshold:           .quad 2048
__x86_string_control:                .quad 0
	.section .note.GNU-stack,"",@progbits
E
	  gcc -c -o fast.o fast.S )
	mv "$B/nginx_enclave.o" "$B/nginx_musl.o"
	ld -r -o "$B/nginx_enclave.o" "$B/nginx_musl.o" "$B"/copy/{memmove-avx-unaligned-erms,memset-avx2-unaligned-erms,fast}.o
fi
size "$B/nginx_enclave.o" | tail -1
