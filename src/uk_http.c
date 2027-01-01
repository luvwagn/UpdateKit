/*
 * UpdateKit - HTTP and HTTPS: a GET, into memory or a file, redirects
 * followed. bsdsocket.library and (for https) AmiSSL are opened for the
 * call by the process making it, and closed after.
 * Copyright (c) 2026 Brian King. MIT licence.
 *
 * Sockets are non-blocking and waited on a quarter second at a time, so
 * the hooks' go_on is heard soon. HTTP/1.1 with Connection: close; a
 * chunked answer is put together as it comes. A redirect's address may
 * be long: GitHub's release downloads go to a signed address of 700 bytes
 * and more (Ambiance cut them at 400 and read nonsense).
 *
 * A proxy (uk_proxy.c) is used as curl uses one: the project's own, else
 * ENV:https_proxy, http_proxy, all_proxy (either case), not for no_proxy's
 * names nor local addresses. HTTPS goes through it by a tunnel (CONNECT,
 * or SOCKS), plain HTTP through an HTTP proxy as a request with the whole
 * address. Its name and password stay out of the log.
 */
#include "uk_priv.h"

/* the socket library's base by a name of its own: the program may have a
 * SocketBase (and its proto's calls find it by the name) */
#define SocketBase uk_SocketBase

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/bsdsocket.h>
#include <libraries/bsdsocket.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/errno.h>
#include <netinet/in.h>
#include <netdb.h>

#define CONNECT_S   15          /* a connection: so long */
#define READ_S      30          /* an answer's next bytes: so long */
#define REDIRECTS   5
#define URL_MAX     2048

struct Library *SocketBase;     /* the calling process's, for the call */

static int go_on(void)
{
    return !uk_hooks || !uk_hooks->go_on || uk_hooks->go_on(uk_hooks->user);
}

static int nocase_n(const char *a, const char *b, int n)
{
    while (n-- > 0) {
        int x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z')
            x += 32;
        if (y >= 'A' && y <= 'Z')
            y += 32;
        if (x != y)
            return 1;
        if (!x)
            return 0;
    }
    return 0;
}

/* The socket ready (to write: wr), waited on secs at most, a quarter
 * second at a time: 1 ready, 0 not in time, -1 stopped. */
static int wait_sock(LONG s, BOOL wr, LONG secs)
{
    LONG left = secs * 4;
    while (left-- > 0) {
        fd_set fs;
        struct timeval tv;
        LONG r;
        if (!go_on())
            return -1;
        FD_ZERO(&fs);
        FD_SET(s, &fs);
        tv.tv_sec = 0;
        tv.tv_usec = 250000;
        r = WaitSelect(s + 1, wr ? NULL : &fs, wr ? &fs : NULL, NULL, &tv, NULL);
        if (r > 0)
            return 1;
        if (r < 0)
            return 0;
    }
    return 0;
}

/* ---- one connection: plain or TLS */
struct Conn {
    LONG s;
    APTR tls;                   /* NULL plain */
    struct UkTls *t;
    char *why;
    int wmax;
    struct UkProxy px;          /* the connection's proxy (kind 0 none) */
};

static void say(struct Conn *c, const char *m)
{
    uk_copy(c->why, m, c->wmax);
}

static BOOL resolve(const char *host, ULONG *addr)
{
    struct hostent *h;
    ULONG a = inet_addr((STRPTR)host);
    if (a != 0xFFFFFFFFUL) {
        *addr = a;
        return TRUE;
    }
    if (!(h = gethostbyname((STRPTR)host)) || h->h_length != 4)
        return FALSE;
    memcpy(addr, h->h_addr_list[0], 4);
    return TRUE;
}

/* An ENV: variable, for uk_proxy_pick (as getenv has it: global) */
static int env_get(void *u, const char *name, char *buf, int max)
{
    (void)u;
    return (int)GetVar((CONST_STRPTR)name, (STRPTR)buf, max, GVF_GLOBAL_ONLY);
}

/* the proxy's plain sending and receiving, for its tunnel (before TLS) */
static LONG conn_recv(struct Conn *c, UBYTE *buf, LONG n);
static BOOL conn_send(struct Conn *c, const char *buf, LONG n);

static int tun_send(void *io, void *b, int n)
{
    return conn_send((struct Conn *)io, (const char *)b, n) ? n : -1;
}

static int tun_recv(void *io, void *b, int n)
{
    return (int)conn_recv((struct Conn *)io, (UBYTE *)b, n);
}

