/*
 * UpdateKit - proxies: HTTP (CONNECT for HTTPS, a full address for plain
 * HTTP) and SOCKS 4a/5, as curl and wget find them: https_proxy,
 * http_proxy, all_proxy and no_proxy (either case), here ENV: variables.
 * Copyright (c) 2026 Brian King. MIT licence.
 *
 * Plain C, no Amiga headers: the host test runs it against real proxies.
 * A program reads its variables by a getter (GetVar on the Amiga), and
 * does its own sending and receiving through two calls of its own, so a
 * non-blocking socket, its waits and its cancelling stay the program's.
 *
 * Local addresses never go through a proxy: localhost, 127/8, 10/8,
 * 172.16/12, 192.168/16, 169.254/16, a name with no dot, and the names
 * home networks use (.local, .lan, .home, .home.arpa, .internal,
 * .localdomain). So a Jellyfin or Plex server at home is reached directly
 * with a proxy set for the internet. no_proxy adds names (a suffix, with
 * or without its dot), addresses and ranges (192.168.0.0/16); "*" is all.
 *
 * A proxy's name and password are never logged: uk_proxy_name gives
 * "socks5 host:port" for messages.
 */
#include "updatekit.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int nocase_n(const char *a, const char *b, int n)
{
    while (n-- > 0) {
        int x = lower((unsigned char)*a++), y = lower((unsigned char)*b++);
        if (x != y)
            return x - y;
        if (!x)
            return 0;
    }
    return 0;
}

static void copy_n(char *d, const char *s, int n, int max)
{
    if (n >= max)
        n = max - 1;
    if (n < 0)
        n = 0;
    memcpy(d, s, n);
    d[n] = 0;
}

/* %XX in a name or password (curl's user:p%40ss@host) */
static void unescape(char *s)
{
    char *d = s;
    while (*s) {
        if (s[0] == '%' && s[1] && s[2]) {
            char h[3];
            char *e;
            long v;
            h[0] = s[1];
            h[1] = s[2];
            h[2] = 0;
            v = strtol(h, &e, 16);
            if (!*e) {
                *d++ = (char)v;
                s += 3;
                continue;
            }
        }
        *d++ = *s++;
    }
    *d = 0;
}

int uk_proxy_parse(const char *spec, struct UkProxy *px)
{
    const char *s = spec, *at, *end, *hp, *colon;
    char port[8];
    memset(px, 0, sizeof(*px));
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s || !nocase_n(s, "none", 5) || !nocase_n(s, "direct", 7) || !nocase_n(s, "off", 4))
        return 1;                           /* none: direct */
    px->kind = UK_PROXY_HTTP;
    px->port = 1080;                        /* (curl's, for every kind, with none given) */
    if (!nocase_n(s, "http://", 7)) {
        s += 7;
    } else if (!nocase_n(s, "socks5h://", 10) || !nocase_n(s, "socks5://", 9)) {
        s += s[6] == 'h' || s[6] == 'H' ? 10 : 9;
        px->kind = UK_PROXY_SOCKS5;
    } else if (!nocase_n(s, "socks4a://", 10) || !nocase_n(s, "socks4://", 9)) {
        s += s[6] == 'a' || s[6] == 'A' ? 10 : 9;
        px->kind = UK_PROXY_SOCKS4;
    } else if (!nocase_n(s, "socks://", 8)) {
        s += 8;
        px->kind = UK_PROXY_SOCKS5;
    } else if (strstr(s, "://")) {
        return 0;                           /* https:// proxies (TLS to the proxy): not here */
    }                                       /* (host:port alone: HTTP, as curl has it) */
    end = s + strcspn(s, "/ \t\r\n");
    at = NULL;
    for (hp = s; hp < end; hp++)
        if (*hp == '@')
            at = hp;                        /* the last @: a password may hold one */
    hp = s;
    if (at) {
        const char *c = memchr(s, ':', at - s);
        copy_n(px->user, s, (int)((c ? c : at) - s), sizeof(px->user));
        if (c)
            copy_n(px->pass, c + 1, (int)(at - c - 1), sizeof(px->pass));
        unescape(px->user);
        unescape(px->pass);
        hp = at + 1;
    }
    colon = NULL;
    if (*hp == '[')
        return 0;                           /* IPv6: no */
    colon = memchr(hp, ':', end - hp);
    copy_n(px->host, hp, (int)((colon ? colon : end) - hp), sizeof(px->host));
    if (colon) {
        copy_n(port, colon + 1, (int)(end - colon - 1), sizeof(port));
        px->port = atoi(port);
    }
    if (!px->host[0] || px->port <= 0 || px->port > 65535) {
        px->kind = UK_PROXY_NONE;
        return 0;
    }
    return 1;
}

