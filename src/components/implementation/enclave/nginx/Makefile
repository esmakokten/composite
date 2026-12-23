# nginx as an enclave (w12): all of nginx and OpenSSL inside this component; its system calls are
# answered here or performed by a guest process, one errand per call (slot 4).
INTERFACE_EXPORTS = enclave
INTERFACE_DEPENDENCIES = memmgr
LIBRARY_DEPENDENCIES = component
COMP_FLAGS = -O2 -D_GNU_SOURCE

# conf/* as a C file, before the *.c wildcard below is read
GEN := $(shell ./mk-files.sh)

# nginx + libssl + libcrypto as one relocatable object. It lives in build/, which the component
# link's `clean` leaves alone. Two builds:
#   fast  small code model, no frame pointers, glibc's copy routines. The small model needs the
#         component below 2 GB, where the composer puts every component; the final link checks it.
#   comp  the flags every component gets, musl's copy routines: slower (check/results-split-r740.txt).
ENC_BUILD ?= fast
ifeq ($(ENC_BUILD),fast)
OBJLIBS   = build/fast/nginx_enclave.o
ENC_FLAGS = BUILDDIR=$(CURDIR)/build/fast DLDIR=$(CURDIR)/build/dl COPY=glibc \
	CG="-m64 -O2 -fno-pic -fno-pie -fno-stack-protector -fno-merge-constants"
else
OBJLIBS   = build/nginx_enclave.o
ENC_FLAGS =
endif

include Makefile.subsubdir

$(OBJLIBS): mk-nginx.sh
	$(info |     [MAKE] nginx + OpenSSL for the enclave ($(dir $@)*.log))
	@MUSLDIR=$(MUSLDIR) $(ENC_FLAGS) ./mk-nginx.sh