static BOOL conn_open(struct Conn *c, const struct UkProject *p, const char *host, int port, BOOL tls)
{
    struct sockaddr_in sa;
    ULONG addr;
    LONG one = 1, e = 0, el = sizeof(e);
    const char *to = host;
    int to_port;
    char m[200];
    c->s = -1;
    c->tls = NULL;
    if (!port)
        port = tls ? 443 : 80;
    to_port = port;
    if (uk_proxy_pick(p ? p->proxy : NULL, env_get, NULL, tls, host, &c->px)) {
        to = c->px.host;
        to_port = c->px.port;
        uk_proxy_name(&c->px, m, sizeof(m));
        uk_log("http: through the proxy", m);
    }
    if (!resolve(to, &addr)) {
        sprintf(m, c->px.kind ? "the proxy %.60s was not found (no DNS, or no network)"
                              : "%.60s was not found (no DNS, or no network)", to);
        say(c, m);
        return FALSE;
    }
    if ((c->s = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        say(c, "no socket: is the TCP/IP stack running?");
        return FALSE;
    }
    IoctlSocket(c->s, FIONBIO, (char *)&one);
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = (UWORD)to_port;
    memcpy(&sa.sin_addr, &addr, 4);
    if ((connect(c->s, (struct sockaddr *)&sa, sizeof(sa)) < 0 && Errno() != EINPROGRESS) ||
        wait_sock(c->s, TRUE, CONNECT_S) <= 0 ||
        getsockopt(c->s, SOL_SOCKET, SO_ERROR, &e, &el) < 0 || e) {
        sprintf(m, !go_on() ? "stopped" : c->px.kind ? "the proxy %.60s did not answer" : "%.60s did not answer", to);
        say(c, m);
        CloseSocket(c->s);
        c->s = -1;
        return FALSE;
    }
    if (c->px.kind && !UK_PROXY_FORWARDS(&c->px, tls) &&
        !uk_proxy_tunnel(&c->px, host, port, tun_send, tun_recv, c, m, sizeof(m))) {
        char w[240];
        if (go_on()) {
            sprintf(w, "%.60s: %.150s", host, m);
            say(c, w);
        } else {
            say(c, "stopped");
        }
        CloseSocket(c->s);
        c->s = -1;
        return FALSE;
    }
    if (!tls)
        return TRUE;
    if (!uk_tls_open(c->t, SocketBase)) {
        sprintf(m, "HTTPS needs AmiSSL 5 or 6 (%.80s)", c->t->why);
        say(c, m);
    } else if (!(c->tls = uk_tls_new(c->t, c->s, host, TRUE))) {
        say(c, c->t->why[0] ? "no root certificates to check the server with (AmiSSL:Certs)"
                            : "not enough memory");
    } else {
        for (;;) {
            int r = uk_tls_handshake(c->t, c->tls);
            if (r == 1)
                return TRUE;
            if (r == UK_TLS_WANT_READ || r == UK_TLS_WANT_WRITE) {
                int w = wait_sock(c->s, r == UK_TLS_WANT_WRITE, READ_S);
                if (w > 0)
                    continue;
                say(c, w < 0 ? "stopped" : "the server did not answer");
            } else {
                sprintf(m, "%.60s: %.80s", host, c->t->why);
                uk_log("https", m);
                say(c, strncmp(c->t->why, "certificate", 11)
                           ? "the secure connection failed"
                           : "the server's certificate was not accepted (is the clock right?)");
            }
            break;
        }
        uk_tls_free(c->t, c->tls);
        c->tls = NULL;
    }
    CloseSocket(c->s);
    c->s = -1;
    return FALSE;
}

static void conn_close(struct Conn *c)
{
    if (c->tls)
        uk_tls_free(c->t, c->tls);
    c->tls = NULL;
    if (c->s >= 0)
        CloseSocket(c->s);
    c->s = -1;
}

static BOOL conn_send(struct Conn *c, const char *buf, LONG n)
{
    while (n > 0) {
        LONG w;
        if (wait_sock(c->s, TRUE, READ_S) <= 0)
            return FALSE;
        if (c->tls) {
            w = uk_tls_write(c->t, c->tls, buf, n);
            if (w == UK_TLS_WANT_READ || w == UK_TLS_WANT_WRITE)
                continue;
        } else {
            w = send(c->s, (APTR)buf, n, 0);
        }
        if (w <= 0)
            return FALSE;
        buf += w;
        n -= w;
    }
    return TRUE;
}

/* Some bytes: > 0 so many, 0 the end, -1 failed or stopped (why). */
static LONG conn_recv(struct Conn *c, UBYTE *buf, LONG n)
{
    for (;;) {
        LONG r;
        int w = c->tls && uk_tls_pending(c->t, c->tls) > 0 ? 1 : wait_sock(c->s, FALSE, READ_S);
        if (w <= 0) {
            say(c, w < 0 ? "stopped" : "the server stopped answering");
            return -1;
        }
        if (c->tls) {
            r = uk_tls_read(c->t, c->tls, buf, n);
            if (r == UK_TLS_WANT_READ || r == UK_TLS_WANT_WRITE)
                continue;
        } else {
            r = recv(c->s, buf, n, 0);
            if (r < 0 && Errno() == EWOULDBLOCK)
                continue;
        }
        return r < 0 ? (say(c, "the connection failed"), -1) : r;
    }
}

/* ---- the body: into memory or a file, chunked or not */
struct Sink {
    char *mem;                  /* AllocVec'd */
    ULONG len, cap, max;
    BPTR fh;
    ULONG got, size;
    BOOL full;                  /* memory: max reached (the rest dropped) */
    BOOL failed;
};

static BOOL sink_put(struct Sink *k, const UBYTE *b, ULONG n)
{
    if (!n)
        return TRUE;
    k->got += n;
    if (k->fh) {
        if (Write(k->fh, (APTR)b, (LONG)n) != (LONG)n) {
            k->failed = TRUE;
            return FALSE;
        }
    } else {
        if (k->len + n > k->max) {
            n = k->max - k->len;
            k->full = TRUE;
        }
        if (k->len + n > k->cap) {
            ULONG nc = k->cap ? k->cap * 2 : 16384;
            char *nm;
            while (nc < k->len + n)
                nc *= 2;
            if (!(nm = AllocVec(nc + 1, MEMF_ANY))) {
                k->failed = TRUE;
                return FALSE;
            }
            if (k->mem) {
                CopyMem(k->mem, nm, k->len);
                FreeVec(k->mem);
            }
            k->mem = nm;
            k->cap = nc;
        }
        CopyMem((APTR)b, k->mem + k->len, n);
        k->len += n;
        k->mem[k->len] = 0;
    }
    if (uk_hooks && uk_hooks->progress)
        uk_hooks->progress(uk_hooks->user, k->got, k->size);
    return TRUE;
}

/* A chunked body taken apart as it comes */
struct Chunks {
    int state;                  /* 0 size line, 1 data, 2 CRLF after data, 3 done */
    ULONG left;
    char line[24];
    int ll;
};

static BOOL chunks_put(struct Chunks *ch, struct Sink *k, const UBYTE *b, ULONG n)
{
    while (n && ch->state != 3) {
        if (ch->state == 1) {
            ULONG take = n < ch->left ? n : ch->left;
            if (!sink_put(k, b, take))
                return FALSE;
            b += take;
            n -= take;
            if (!(ch->left -= take))
                ch->state = 2;
            continue;
        }
        /* a line: the size (hex), or the CRLF after a chunk */
        {
            char c = (char)*b++;
            n--;
            if (c == '\n') {
                ch->line[ch->ll] = 0;
                if (ch->state == 2) {
                    ch->state = 0;
                } else {
                    ULONG v = 0;
                    const char *q = ch->line;
                    for (; *q; q++) {
                        int d = *q >= '0' && *q <= '9' ? *q - '0' : *q >= 'a' && *q <= 'f' ? *q - 'a' + 10
                              : *q >= 'A' && *q <= 'F' ? *q - 'A' + 10 : -1;
                        if (d < 0)
                            break;
                        v = v * 16 + (ULONG)d;
                    }
                    ch->left = v;
                    ch->state = v ? 1 : 3;
                }
                ch->ll = 0;
            } else if (c != '\r' && ch->ll < (int)sizeof(ch->line) - 1) {
                ch->line[ch->ll++] = c;
            }
        }
    }
    return TRUE;
}

/* One GET on an open connection: the status, with Location (loc) for a
 * redirect; a 200's body into the sink. -1 failed (why). */
static LONG one_get(struct Conn *c, const struct UkProject *p, const char *host, int port, BOOL tls,
                    const char *path, struct Sink *k, char *loc, LONG locmax)
{
    static char req[URL_MAX + 800], target[URL_MAX + 200];
    char auth[200];
    static UBYTE buf[16384];
    ULONG have = 0;
    char *eoh = NULL, *q;
    LONG status = 0, r;
    BOOL chunked = FALSE;
    struct Chunks ch;
    /* through an HTTP proxy, plain HTTP: the whole address, and its login */
    if (!uk_proxy_request_line(&c->px, tls, host, port, path, target, sizeof(target))) {
        say(c, "an address too long");
        return -1;
    }
    auth[0] = 0;
    if (UK_PROXY_FORWARDS(&c->px, tls))
        uk_proxy_auth(&c->px, auth, sizeof(auth));
    sprintf(req,
            "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %.40s/%.30s UpdateKit/" UK_VERSION_STRING
            "\r\nAccept: */*\r\n%sConnection: close\r\n\r\n",
            target, host, p && p->name ? p->name : "Amiga", p && p->version ? p->version : "0", auth);
    if (!conn_send(c, req, (LONG)strlen(req))) {
        say(c, go_on() ? "the request could not be sent" : "stopped");
        return -1;
    }
    /* the headers */
    while (!eoh) {
        if (have >= sizeof(buf) - 1) {
            say(c, "the server's answer had headers too long");
            return -1;
        }
        r = conn_recv(c, buf + have, (LONG)(sizeof(buf) - 1 - have));
        if (r <= 0) {
            if (!r)
                say(c, "the server closed the connection without an answer");
            return -1;
        }
        have += (ULONG)r;
        buf[have] = 0;
        eoh = strstr((char *)buf, "\r\n\r\n");
    }
    *eoh = 0;
    if (nocase_n((char *)buf, "http/", 5) || !(q = strchr((char *)buf, ' '))) {
        say(c, "the server's answer was not HTTP");
        return -1;
    }
    status = atol(q + 1);
    loc[0] = 0;
    k->size = 0;
    for (q = strstr((char *)buf, "\r\n"); q; q = strstr(q, "\r\n")) {
        q += 2;
        if (!nocase_n(q, "location:", 9)) {
            char *v = q + 9, *e;
            while (*v == ' ')
                v++;
            e = strstr(v, "\r\n");
            if ((e ? e - v : (LONG)strlen(v)) >= locmax) {
                say(c, "a redirect too long");
                return -1;
            }
            uk_copy(loc, v, e ? (e - v) + 1 : locmax);
        } else if (!nocase_n(q, "content-length:", 15)) {
            k->size = (ULONG)atol(q + 15);
        } else if (!nocase_n(q, "transfer-encoding:", 18)) {
            char *e = strstr(q, "\r\n"), save = 0;
            if (e) {
                save = *e;
                *e = 0;
            }
            if (strstr(q, "hunked"))
                chunked = TRUE;
            if (e)
                *e = save;
        }
    }
    if (status != 200)
        return status;                      /* a redirect, or an error: no body wanted */
    /* the body: what came with the headers, then the rest */
    memset(&ch, 0, sizeof(ch));
    {
        UBYTE *b = (UBYTE *)eoh + 4;
        ULONG n = have - (ULONG)(b - buf);
        for (;;) {
            if (!(chunked ? chunks_put(&ch, k, b, n) : sink_put(k, b, n))) {
                say(c, k->fh ? "the file could not be written (a full disk?)" : "not enough memory");
                return -1;
            }
            if (k->full || (chunked && ch.state == 3) || (!chunked && k->size && k->got >= k->size))
                break;
            r = conn_recv(c, buf, sizeof(buf));
            if (r < 0)
                return -1;
            if (!r)
                break;                      /* closed: all there */
            b = buf;
            n = (ULONG)r;
        }
    }
    if (!k->full && !chunked && k->size && k->got < k->size) {
        say(c, "the download stopped short");
        return -1;
    }
    return status;
}

int uk_get(const struct UkProject *p, const struct UkHooks *h, const char *url, char **body,
           unsigned long *len, unsigned long max, const char *file, char *why, int wmax)
{
    static char path[URL_MAX], loc[URL_MAX], cur[URL_MAX];
    static struct UkTls tls;                /* (the caller's process's: opened and closed here) */
    struct Conn c;
    struct Sink k;
    char host[128], m[200];
    int tls_on, port, hops;
    LONG status = -1;
    const struct UkHooks *was = uk_hooks;
    uk_hooks = h;
    if (body)
        *body = NULL;
    if (len)
        *len = 0;
    memset(&k, 0, sizeof(k));
    k.max = max ? max : 1UL << 20;
    memset(&c, 0, sizeof(c));
    c.s = -1;
    c.why = why;
    c.wmax = wmax;
    c.t = &tls;
    why[0] = 0;
    if (!(SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4))) {
        uk_copy(why, "no TCP/IP stack is running (bsdsocket.library)", wmax);
        uk_hooks = was;
        return UK_FAILED;
    }
    SocketBaseTags(SBTM_SETVAL(SBTC_ERRNOPTR(sizeof(tls.err))), (ULONG)&tls.err, TAG_DONE);
    uk_tls_set_certs(p && p->certs ? p->certs : "");
    uk_copy(cur, url, sizeof(cur));
    for (hops = 0; hops <= REDIRECTS; hops++) {
        if (!uk_split_url(cur, &tls_on, host, sizeof(host), &port, path, sizeof(path))) {
            sprintf(m, "not an address UpdateKit can fetch: %.80s", cur);
            uk_copy(why, m, wmax);
            break;
        }
        if (tls_on && p && !p->https) {
            uk_copy(why, "HTTPS is off for this program", wmax);
            break;
        }
        if (!conn_open(&c, p, host, port, (BOOL)tls_on))
            break;
        if (file && !k.fh && !(k.fh = Open((CONST_STRPTR)file, MODE_NEWFILE))) {
            conn_close(&c);
            uk_copy(why, "the file could not be made", wmax);
            break;
        }
        status = one_get(&c, p, host, port ? port : tls_on ? 443 : 80, (BOOL)tls_on, path, &k, loc, sizeof(loc));
        conn_close(&c);
        if (status < 0)
            break;
        if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && loc[0]) {
            if (loc[0] == '/') {
                /* the same server's: its host kept */
                sprintf(cur, "%s://%.100s", tls_on ? "https" : "http", host);
                if (port)
                    sprintf(cur + strlen(cur), ":%ld", (long)port);
                if (strlen(cur) + strlen(loc) >= sizeof(cur)) {
                    uk_copy(why, "a redirect too long", wmax);
                    status = -1;
                    break;
                }
                strcat(cur, loc);
            } else {
                uk_copy(cur, loc, sizeof(cur));
            }
            {
                char *qm;
                uk_copy(m, cur, 100);
                if ((qm = strchr(m, '?')))
                    *qm = 0;                /* (a signed address's key kept out of the log) */
                uk_log("http: redirected", m);
            }
            status = -1;
            continue;
        }
        break;
    }
    if (k.fh) {
        Close(k.fh);
        if (status != 200)
            DeleteFile((CONST_STRPTR)file);
    }
    if (status == 200 && !file && body) {
        if (!k.mem && (k.mem = AllocVec(1, MEMF_ANY)))
            k.mem[0] = 0;
        *body = k.mem;
        k.mem = NULL;
    }
    if (len)
        *len = file ? k.got : k.len;
    if (k.mem)
        FreeVec(k.mem);
    uk_tls_close(&tls);
    CloseLibrary(SocketBase);
    SocketBase = NULL;
    if (status > 0 && status != 200 && !why[0]) {
        sprintf(m, "the server answered %ld", (long)status);
        uk_copy(why, m, wmax);
    } else if (status < 0 && !why[0]) {
        uk_copy(why, hops > REDIRECTS ? "too many redirects" : "the request failed", wmax);
    }
    uk_hooks = was;
    return status < 0 ? UK_FAILED : (int)status;
}