/* a.b.c.d: 1 and its bytes */
static int quad(const char *s, unsigned char ip[4])
{
    int i;
    for (i = 0; i < 4; i++) {
        long v = 0;
        int n = 0;
        while (*s >= '0' && *s <= '9' && n < 4) {
            v = v * 10 + (*s++ - '0');
            n++;
        }
        if (!n || v > 255)
            return 0;
        ip[i] = (unsigned char)v;
        if (i < 3 && *s++ != '.')
            return 0;
    }
    return !*s;
}

static int ends_with(const char *host, const char *suf)
{
    int h = (int)strlen(host), n = (int)strlen(suf);
    if (n > h)
        return 0;
    if (nocase_n(host + h - n, suf, n))
        return 0;
    /* the whole name, or at a dot ("example.com" matches www.example.com,
     * not badexample.com) */
    return n == h || suf[0] == '.' || host[h - n - 1] == '.';
}

int uk_proxy_local(const char *host)
{
    static const char *const home[] = {".local", ".lan", ".home", ".home.arpa", ".internal",
                                       ".localdomain", NULL};
    unsigned char ip[4];
    int i;
    if (quad(host, ip))
        return ip[0] == 127 || ip[0] == 10 || (ip[0] == 172 && (ip[1] & 0xF0) == 16) ||
               (ip[0] == 192 && ip[1] == 168) || (ip[0] == 169 && ip[1] == 254) || ip[0] == 0;
    if (!nocase_n(host, "localhost", 10) || !strchr(host, '.'))
        return 1;
    for (i = 0; home[i]; i++)
        if (ends_with(host, home[i]))
            return 1;
    return 0;
}

/* host named by no_proxy ("a, b c"): a name's suffix, an address, a range */
static int listed(const char *host, const char *list)
{
    unsigned char ip[4], net[4];
    int is_ip = quad(host, ip);
    const char *s = list;
    while (*s) {
        char e[128];
        int n;
        while (*s == ',' || *s == ' ' || *s == '\t')
            s++;
        n = (int)strcspn(s, ", \t");
        if (!n)
            break;
        copy_n(e, s, n, sizeof(e));
        s += n;
        if (!strcmp(e, "*"))
            return 1;
        {
            char *slash = strchr(e, '/'), *colon;
            int bits = 32;
            if (slash) {
                bits = atoi(slash + 1);
                *slash = 0;
            }
            if ((colon = strchr(e, ':')) && !slash)
                *colon = 0;                 /* host:port: the port not looked at */
            if (quad(e, net)) {
                if (is_ip && bits >= 0 && bits <= 32) {
                    unsigned long a = ((unsigned long)ip[0] << 24) | ((unsigned long)ip[1] << 16) |
                                      ((unsigned long)ip[2] << 8) | ip[3];
                    unsigned long b = ((unsigned long)net[0] << 24) | ((unsigned long)net[1] << 16) |
                                      ((unsigned long)net[2] << 8) | net[3];
                    unsigned long m = bits ? 0xFFFFFFFFUL << (32 - bits) : 0;
                    if (((a ^ b) & m & 0xFFFFFFFFUL) == 0)
                        return 1;
                }
                continue;
            }
        }
        if (!is_ip && ends_with(host, e[0] == '*' ? e + 1 : e))
            return 1;
    }
    return 0;
}

