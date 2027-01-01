/*
 * UpdateKit - finds, downloads and installs a newer release of an Amiga
 * program: its GitHub releases (with AmiSSL), else its Aminet readme.
 * Copyright (c) 2026 Brian King. MIT licence (LICENSE).
 *
 * For AmigaOS 3.x on any 680x0, from GCC (m68k-amigaos). The program using
 * it describes itself once (struct UkProject, or a text file read with
 * uk_project_load), then:
 *
 *   uk_check     asks GitHub (or Aminet) for the newest release, compares
 *   uk_download  fetches its archive into a file (T:)
 *   uk_unpack    unpacks it (xadmaster.library, else C:LhA)
 *   uk_install   installs what was unpacked: runs the archive's Installer
 *                script (UK_INSTALLER, after the program has quit:
 *                uk_run_at_exit), or copies it over the program's drawer
 *                keeping the user's own files (UK_UNPACK)
 *
 * All calls wait for their work (the caller's process), calling back to
 * say how far it is and to ask whether to go on (struct UkHooks). A
 * program with an event loop to keep alive calls them from a process of
 * its own, or in its hooks' idle. Nothing about the Amiga is sent: only
 * the requests themselves.
 *
 * The parts without network or Amiga calls (versions, GitHub's JSON,
 * Aminet's readme, patterns) are plain C, tested on the host
 * (tests/uk_host.c), and can be used alone by a program with network code
 * of its own.
 */
#ifndef UPDATEKIT_H
#define UPDATEKIT_H

#define UK_VERSION_STRING "1.0"

/* How a release is installed */
enum {
    UK_NOTIFY = 0,              /* only said: no download offered */
    UK_INSTALLER,               /* the archive's Installer script (Install-<name>) */
    UK_UNPACK                   /* the archive's files over the program's drawer */
};

/* Results */
enum {
    UK_FAILED = -1,             /* why given */
    UK_NONE = 0,                /* nothing newer / nothing done */
    UK_NEWER = 1,               /* a newer release (uk_check) */
    UK_OK = 1                   /* done */
};

struct UkProject {
    const char *name;           /* "Ambiance": in messages and the User-Agent */
    const char *version;        /* the running one's: "1.0.0" (a build after a tag counts as it) */
    const char *github;         /* "owner/repo" (a public repo's releases), NULL none */
    const char *asset;          /* the release archive's name: a pattern ("ambiance-#?.lha",
                                 * "*.lha"), NULL the first .lha */
    const char *aminet;         /* its Aminet place: "mus/play/AmbianceMC", NULL none */
    int install;                /* UK_NOTIFY, UK_INSTALLER, UK_UNPACK */
    const char *installer;      /* UK_INSTALLER: the script in the archive ("Install-Ambiance";
                                 * looked for at its top and one drawer down) */
    const char *where_var;      /* UK_INSTALLER: an ENV: variable set to where the program is now
                                 * (its drawer's parent) for the script to offer, NULL none */
    const char *drawer;         /* UK_UNPACK: the archive's drawer that holds the program's files
                                 * ("DOSBox-X"), NULL or "" the archive's top */
    const char *dest;           /* UK_UNPACK: where they go, NULL the program's own drawer
                                 * (PROGDIR:) */
    const char *keep;           /* UK_UNPACK: the user's files, never replaced if there: patterns
                                 * under dest, ';' between ("dosbox-x.conf;c/#?;#?.img") */
    const char *certs;          /* root certificates (PEM) for HTTPS, NULL: AmiSSL:Certs */
    int https;                  /* 0: never HTTPS (Aminet only); else GitHub when AmiSSL opens */
    void *text;                 /* uk_project_load's file, its strings in it (uk_project_free) */
    const char *proxy;          /* the program's own proxy ("socks5h://host:1080", "none" never),
                                 * NULL or "": ENV:https_proxy, http_proxy, all_proxy, no_proxy */
};

/* A release found */
struct UkRelease {
    char version[32];           /* "1.0.1" */
    char date[12];              /* "2026-12-31", "" not known */
    char url[400];              /* its archive: https:// (GitHub) or http:// (Aminet) */
    char notes[1600];           /* its notes, plain text, "" none */
    char from[8];               /* "GitHub" or "Aminet" */
};

