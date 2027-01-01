/*
 * UpdateKit - the plain C part: versions compared, GitHub's and Aminet's
 * answers read, patterns, a project's description. No Amiga calls: tested
 * on the host (tests/uk_host.c).
 * Copyright (c) 2026 Brian King. MIT licence.
 */
#include "updatekit.h"

#include <string.h>
#include <stdio.h>

static void copy(char *to, const char *from, int max)
{
    int n = 0;
    if (max <= 0)
        return;
    while (from && from[n] && n < max - 1) {
        to[n] = from[n];
        n++;
    }
    to[n] = 0;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* ---------------------------------------------------------------- versions */

/* "1.0.1-beta2": its numbers (4 at most) and whether it is a release (1) or
 * before one (0: -alpha, -beta, -rc, -pre); a build after a release
 * ("-3-gabcdef") counts as the release. */
static void ver_parse(const char *s, long n[4], int *final)
{
    int i = 0;
    n[0] = n[1] = n[2] = n[3] = 0;
    *final = 1;
    while (*s == ' ' || *s == 'v' || *s == 'V')
        s++;
    while (i < 4 && *s >= '0' && *s <= '9') {
        long v = 0;
        while (*s >= '0' && *s <= '9')
            v = v * 10 + (*s++ - '0');
        n[i++] = v;
        if (*s != '.')
            break;
        s++;
    }
    if (*s == '-' || *s == '_' || *s == ' ') {
        int c = lower((unsigned char)s[1]);
        if (c == 'a' || c == 'b' || c == 'r' || c == 'p')
            *final = 0;
    }
}

int uk_vercmp(const char *a, const char *b)
{
    long na[4], nb[4];
    int fa, fb, i;
    ver_parse(a ? a : "", na, &fa);
    ver_parse(b ? b : "", nb, &fb);
    for (i = 0; i < 4; i++)
        if (na[i] != nb[i])
            return na[i] < nb[i] ? -1 : 1;
    return fa - fb;
}

/* ---------------------------------------------------------------- patterns */

/* '*' or "#?" any run of characters except '/', '?' one (not '/'); case
 * ignored. A pattern ending in "/#?" (or "/" and a star) takes everything below
 * that drawer ("c/#?": c/x and c/games/x). */
static int match_at(const char *p, const char *s)
{
    for (;;) {
        if (p[0] == '#' && p[1] == '?') {
            p += 2;
            goto star;
        }
        if (*p == '*') {
            p++;
        star:
            if (!*p)
                return !strchr(s, '/');    /* (a run stops at a drawer) */
            for (;;) {
                if (match_at(p, s))
                    return 1;
                if (!*s || *s == '/')
                    return 0;
                s++;
            }
        }
        if (!*p)
            return !*s;
        if (!*s)
            return 0;
        if (*p == '?') {
            if (*s == '/')
                return 0;
        } else if (lower((unsigned char)*p) != lower((unsigned char)*s)) {
            return 0;
        }
        p++;
        s++;
    }
}

int uk_match(const char *pattern, const char *name)
{
    size_t n;
    if (!pattern || !name)
        return 0;
    n = strlen(pattern);
    /* "drawer/#?" (or a star after the slash): the whole drawer, at any depth */
    if ((n >= 3 && !strcmp(pattern + n - 3, "/#?")) || (n >= 2 && !strcmp(pattern + n - 2, "/*"))) {
        size_t d = n - (pattern[n - 1] == '*' ? 1 : 2);     /* with its '/' */
        char dir[256];
        if (d >= sizeof(dir))
            return 0;
        memcpy(dir, pattern, d);
        dir[d] = 0;
        /* the drawer's part matched as a pattern itself, then anything */
        {
            const char *slash = name;
            int depth = 0;
            const char *q;
            for (q = dir; *q; q++)
                if (*q == '/')
                    depth++;
            /* name's first `depth` parts */
            while (depth && (slash = strchr(slash, '/')) != NULL) {
                slash++;
                depth--;
            }
            if (depth || !slash || !*slash)
                return 0;
            {
                char head[256];
                size_t h = (size_t)(slash - name);
                if (h >= sizeof(head))
                    return 0;
                memcpy(head, name, h);
                head[h] = 0;
                return match_at(dir, head);
            }
        }
    }
    return match_at(pattern, name);
}

int uk_match_any(const char *patterns, const char *name)
{
    char one[256];
    const char *p = patterns, *e;
    if (!patterns)
        return 0;
    while (*p) {
        size_t n;
        while (*p == ';' || *p == ' ')
            p++;
        if (!*p)
            break;
        e = strchr(p, ';');
        n = e ? (size_t)(e - p) : strlen(p);
        while (n && p[n - 1] == ' ')
            n--;
        if (n && n < sizeof(one)) {
            memcpy(one, p, n);
            one[n] = 0;
            if (uk_match(one, name))
                return 1;
        }
        if (!e)
            break;
        p = e + 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- GitHub */

/* A JSON string's value after "key", from p, unescaped into out (\n kept,
 * \uXXXX as Latin-1 where it is one, else '?'). NULL not found; else where
 * reading stopped. */
static const char *json_str(const char *p, const char *key, char *out, int max)
{
    char pat[48];
    const char *q;
    int n = 0;
    sprintf(pat, "\"%.40s\"", key);
    for (;;) {
        if (!(q = strstr(p, pat)))
            return NULL;
        q += strlen(pat);
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
            q++;
        if (*q == ':')
            break;
        p = q;
    }
    q++;
    while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
        q++;
    if (*q != '"') {
        if (max)
            out[0] = 0;
        return q;
    }
    q++;
    while (*q && *q != '"') {
        int c = (unsigned char)*q++;
        if (c == '\\' && *q) {
            c = (unsigned char)*q++;
            switch (c) {
            case 'n': c = '\n'; break;
            case 'r': case 'b': case 'f': c = 0; break;
            case 't': c = ' '; break;
            case 'u': {
                int k, v = 0;
                for (k = 0; k < 4 && *q; k++, q++) {
                    int d = lower((unsigned char)*q);
                    v = v * 16 + (d >= 'a' ? d - 'a' + 10 : d - '0');
                }
                c = v >= 32 && v < 127 ? v : v == 0x2013 || v == 0x2014 ? '-' :
                    v == 0x2018 || v == 0x2019 ? '\'' : v == 0x201c || v == 0x201d ? '"' :
                    v == 0xd7 ? 'x' : v >= 0xa0 && v <= 0xff ? v : '?';
                if (v >= 0xd800 && v <= 0xdbff && q[0] == '\\' && q[1] == 'u')
                    q += 6;
                break;
            }
            default: break;
            }
        } else if (c >= 0x80) {
            int v = -1;
            if ((c & 0xe0) == 0xc0 && (*q & 0xc0) == 0x80) {
                v = ((c & 0x1f) << 6) | (*q++ & 0x3f);
            } else {
                while ((*q & 0xc0) == 0x80)
                    q++;
                if (c == 0xe2)
                    v = '-';
            }
            c = v == 0xd7 ? 'x' : v >= 0xa0 && v <= 0xff ? v : v > 0 && v < 0x80 ? v : '?';
        }
        if (c && n < max - 1)
            out[n++] = (char)c;
    }
    if (max)
        out[n] = 0;
    return *q ? q + 1 : q;
}

static int is_lha(const char *nm)
{
    size_t n = strlen(nm);
    return n >= 4 && nm[n - 4] == '.' && lower((unsigned char)nm[n - 3]) == 'l' &&
           lower((unsigned char)nm[n - 2]) == 'h' && lower((unsigned char)nm[n - 1]) == 'a';
}

int uk_from_github(const char *json, const char *asset, struct UkRelease *r)
{
    static char tmp[600];
    static char notes[8000];
    const char *p, *a;
    memset(r, 0, sizeof(*r));
    if (!json || !json_str(json, "tag_name", tmp, sizeof(tmp)) || !tmp[0])
        return 0;
    copy(r->version, tmp[0] == 'v' || tmp[0] == 'V' ? tmp + 1 : tmp, sizeof(r->version));
    if (json_str(json, "published_at", tmp, sizeof(tmp)) && strlen(tmp) >= 10) {
        memcpy(r->date, tmp, 10);
        r->date[10] = 0;
    }
    p = json;
    while ((a = json_str(p, "browser_download_url", tmp, sizeof(tmp))) != NULL) {
        const char *nm = strrchr(tmp, '/');
        p = a;
        nm = nm ? nm + 1 : tmp;
        if (asset && asset[0] ? uk_match(asset, nm) : is_lha(nm)) {
            copy(r->url, tmp, sizeof(r->url));
            break;
        }
    }
    if (json_str(json, "body", notes, sizeof(notes)))
        uk_plain(notes, r->notes, sizeof(r->notes));
    strcpy(r->from, "GitHub");
    return 1;
}

/* ---------------------------------------------------------------- Aminet */

int uk_from_aminet(const char *readme, const char *place, struct UkRelease *r)
{
    const char *p = readme;
    memset(r, 0, sizeof(*r));
    while (p && *p) {
        if (!strncmp(p, "Version:", 8)) {
            int n = 0;
            p += 8;
            while (*p == ' ' || *p == '\t')
                p++;
            while (*p && *p != '\r' && *p != '\n' && *p != ' ' && n < (int)sizeof(r->version) - 1)
                r->version[n++] = *p++;
            r->version[n] = 0;
            if (!n)
                return 0;
            if (place && place[0] && strlen(place) < sizeof(r->url) - 30)
                sprintf(r->url, "http://aminet.net/%s.lha", place);
            strcpy(r->from, "Aminet");
            return 1;
        }
        if (*p == '\r' || *p == '\n')
            break;                      /* the header ends at its first empty line */
        p = strchr(p, '\n');
        if (p)
            p++;
    }
    return 0;
}

/* ---------------------------------------------------------------- URLs, text */

int uk_split_url(const char *url, int *tls, char *host, int hmax, int *port, char *path, int pmax)
{
    const char *h, *e, *c;
    int n;
    *port = 0;
    if (!strncmp(url, "https://", 8)) {
        *tls = 1;
        h = url + 8;
    } else if (!strncmp(url, "http://", 7)) {
        *tls = 0;
        h = url + 7;
    } else {
        return 0;
    }
    e = strchr(h, '/');
    if (!e)
        e = h + strlen(h);
    c = memchr(h, ':', (size_t)(e - h));
    n = (int)((c ? c : e) - h);
    if (n <= 0 || n >= hmax)
        return 0;
    memcpy(host, h, (size_t)n);
    host[n] = 0;
    if (c) {
        const char *d = c + 1;
        int v = 0;
        while (d < e && *d >= '0' && *d <= '9')
            v = v * 10 + (*d++ - '0');
        *port = v;
    }
    if (!*e) {
        if (pmax < 2)
            return 0;
        strcpy(path, "/");
    } else {
        if ((int)strlen(e) >= pmax)
            return 0;
        strcpy(path, e);
    }
    return 1;
}

void uk_plain(const char *md, char *out, int max)
{
    int n = 0, line_start = 0;
    const char *p = md;
    if (max <= 0)
        return;
    while (*p) {
        int bol = p == md || p[-1] == '\n';
        if (bol) {
            line_start = n;
            while (*p == '#')
                p++;
            if (p != md && p[-1] == '#' && *p == ' ')
                p++;
            if (*p == '*' && p[1] == ' ') {
                if (n < max - 2) {
                    out[n++] = '-';
                    out[n++] = ' ';
                }
                p += 2;
                continue;
            }
        }
        if (*p == '*' && p[1] == '*') {
            p += 2;
            continue;
        }
        if (*p == '`' || *p == '\r') {
            p++;
            continue;
        }
        if (*p == '[') {
            const char *close = strchr(p, ']');
            if (close && close[1] == '(' && strchr(close, ')')) {
                int k = (int)(close - p - 1);
                if (n + k >= max - 1)
                    break;
                memcpy(out + n, p + 1, (size_t)k);
                n += k;
                p = strchr(close, ')') + 1;
                continue;
            }
        }
        if (*p == '\n' && n > 1 && out[n - 1] == '\n' && out[n - 2] == '\n') {
            p++;
            continue;
        }
        if (n >= max - 1) {
            n = line_start;
            break;
        }
        out[n++] = *p++;
    }
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == ' '))
        n--;
    out[n] = 0;
}

/* ---------------------------------------------------------------- a project */

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t')
        s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
        *--e = 0;
    if (e - s >= 2 && ((*s == '"' && e[-1] == '"') || (*s == '\'' && e[-1] == '\''))) {
        e[-1] = 0;
        s++;
    }
    return s;
}

