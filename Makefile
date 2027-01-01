# UpdateKit: build/libupdatekit.a (m68k-amigaos-gcc), build/UKUpdate, and the
# host test of its plain C part.
#
#   make            the library and UKUpdate
#   make test       the host test (cc)
#
# A program using UpdateKit as a submodule can link build/libupdatekit.a,
# or add its sources to its own build (updatekit.mk: UK_SRCS, UK_CFLAGS).

CC      ?= m68k-amigaos-gcc
ifeq ($(CC),cc)
CC      := m68k-amigaos-gcc
endif
AR      = m68k-amigaos-ar
HOSTCC  ?= gcc
CPU     ?= -m68020
CFLAGS  = -O2 $(CPU) -noixemul -Wall -Iinclude -Isrc

include updatekit.mk

OBJS = $(patsubst %.c,build/%.o,$(notdir $(UK_SRCS)))
vpath %.c src

# AmiSSL 6 as well as 5: uk_tls.c compiled again against AmiSSL 6.1's SDK
# headers (extras/amissl6, Apache 2.0); UpdateKit opens 6 where installed
ifneq ($(wildcard $(UK_AMISSL6_INC)/libraries/amisslmaster.h),)
OBJS   += build/uk_tls6.o
CFLAGS += -DUK_TLS_HAVE_V6
endif

all: build/libupdatekit.a build/UKUpdate

build/%.o: %.c include/updatekit.h src/uk_priv.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

build/uk_tls6.o: src/uk_tls.c src/uk_priv.h
	@mkdir -p build
	$(CC) -I$(UK_AMISSL6_INC) $(CFLAGS) -DUK_TLS_V6 -c -o $@ $<

build/libupdatekit.a: $(OBJS)
	rm -f $@
	$(AR) rcs $@ $(OBJS)

build/UKUpdate: tools/ukupdate.c build/libupdatekit.a
	$(CC) $(CFLAGS) -o $@ tools/ukupdate.c -Lbuild -lupdatekit

build/uk_host: tests/uk_host.c src/uk_core.c src/uk_proxy.c include/updatekit.h
	@mkdir -p build
	$(HOSTCC) -O2 -Wall -Wextra -Iinclude -o $@ tests/uk_host.c src/uk_core.c src/uk_proxy.c

test: build/uk_host
	build/uk_host
	@# a program may link amiga.lib's sprintf (RawDoFmt: %d is 16 bits, no count
	@# returned): numbers as %ld/%lu with longs, and never sprintf's return
	@! grep -n 'sprintf' src/*.c | grep -E '%[-0-9.]*h?[diuxc]|= *sprintf|[+(] *sprintf' && \
	  echo "sprintf formats: safe with amiga.lib's" || (echo "sprintf formats above: use %ld with a long"; exit 1)

# the proxy code against real proxies (pip install pproxy; OpenSSL's headers)
build/proxy_live: tests/proxy_live.c src/uk_core.c src/uk_proxy.c include/updatekit.h
	@mkdir -p build
	$(HOSTCC) -O2 -Wall -Wextra -Iinclude -o $@ tests/proxy_live.c src/uk_core.c src/uk_proxy.c -lssl -lcrypto

proxy-test: build/proxy_live
	sh tests/proxy_live.sh

clean:
	rm -rf build

.PHONY: all test proxy-test clean