/* Called back while the work goes on; any may be NULL */
struct UkHooks {
    void *user;
    void (*progress)(void *user, unsigned long got, unsigned long size);   /* size 0: not known */
    int (*go_on)(void *user);   /* 0: stop now (returns UK_FAILED, why "stopped") */
    void (*log)(void *user, const char *what, const char *msg);
};

/* ---- versions, releases read (plain C) ---- */

/* < 0 a older than b, 0 the same, > 0 newer: "1.0.1", "v1.0.1",
 * "1.0.0-3-gabc-dirty" (a build after 1.0.0 counts as 1.0.0), "1.1.0-beta1"
 * (before 1.1.0). */
int uk_vercmp(const char *a, const char *b);

/* GitHub's /releases/latest answer (JSON) read: tag, date, notes, and the
 * archive among its assets matching asset (NULL: the first .lha). 0: no
 * tag_name in it. */
int uk_from_github(const char *json, const char *asset, struct UkRelease *r);

/* Aminet's readme read (its "Version:"), the archive Aminet's own
 * (http://aminet.net/<place>.lha). 0: no Version line. */
int uk_from_aminet(const char *readme, const char *place, struct UkRelease *r);

/* A pattern matched, case ignored: '*' or "#?" any run, '?' one character,
 * '/' only by itself ("c/#?" is everything in the drawer c). */
int uk_match(const char *pattern, const char *name);

/* A name against a ';' list of patterns */
int uk_match_any(const char *patterns, const char *name);

/* An URL split: tls 1 for https, port 0 the scheme's. 0: not http(s). */
int uk_split_url(const char *url, int *tls, char *host, int hmax, int *port, char *path, int pmax);

/* Markdown (GitHub's notes) to plain text, at most max bytes (whole lines) */
void uk_plain(const char *md, char *out, int max);

/* ---- proxies (uk_proxy.c, plain C): HTTP and SOCKS 4a/5, found as curl
 * finds them (https_proxy, http_proxy, all_proxy, no_proxy; either case).
 * Local addresses never go through one (uk_proxy_local). */
#define UK_PROXY_NONE   0
#define UK_PROXY_HTTP   1       /* http://[user:pass@]host[:port], or host:port */
#define UK_PROXY_SOCKS4 2       /* socks4://, socks4a:// (the name sent to the proxy) */
#define UK_PROXY_SOCKS5 3       /* socks5://, socks5h://, socks:// (the name sent to the proxy) */

struct UkProxy {
    int kind;                   /* UK_PROXY_... */
    char host[128];
    int port;                   /* 1080 if not given, as curl has it */
    char user[64];              /* "" none; never logged */
    char pass[64];
};

/* A variable's value into buf (max bytes): its length, <= 0 not set. */
typedef int (*UkGetVar)(void *user, const char *name, char *buf, int max);
/* Send or receive up to n bytes: how many, <= 0 failed (timed out, stopped). */
typedef int (*UkIo)(void *io, void *buf, int n);

/* A proxy's address into px: 1 (px->kind UK_PROXY_NONE for "", "none",
 * "direct", "off"), 0 nonsense. */
int uk_proxy_parse(const char *spec, struct UkProxy *px);
/* The proxy for a request to host (tls: https): 1 one (px), 0 direct.
 * setting: the program's own ("none" for never), NULL or "" the variables
 * read by get. */
int uk_proxy_pick(const char *setting, UkGetVar get, void *user, int tls, const char *host,
                  struct UkProxy *px);
/* host is at home: localhost, a private address, a name without a dot,
 * .local, .lan, .home, .home.arpa, .internal, .localdomain */
int uk_proxy_local(const char *host);
/* "socks5 host:port", for messages and logs (never the name or password) */
int uk_proxy_name(const struct UkProxy *px, char *out, int max);
/* On a connection to the proxy: a tunnel to host:port (HTTP CONNECT, or
 * SOCKS). 1 open (the server's TLS may start), 0 failed (why). For a
 * plain HTTP request through an HTTP proxy, no tunnel: send the whole
 * address (uk_proxy_request_line) and uk_proxy_auth's header instead. */