static int key_is(const char *k, const char *want)
{
    while (*k && *want && lower((unsigned char)*k) == *want) {
        k++;
        want++;
    }
    return !*k && !*want;
}

int uk_project_parse(char *text, struct UkProject *p, int *bad)
{
    char *line = text, *next;
    int n = 0, lineno = 0;
    memset(p, 0, sizeof(*p));
    p->https = 1;
    if (bad)
        *bad = 0;
    for (; line && *line; line = next) {
        char *eq, *k, *v;
        lineno++;
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        k = trim(line);
        if (!*k || *k == '#' || *k == ';')
            continue;
        if (!(eq = strchr(k, '='))) {
            if (bad)
                *bad = lineno;
            return -1;
        }
        *eq = 0;
        k = trim(k);
        v = trim(eq + 1);
        if (key_is(k, "name"))
            p->name = v;
        else if (key_is(k, "version"))
            p->version = v;
        else if (key_is(k, "github"))
            p->github = v;
        else if (key_is(k, "asset"))
            p->asset = v;
        else if (key_is(k, "aminet"))
            p->aminet = v;
        else if (key_is(k, "installer"))
            p->installer = v;
        else if (key_is(k, "where_var"))
            p->where_var = v;
        else if (key_is(k, "drawer"))
            p->drawer = v;
        else if (key_is(k, "dest"))
            p->dest = v;
        else if (key_is(k, "keep"))
            p->keep = v;
        else if (key_is(k, "certs"))
            p->certs = v;
        else if (key_is(k, "proxy"))
            p->proxy = v;
        else if (key_is(k, "https"))
            p->https = !(lower((unsigned char)*v) == 'n' || *v == '0' ||
                         (lower((unsigned char)v[0]) == 'o' && lower((unsigned char)v[1]) == 'f'));
        else if (key_is(k, "install")) {
            int c = lower((unsigned char)*v);
            p->install = c == 'i' ? UK_INSTALLER : c == 'u' ? UK_UNPACK : UK_NOTIFY;
        } else {
            if (bad)
                *bad = lineno;
            return -1;
        }
        n++;
    }
    return n;
}