int uk_proxy_pick(const char *setting, UkGetVar get, void *user, int tls, const char *host,
                  struct UkProxy *px)
{
    static const char *const names_tls[] = {"https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY", NULL};
    static const char *const names_plain[] = {"http_proxy", "HTTP_PROXY", "all_proxy", "ALL_PROXY", NULL};
    const char *const *n = tls ? names_tls : names_plain;
    char v[300], no[256];
    memset(px, 0, sizeof(*px));
    no[0] = 0;
    if (get && get(user, "no_proxy", no, sizeof(no)) <= 0 && get(user, "NO_PROXY", no, sizeof(no)) <= 0)
        no[0] = 0;
    v[0] = 0;
    if (setting && setting[0])
        copy_n(v, setting, (int)strlen(setting), sizeof(v));    /* the program's own: it rules */
    else if (get)
        for (; *n; n++)
            if (get(user, *n, v, sizeof(v)) > 0 && v[0])
                break;
    if (!v[0] || !uk_proxy_parse(v, px) || !px->kind)
        return 0;
    if (uk_proxy_local(host) || (no[0] && listed(host, no))) {
        memset(px, 0, sizeof(*px));
        return 0;
    }
    return 1;
}

int uk_proxy_name(const struct UkProxy *px, char *out, int max)
{
    char m[180];
    if (!px || !px->kind)
        sprintf(m, "none");
    else
        sprintf(m, "%s %.128s:%ld", px->kind == UK_PROXY_HTTP ? "http" : px->kind == UK_PROXY_SOCKS4 ? "socks4a"
                                                                                                   : "socks5",
                px->host, (long)px->port);
    copy_n(out, m, (int)strlen(m), max);
    return (int)strlen(out);
}

static void b64(const unsigned char *in, int n, char *out)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    while (n > 0) {
        unsigned long v = (unsigned long)in[0] << 16 | (n > 1 ? (unsigned long)in[1] << 8 : 0) | (n > 2 ? in[2] : 0);
        *out++ = t[(v >> 18) & 63];
        *out++ = t[(v >> 12) & 63];
        *out++ = n > 1 ? t[(v >> 6) & 63] : '=';
        *out++ = n > 2 ? t[v & 63] : '=';
        in += 3;
        n -= 3;
    }
    *out = 0;
}

int uk_proxy_auth(const struct UkProxy *px, char *out, int max)
{
    char up[130], enc[180];
    out[0] = 0;
    if (!px || px->kind != UK_PROXY_HTTP || !px->user[0])
        return 0;
    sprintf(up, "%.63s:%.63s", px->user, px->pass);
    b64((const unsigned char *)up, (int)strlen(up), enc);
    if ((int)(strlen(enc) + 32) >= max)
        return 0;
    sprintf(out, "Proxy-Authorization: Basic %s\r\n", enc);
    return (int)strlen(out);
}

/* exactly n bytes, or fail */
static int get_n(UkIo recv_fn, void *io, unsigned char *b, int n)
{
    while (n > 0) {
        int r = recv_fn(io, b, n);
        if (r <= 0)
            return 0;
        b += r;
        n -= r;
    }
    return 1;
}

static int put_n(UkIo send_fn, void *io, const unsigned char *b, int n)
{
    while (n > 0) {
        int r = send_fn(io, (void *)b, n);
        if (r <= 0)
            return 0;
        b += r;
        n -= r;
    }
    return 1;
}

static int fail(char *why, int wmax, const char *m)
{
    copy_n(why, m, (int)strlen(m), wmax);
    return 0;
}