int uk_proxy_tunnel(const struct UkProxy *px, const char *host, int port, UkIo send_fn, UkIo recv_fn,
                    void *io, char *why, int wmax);
/* "Proxy-Authorization: Basic ...\r\n" for an HTTP proxy with a name, else "" */
int uk_proxy_auth(const struct UkProxy *px, char *out, int max);
/* What follows GET: the path, or through an HTTP proxy (plain HTTP) the
 * whole address. 0 too long. */
int uk_proxy_request_line(const struct UkProxy *px, int tls, const char *host, int port,
                          const char *path, char *out, int max);
/* An HTTP proxy is sent plain HTTP requests (not tunnelled) */
#define UK_PROXY_FORWARDS(px, tls) ((px)->kind == UK_PROXY_HTTP && !(tls))

/* A project's description from text (key = value lines; '#' or ';'
 * comments): name, version, github, asset, aminet, install (notify,
 * installer, unpack), installer, where_var, drawer, dest, keep, certs,
 * https (yes, no). Its strings point into text, which must stay. The
 * number of keys read; -1 a line not understood (at *bad). */
int uk_project_parse(char *text, struct UkProject *p, int *bad);

/* ---- on the Amiga ---- */
#ifdef __amigaos__

/* The text file read (AllocVec'd: keep it while p is used; uk_project_free) */
int uk_project_load(const char *path, struct UkProject *p, char *why, int wmax);
void uk_project_free(struct UkProject *p);

/* A TCP/IP stack running, with an interface that has an address (-1 the
 * stack does not say: assumed). For a check the program makes by itself:
 * none tried without. */
int uk_net_up(void);

/* GitHub's newest release (with HTTPS), else Aminet's; compared with the
 * running version. UK_NEWER, UK_NONE (r filled all the same: what the
 * newest is), or UK_FAILED (why). */
int uk_check(const struct UkProject *p, const struct UkHooks *h, struct UkRelease *r,
             char *why, int wmax);

/* The release's archive into file. UK_OK or UK_FAILED. */
int uk_download(const struct UkProject *p, const struct UkHooks *h, const struct UkRelease *r,
                const char *file, char *why, int wmax);

/* An HTTP(S) GET: into memory (*body AllocVec'd, 0 after it; max bytes at
 * most) or, file set, into that file. Redirects followed. The status (200
 * ...), or UK_FAILED. */
int uk_get(const struct UkProject *p, const struct UkHooks *h, const char *url, char **body,
           unsigned long *len, unsigned long max, const char *file, char *why, int wmax);

/* How archives are unpacked here: 2 xadmaster.library, 1 C:LhA, 0 neither */
int uk_unpack_how(void);

/* An archive unpacked into dir (made, emptied first). UK_OK or UK_FAILED. */
int uk_unpack(const char *archive, const char *dir, const struct UkHooks *h, char *why, int wmax);

/* What was unpacked (dir) installed:
 *  UK_INSTALLER: the script is found, where_var set, and script (a file:
 *    "T:<name>-update.script") written to run Installer on it and clean up
 *    after; the program then quits and calls uk_run_at_exit(script).
 *  UK_UNPACK: the files copied over dest now, the keep patterns' left
 *    alone where they are there already; *copied, *kept counted.
 *    A program file in use (the running program's own) is copied over as
 *    well: AmigaOS loaded it already.
 * UK_OK or UK_FAILED. */
int uk_install(const struct UkProject *p, const char *dir, const char *script, const struct UkHooks *h,
               int *copied, int *kept, char *why, int wmax);

/* The script started, on its own, as the program's last act (its window
 * closed, its libraries too except dos.library). */
int uk_run_at_exit(const char *script);

/* Where this program is: its drawer's parent ("Work:" for Work:Ambiance) */
int uk_where(char *out, int max);

#endif /* __amigaos__ */

#endif /* UPDATEKIT_H */
