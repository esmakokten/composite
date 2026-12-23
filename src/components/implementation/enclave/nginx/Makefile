# nginx as an enclave (w12): all of nginx and OpenSSL inside this component; its system calls are
# answered here or performed by a guest process, one errand per call (slot 4).
INTERFACE_EXPORTS = enclave
INTERFACE_DEPENDENCIES = memmgr
LIBRARY_DEPENDENCIES = component
COMP_FLAGS = -O2 -D_GNU_SOURCE

# conf/* as a C file, before the *.c wildcard below is read
GEN := $(shell ./mk-files.sh)

# nginx + libssl + libcrypto as one relocatable object. It lives in build/, which the component
# link's `clean` leaves alone.
OBJLIBS = build/nginx_enclave.o

include Makefile.subsubdir

build/nginx_enclave.o: mk-nginx.sh
	$(info |     [MAKE] nginx + OpenSSL for the enclave (build/*.log))
	@MUSLDIR=$(MUSLDIR) ./mk-nginx.sh