static int tunnel_http(const struct UkProxy *px, const char *host, int port, UkIo send_fn, UkIo recv_fn,
                       void *io, char *why, int wmax)
{
    char req[800], auth[200], line[200];
    unsigned char c;
    int ln = 0, code = -1, total = 0;
    uk_proxy_auth(px, auth, sizeof(auth));
    sprintf(req, "CONNECT %.200s:%ld HTTP/1.1\r\nHost: %.200s:%ld\r\n%sProxy-Connection: Keep-Alive\r\n\r\n", host,
            (long)port, host, (long)port, auth);
    if (!put_n(send_fn, io, (const unsigned char *)req, (int)strlen(req)))
        return fail(why, wmax, "the proxy did not take the request");
    /* its answer, a byte at a time (nothing of the server's read with it),
     * a line at a time: the status line, headers, a blank line */
    for (;;) {
        if (!get_n(recv_fn, io, &c, 1))
            return fail(why, wmax, "the proxy closed the connection");
        if (++total > 16384)
            return fail(why, wmax, "the proxy's answer was too long");
        if (c == '\r')
            continue;
        if (c != '\n') {
            if (ln < (int)sizeof(line) - 1)
                line[ln++] = (char)c;
            continue;
        }
        line[ln] = 0;
        if (code < 0) {
            char *sp;
            if (nocase_n(line, "http/", 5) || !(sp = strchr(line, ' ')))
                return fail(why, wmax, "the proxy's answer was not HTTP");
            code = atoi(sp + 1);
        } else if (!ln) {
            break;                          /* the blank line: the tunnel's open (if 200) */
        }
        ln = 0;
    }
    if (code == 200)
        return 1;
    if (code == 407)
        return fail(why, wmax, px->user[0] ? "the proxy did not accept its name and password"
                                           : "the proxy wants a name and password");
    sprintf(line, "the proxy refused the connection (%ld)", (long)code);
    return fail(why, wmax, line);
}

static int tunnel_socks4(const struct UkProxy *px, const char *host, int port, UkIo send_fn, UkIo recv_fn,
                         void *io, char *why, int wmax)
{
    unsigned char b[400], ip[4];
    int n = 0, named = !quad(host, ip);
    b[n++] = 4;
    b[n++] = 1;                             /* CONNECT */
    b[n++] = (unsigned char)(port >> 8);
    b[n++] = (unsigned char)port;
    if (named) {
        b[n++] = 0;                         /* 0.0.0.1: 4a, the name follows */
        b[n++] = 0;
        b[n++] = 0;
        b[n++] = 1;
    } else {
        memcpy(b + n, ip, 4);
        n += 4;
    }
    /* (no sprintf's count: amiga.lib's, RawDoFmt's, gives none) */
    sprintf((char *)b + n, "%.63s", px->user);
    n += (int)strlen((char *)b + n) + 1;
    if (named) {
        sprintf((char *)b + n, "%.255s", host);
        n += (int)strlen((char *)b + n) + 1;
    }
    if (!put_n(send_fn, io, b, n) || !get_n(recv_fn, io, b, 8))
        return fail(why, wmax, "the proxy closed the connection");
    if (b[1] == 0x5A)
        return 1;
    return fail(why, wmax, b[1] == 0x5D || b[1] == 0x5C ? "the proxy did not accept its name"
                                                        : "the proxy refused the connection");
}

