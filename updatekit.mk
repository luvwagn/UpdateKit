# UpdateKit's sources, for a program that builds them itself (as a submodule):
#   UK_DIR := path/to/UpdateKit
#   include $(UK_DIR)/updatekit.mk
# then compile $(UK_SRCS) with $(UK_CFLAGS), and uk_tls.c once more with
# -I$(UK_AMISSL6_INC) -DUK_TLS_V6 (and -DUK_TLS_HAVE_V6 for all) for AmiSSL 6.
UK_DIR         ?= .
UK_SRCS        := $(UK_DIR)/src/uk_core.c $(UK_DIR)/src/uk_util.c $(UK_DIR)/src/uk_proxy.c $(UK_DIR)/src/uk_http.c $(UK_DIR)/src/uk_tls.c \
                  $(UK_DIR)/src/uk_update.c $(UK_DIR)/src/uk_unarc.c $(UK_DIR)/src/uk_install.c
UK_CFLAGS      := -I$(UK_DIR)/include -I$(UK_DIR)/src
UK_AMISSL6_INC := $(UK_DIR)/extras/amissl6/include