/* A network to ask over: bsdsocket.library opens, and a route out exists
 * (a UDP socket "connected" toward a public address, which sends nothing,
 * gets a local address). A stack that is there but not started, or has no
 * interface online, has none. With a proxy set, the route wanted is to it. */
int uk_net_up(void)
{
    struct sockaddr_in sa;
    struct UkProxy px;
    LONG s, sl = sizeof(sa);
    ULONG toward = 0x01010101UL;            /* 1.1.1.1: only a direction */
    int up = -1;
    if (!(SocketBase = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 4)))
        return 0;
    /* with a proxy, a route to it is what counts (a network may have no
     * other way out) */
    if (uk_proxy_pick(NULL, env_get, NULL, 1, "api.github.com", &px) &&
        !resolve(px.host, &toward)) {
        CloseLibrary(SocketBase);
        SocketBase = NULL;
        return 0;
    }
    if ((s = socket(AF_INET, SOCK_DGRAM, 0)) >= 0) {
        memset(&sa, 0, sizeof(sa));
        sa.sin_len = sizeof(sa);
        sa.sin_family = AF_INET;
        sa.sin_port = 53;
        sa.sin_addr.s_addr = toward;
        if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0)
            up = 0;                         /* no route: no network */
        else if (getsockname(s, (struct sockaddr *)&sa, &sl) >= 0)
            up = sa.sin_addr.s_addr != 0;
        CloseSocket(s);
    }
    CloseLibrary(SocketBase);
    SocketBase = NULL;
    return up;
}
