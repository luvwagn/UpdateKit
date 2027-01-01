/*
 * UpdateKit - a check (GitHub, else Aminet) and the download
 * Copyright (c) 2026 Brian King. MIT licence.
 */
#include "uk_priv.h"

#include <string.h>
#include <stdio.h>
#include <proto/exec.h>
#include <proto/dos.h>

#define GITHUB_API "https://api.github.com/repos/"
#define AMINET     "http://aminet.net/"

static int newer(const struct UkProject *p, const struct UkRelease *r)
{
    return r->version[0] && uk_vercmp(r->version, p->version ? p->version : "0") > 0;
}

/* AmiSSL there to be opened (for a check: GitHub's API is HTTPS only) */
static int amissl_there(void)
{
    struct Library *m = OpenLibrary((CONST_STRPTR)"amisslmaster.library", 4);
    if (m)
        CloseLibrary(m);
    return m != NULL;
}

int uk_check(const struct UkProject *p, const struct UkHooks *h, struct UkRelease *r,
             char *why, int wmax)
{
    char url[300], m[200], gwhy[120];
    char *body = NULL;
    unsigned long len = 0;
    int st;
    const struct UkHooks *was = uk_hooks;
    uk_hooks = h;
    memset(r, 0, sizeof(*r));
    why[0] = gwhy[0] = 0;
    if (p->github && p->github[0] && p->https && amissl_there()) {
        sprintf(url, GITHUB_API "%.120s/releases/latest", p->github);
        uk_log("update: asking", url);
        st = uk_get(p, h, url, &body, &len, 256UL << 10, NULL, gwhy, sizeof(gwhy));
        if (st == 200 && body && uk_from_github(body, p->asset, r)) {
            FreeVec(body);
            sprintf(m, "GitHub: %.30s (%.12s), this is %.30s", r->version, r->date[0] ? r->date : "-",
                    p->version ? p->version : "?");
            uk_log("update: newest", m);
            uk_hooks = was;
            return newer(p, r) ? UK_NEWER : UK_NONE;
        }
        if (body)
            FreeVec(body);
        body = NULL;
        if (st == 404)
            uk_copy(gwhy, "GitHub has no release of it (a private repository?)", sizeof(gwhy));
        else if (st == 200)
            uk_copy(gwhy, "GitHub's answer could not be read", sizeof(gwhy));
        uk_log("update: GitHub", gwhy);
    }
    if (p->aminet && p->aminet[0]) {
        sprintf(url, AMINET "%.200s.readme", p->aminet);
        uk_log("update: asking", url);
        st = uk_get(p, h, url, &body, &len, 64UL << 10, NULL, why, wmax);
        if (st == 200 && body && uk_from_aminet(body, p->aminet, r)) {
            FreeVec(body);
            sprintf(m, "Aminet: %.30s, this is %.30s", r->version, p->version ? p->version : "?");
            uk_log("update: newest", m);
            uk_hooks = was;
            return newer(p, r) ? UK_NEWER : UK_NONE;
        }
        if (body)
            FreeVec(body);
        if (st == 200)
            uk_copy(why, "Aminet's readme has no Version line", wmax);
        else if (st == 404)
            uk_copy(why, "Aminet has no such package", wmax);
    } else if (gwhy[0]) {
        uk_copy(why, gwhy, wmax);
    } else if (!(p->github && p->github[0])) {
        uk_copy(why, "nowhere to ask: no GitHub repository or Aminet place", wmax);
    } else {
        uk_copy(why, p->https ? "GitHub needs HTTPS: AmiSSL is not installed" : "HTTPS is off", wmax);
    }
    uk_hooks = was;
    return UK_FAILED;
}

int uk_download(const struct UkProject *p, const struct UkHooks *h, const struct UkRelease *r,
                const char *file, char *why, int wmax)
{
    unsigned long len = 0;
    char m[120];
    int st;
    const struct UkHooks *was = uk_hooks;
    why[0] = 0;
    if (!r->url[0]) {
        uk_copy(why, "the release has no archive to download", wmax);
        return UK_FAILED;
    }
    uk_hooks = h;
    DeleteFile((CONST_STRPTR)file);
    st = uk_get(p, h, r->url, NULL, &len, 0, file, why, wmax);
    if (st == 200) {
        sprintf(m, "%lu bytes into %.80s", len, file);
        uk_log("update: downloaded", m);
    }
    uk_hooks = was;
    return st == 200 ? UK_OK : UK_FAILED;
}