static int tunnel_socks5(const struct UkProxy *px, const char *host, int port, UkIo send_fn, UkIo recv_fn,
                         void *io, char *why, int wmax)
{
    static const char *const rep[] = {"", "the proxy failed", "the proxy's rules refused the connection",
                                      "the proxy found no way to the network", "the proxy found no way to the server",
                                      "the server refused the connection (through the proxy)",
                                      "the proxy gave up waiting for the server", "the proxy refused the request",
                                      "the proxy refused the address"};
    unsigned char b[600], ip[4];
    int n, hl = (int)strlen(host);
    /* hello: no login, and name and password if there are */
    b[0] = 5;
    b[1] = px->user[0] ? 2 : 1;
    b[2] = 0;
    b[3] = 2;
    if (!put_n(send_fn, io, b, 2 + b[1]) || !get_n(recv_fn, io, b, 2))
        return fail(why, wmax, px->user[0] ? "the proxy closed the connection"
                                           : "the proxy closed the connection (does it want a name and password?)");
    if (b[0] != 5)
        return fail(why, wmax, "the proxy does not speak SOCKS5");
    if (b[1] == 2) {
        int ul = (int)strlen(px->user), pl = (int)strlen(px->pass);
        if (!px->user[0])
            return fail(why, wmax, "the proxy wants a name and password");
        n = 0;
        b[n++] = 1;
        b[n++] = (unsigned char)ul;
        memcpy(b + n, px->user, ul);
        n += ul;
        b[n++] = (unsigned char)pl;
        memcpy(b + n, px->pass, pl);
        n += pl;
        if (!put_n(send_fn, io, b, n) || !get_n(recv_fn, io, b, 2))
            return fail(why, wmax, "the proxy did not accept its name and password");  /* (some close) */
        if (b[1])
            return fail(why, wmax, "the proxy did not accept its name and password");
    } else if (b[1]) {
        return fail(why, wmax, px->user[0] ? "the proxy accepted no way of logging in"
                                           : "the proxy wants a name and password");
    }
    /* the server: by name (the proxy looks it up) or address */
    n = 0;
    b[n++] = 5;
    b[n++] = 1;                             /* CONNECT */
    b[n++] = 0;
    if (quad(host, ip)) {
        b[n++] = 1;
        memcpy(b + n, ip, 4);
        n += 4;
    } else {
        if (hl > 255)
            return fail(why, wmax, "the server's name is too long");
        b[n++] = 3;
        b[n++] = (unsigned char)hl;
        memcpy(b + n, host, hl);
        n += hl;
    }
    b[n++] = (unsigned char)(port >> 8);
    b[n++] = (unsigned char)port;
    if (!put_n(send_fn, io, b, n) || !get_n(recv_fn, io, b, 4))
        return fail(why, wmax, "the proxy closed the connection");
    if (b[0] != 5)
        return fail(why, wmax, "the proxy does not speak SOCKS5");
    if (b[1])
        return fail(why, wmax, b[1] < 9 ? rep[b[1]] : "the proxy refused the connection");
    /* its bound address: read past */
    n = b[3] == 1 ? 4 : b[3] == 4 ? 16 : 0;
    if (b[3] == 3) {
        if (!get_n(recv_fn, io, b, 1))
            return fail(why, wmax, "the proxy closed the connection");
        n = b[0];
    }
    if (!get_n(recv_fn, io, b, n + 2))
        return fail(why, wmax, "the proxy closed the connection");
    return 1;
}

int uk_proxy_tunnel(const struct UkProxy *px, const char *host, int port, UkIo send_fn, UkIo recv_fn,
                    void *io, char *why, int wmax)
{
    why[0] = 0;
    switch (px ? px->kind : 0) {
    case UK_PROXY_HTTP:
        return tunnel_http(px, host, port, send_fn, recv_fn, io, why, wmax);
    case UK_PROXY_SOCKS4:
        return tunnel_socks4(px, host, port, send_fn, recv_fn, io, why, wmax);
    case UK_PROXY_SOCKS5:
        return tunnel_socks5(px, host, port, send_fn, recv_fn, io, why, wmax);
    }
    return 1;
}

int uk_proxy_request_line(const struct UkProxy *px, int tls, const char *host, int port,
                          const char *path, char *out, int max)
{
    /* plain HTTP through an HTTP proxy: the whole address ("GET http://
     * aminet.net/mus/play/x.readme"); otherwise (a tunnel, or none) the
     * path alone */
    char m[2400];
    if (px && px->kind == UK_PROXY_HTTP && !tls) {
        if (port && port != 80)
            sprintf(m, "http://%.200s:%ld%.2000s", host, (long)port, path);
        else
            sprintf(m, "http://%.200s%.2000s", host, path);
    } else {
        sprintf(m, "%.2000s", path);
    }
    if ((int)strlen(m) >= max)
        return 0;
    strcpy(out, m);
    return 1;
}
