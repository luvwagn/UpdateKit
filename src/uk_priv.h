/*
 * UpdateKit - what its parts share (not for the programs using it)
 * Copyright (c) 2026 Brian King. MIT licence.
 */
#ifndef UK_PRIV_H
#define UK_PRIV_H

#include <exec/types.h>
#include "updatekit.h"

/* The log, where a program gave one (uk_http.c: its hooks', for the call) */
extern const struct UkHooks *uk_hooks;
void uk_log(const char *what, const char *msg);
void uk_copy(char *to, const char *from, LONG max);
ULONG uk_ms(void);                      /* milliseconds, from the clock (DateStamp) */

/* ---- TLS: AmiSSL, opened by the process using it (uk_tls.c) */
struct UkTls {
    struct Library *master, *ssl, *ext;
    struct Library *sock;       /* the process's bsdsocket.library */
    APTR ctx;                   /* NULL: not open */
    BOOL tried;
    BYTE certs;                 /* root certificates: 0 not loaded, 1 in, -1 none */
    UBYTE v;                    /* 6 or 5: the AmiSSL opened */
    LONG err;                   /* errno, the stack's and AmiSSL's */
    char ver[44];
    char why[128];
};
#define UK_TLS_WANT_READ  (-2)
#define UK_TLS_WANT_WRITE (-3)
BOOL uk_tls_open(struct UkTls *t, struct Library *socketbase);
void uk_tls_set_certs(const char *path);
void uk_tls_close(struct UkTls *t);
APTR uk_tls_new(struct UkTls *t, LONG sock, const char *host, BOOL verify);
int uk_tls_handshake(struct UkTls *t, APTR c);
LONG uk_tls_read(struct UkTls *t, APTR c, APTR buf, LONG n);
LONG uk_tls_write(struct UkTls *t, APTR c, const void *buf, LONG n);
LONG uk_tls_pending(struct UkTls *t, APTR c);
void uk_tls_free(struct UkTls *t, APTR c);

#endif
