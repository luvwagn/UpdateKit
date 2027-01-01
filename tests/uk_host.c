/* UpdateKit's plain C part, tested on the host: make test */
#include "updatekit.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char gh[] =
    "{\"url\":\"https://api.github.com/repos/luvwagn/Ambiance/releases/1\",\"tag_name\":\"v1.0.1\","
    "\"published_at\":\"2027-01-15T21:03:12Z\",\"assets\":["
    "{\"name\":\"AmbianceMC.lha\",\"browser_download_url\":"
    "\"https://github.com/luvwagn/Ambiance/releases/download/v1.0.1/AmbianceMC.lha\"},"
    "{\"name\":\"ambiance-1.0.1.lha\",\"browser_download_url\":"
    "\"https://github.com/luvwagn/Ambiance/releases/download/v1.0.1/ambiance-1.0.1.lha\"}],"
    "\"body\":\"Ambiance 1.0.1 fixes things.\\r\\n\\r\\n## Fixed\\r\\n- **FLAC** with an ID3v2 "
    "tag plays.\\r\\n- See [the issue](https://github.com/x/y/issues/36) \\u2014 `flac_io`.\\r\\n"
    "* Caf\\u00e9 \\\"quoted\\\"\"}";

static const char readme[] =
    "Short:        Media centre: music, pictures, video\n"
    "Author:       Brian King\n"
    "Type:         mus/play\n"
    "Version:      1.0.0\n"
    "Architecture: m68k-amigaos >= 3.0.0\n"
    "\n"
    "Version: 9.9.9 (in the text: not the header's)\n";

/* ---- proxies: a fake environment, a fake connection */
struct FakeEnv { const char *names[8], *values[8]; };
static int fake_get(void *u, const char *name, char *buf, int max)
{
    struct FakeEnv *e = u;
    int i;
    for (i = 0; i < 8 && e->names[i]; i++)
        if (!strcmp(e->names[i], name)) {
            snprintf(buf, max, "%s", e->values[i]);
            return (int)strlen(buf);
        }
    return -1;
}

struct FakeIo { unsigned char sent[1024]; int nsent; const unsigned char *reply; int nreply, pos; };
static int fake_send(void *io, void *b, int n)
{
    struct FakeIo *f = io;
    if (f->nsent + n > (int)sizeof(f->sent))
        return -1;
    memcpy(f->sent + f->nsent, b, n);
    f->nsent += n;
    return n;
}
static int fake_recv(void *io, void *b, int n)
{
    struct FakeIo *f = io;
    if (f->pos >= f->nreply)
        return 0;
    if (n > 3)
        n = 3;                              /* (a little at a time, as a network gives it) */
    if (n > f->nreply - f->pos)
        n = f->nreply - f->pos;
    memcpy(b, f->reply + f->pos, n);
    f->pos += n;
    return n;
}
static void fake_io(struct FakeIo *f, const void *reply, int n)
{
    memset(f, 0, sizeof(*f));
    f->reply = reply;
    f->nreply = n;
}

static void proxy_tests(void)
{
    struct UkProxy px;
    struct FakeIo io;
    char why[120], out[300];

    /* addresses */
    CHECK(uk_proxy_parse("http://proxy.example:3128", &px) && px.kind == UK_PROXY_HTTP &&
          !strcmp(px.host, "proxy.example") && px.port == 3128 && !px.user[0]);
    CHECK(uk_proxy_parse("proxy.example:3128/", &px) && px.kind == UK_PROXY_HTTP && px.port == 3128);
    CHECK(uk_proxy_parse("http://10.0.0.1", &px) && px.port == 1080);
    CHECK(uk_proxy_parse("socks5h://me:p%40ss@gw:9050", &px) && px.kind == UK_PROXY_SOCKS5 &&
          !strcmp(px.user, "me") && !strcmp(px.pass, "p@ss") && !strcmp(px.host, "gw") && px.port == 9050);
    CHECK(uk_proxy_parse("socks5://a:b@c@gw:1", &px) && !strcmp(px.user, "a") && !strcmp(px.pass, "b@c"));
    CHECK(uk_proxy_parse("SOCKS4A://gw", &px) && px.kind == UK_PROXY_SOCKS4 && px.port == 1080);
    CHECK(uk_proxy_parse("socks://gw:1081", &px) && px.kind == UK_PROXY_SOCKS5);
    CHECK(uk_proxy_parse("none", &px) && !px.kind);
    CHECK(uk_proxy_parse("", &px) && !px.kind);
    CHECK(!uk_proxy_parse("https://gw:443", &px));
    CHECK(!uk_proxy_parse("http://gw:99999", &px));
    CHECK(!uk_proxy_parse("http://:8080", &px));

    /* at home: direct */
    CHECK(uk_proxy_local("localhost") && uk_proxy_local("127.0.0.1") && uk_proxy_local("192.168.1.20"));
    CHECK(uk_proxy_local("10.1.2.3") && uk_proxy_local("172.16.0.1") && uk_proxy_local("172.31.255.1"));
    CHECK(!uk_proxy_local("172.32.0.1") && !uk_proxy_local("8.8.8.8") && !uk_proxy_local("192.169.0.1"));
    CHECK(uk_proxy_local("169.254.3.4") && uk_proxy_local("nas") && uk_proxy_local("jellyfin.local"));
    CHECK(uk_proxy_local("plex.LAN") && uk_proxy_local("x.home.arpa") && !uk_proxy_local("github.com"));
    CHECK(!uk_proxy_local("mylan") == 0);      /* no dot: at home */
    CHECK(!uk_proxy_local("evil.lan.example.com"));

    /* which one, by the variables */
    {
        struct FakeEnv e = {{"https_proxy", "http_proxy", "no_proxy"},
                            {"socks5h://gw:1080", "http://web:3128", "example.org, .corp.net 100.64.0.0/10 nope:80"}};
        struct FakeEnv all = {{"ALL_PROXY", "NO_PROXY"}, {"gw:8080", "*"}};
        struct FakeEnv upper = {{"HTTPS_PROXY"}, {"http://up:1"}};
        CHECK(uk_proxy_pick(NULL, fake_get, &e, 1, "api.github.com", &px) && px.kind == UK_PROXY_SOCKS5);
        CHECK(uk_proxy_pick(NULL, fake_get, &e, 0, "aminet.net", &px) && px.kind == UK_PROXY_HTTP &&
              !strcmp(px.host, "web"));
        CHECK(!uk_proxy_pick(NULL, fake_get, &e, 1, "192.168.1.5", &px) && !px.kind);
        CHECK(!uk_proxy_pick(NULL, fake_get, &e, 1, "example.org", &px));
        CHECK(!uk_proxy_pick(NULL, fake_get, &e, 1, "www.example.org", &px));
        CHECK(uk_proxy_pick(NULL, fake_get, &e, 1, "badexample.org", &px));
        CHECK(!uk_proxy_pick(NULL, fake_get, &e, 1, "srv.corp.net", &px));
        CHECK(!uk_proxy_pick(NULL, fake_get, &e, 0, "100.100.1.1", &px));
        CHECK(uk_proxy_pick(NULL, fake_get, &e, 0, "100.128.1.1", &px));
        CHECK(!uk_proxy_pick(NULL, fake_get, &e, 0, "nope", &px));
        CHECK(!uk_proxy_pick("none", fake_get, &e, 1, "api.github.com", &px));
        CHECK(uk_proxy_pick("socks4a://mine:1", fake_get, &e, 1, "api.github.com", &px) &&
              px.kind == UK_PROXY_SOCKS4);
        CHECK(uk_proxy_pick("", fake_get, &e, 1, "api.github.com", &px) && px.kind == UK_PROXY_SOCKS5);
        CHECK(!uk_proxy_pick(NULL, fake_get, &all, 1, "api.github.com", &px));
        CHECK(uk_proxy_pick(NULL, fake_get, &upper, 1, "api.github.com", &px) && px.port == 1);
        CHECK(!uk_proxy_pick(NULL, fake_get, &upper, 0, "aminet.net", &px));
        CHECK(!uk_proxy_pick(NULL, NULL, NULL, 1, "api.github.com", &px));
    }

    /* the name, for logs: no password */
    uk_proxy_parse("socks5://me:secret@gw:9050", &px);
    uk_proxy_name(&px, out, sizeof(out));
    CHECK(!strcmp(out, "socks5 gw:9050") && !strstr(out, "secret"));

    /* plain HTTP through an HTTP proxy: the whole address, and its login */
    uk_proxy_parse("http://Aladdin:open%20sesame@web:3128", &px);
    CHECK(uk_proxy_auth(&px, out, sizeof(out)) &&
          !strcmp(out, "Proxy-Authorization: Basic QWxhZGRpbjpvcGVuIHNlc2FtZQ==\r\n"));
    CHECK(uk_proxy_request_line(&px, 0, "aminet.net", 80, "/mus/play/x.readme", out, sizeof(out)) &&
          !strcmp(out, "http://aminet.net/mus/play/x.readme"));
    CHECK(uk_proxy_request_line(&px, 0, "h", 8096, "/a", out, sizeof(out)) && !strcmp(out, "http://h:8096/a"));
    CHECK(uk_proxy_request_line(&px, 1, "h", 443, "/a", out, sizeof(out)) && !strcmp(out, "/a"));
    CHECK(UK_PROXY_FORWARDS(&px, 0) && !UK_PROXY_FORWARDS(&px, 1));

    /* HTTP CONNECT */
    {
        static const char ok[] = "HTTP/1.1 200 Connection established\r\nVia: x\r\n\r\n\x16\x03";
        static const char auth[] = "HTTP/1.0 407 Proxy Authentication Required\r\n\r\n";
        uk_proxy_parse("http://u:p@web:3128", &px);
        fake_io(&io, ok, (int)sizeof(ok) - 1);
        CHECK(uk_proxy_tunnel(&px, "api.github.com", 443, fake_send, fake_recv, &io, why, sizeof(why)));
        io.sent[io.nsent] = 0;
        CHECK(!strncmp((char *)io.sent, "CONNECT api.github.com:443 HTTP/1.1\r\nHost: api.github.com:443\r\n"
                                        "Proxy-Authorization: Basic dTpw\r\n", 96));
        CHECK(io.pos == io.nreply - 2);    /* the server's bytes left for TLS */
        fake_io(&io, auth, (int)sizeof(auth) - 1);
        CHECK(!uk_proxy_tunnel(&px, "api.github.com", 443, fake_send, fake_recv, &io, why, sizeof(why)) &&
              strstr(why, "name and password"));
        fake_io(&io, "SSH-2.0\r\n\r\n", 11);
        CHECK(!uk_proxy_tunnel(&px, "x", 443, fake_send, fake_recv, &io, why, sizeof(why)) && strstr(why, "not HTTP"));
        fake_io(&io, "HTTP/1.1 403 Forbidden\r\n\r\n", 28);
        CHECK(!uk_proxy_tunnel(&px, "x", 443, fake_send, fake_recv, &io, why, sizeof(why)) && strstr(why, "(403)"));
        fake_io(&io, "HTTP/1.1 200 OK\r\n", 17);
        CHECK(!uk_proxy_tunnel(&px, "x", 443, fake_send, fake_recv, &io, why, sizeof(why)) && strstr(why, "closed"));
    }

    /* SOCKS5, with a login, by name */
    {
        static const unsigned char r[] = {5, 2, 1, 0, 5, 0, 0, 1, 10, 0, 0, 1, 0x1F, 0x90, 0x16};
        static const unsigned char want[] = {5, 2, 0, 2, 1, 2, 'm', 'e', 2, 'p', 'w',
                                             5, 1, 0, 3, 14, 'a', 'p', 'i', '.', 'g', 'i', 't', 'h', 'u', 'b',
                                             '.', 'c', 'o', 'm', 1, 0xBB};
        static const unsigned char nolog[] = {5, 0, 5, 0, 0, 3, 4, 'a', 'b', 'c', 'd', 0, 80};
        static const unsigned char refused[] = {5, 0, 5, 5, 0, 1, 0, 0, 0, 0, 0, 0};
        static const unsigned char wants[] = {5, 0xFF};
        uk_proxy_parse("socks5h://me:pw@gw", &px);
        fake_io(&io, r, (int)sizeof(r));
        CHECK(uk_proxy_tunnel(&px, "api.github.com", 443, fake_send, fake_recv, &io, why, sizeof(why)));
        CHECK(io.nsent == (int)sizeof(want) && !memcmp(io.sent, want, sizeof(want)));
        CHECK(io.pos == io.nreply - 1);
        uk_proxy_parse("socks5://gw", &px);
        fake_io(&io, nolog, (int)sizeof(nolog));
        CHECK(uk_proxy_tunnel(&px, "1.2.3.4", 80, fake_send, fake_recv, &io, why, sizeof(why)));
        CHECK(io.nsent == 3 + 10 && io.sent[1] == 1 && io.sent[6] == 1 && io.sent[7] == 1 && io.sent[10] == 4);
        CHECK(io.pos == io.nreply);
        fake_io(&io, refused, (int)sizeof(refused));
        CHECK(!uk_proxy_tunnel(&px, "x.org", 80, fake_send, fake_recv, &io, why, sizeof(why)) &&
              strstr(why, "server refused"));
        fake_io(&io, wants, (int)sizeof(wants));
        CHECK(!uk_proxy_tunnel(&px, "x.org", 80, fake_send, fake_recv, &io, why, sizeof(why)) &&
              strstr(why, "wants a name"));
    }

    /* SOCKS4a */
    {
        static const unsigned char r[] = {0, 0x5A, 0, 0, 0, 0, 0, 0};
        static const unsigned char no[] = {0, 0x5B, 0, 0, 0, 0, 0, 0};
        static const unsigned char want[] = {4, 1, 0, 80, 0, 0, 0, 1, 'u', 0, 'a', 'm', 'i', 'n', 'e', 't', '.',
                                             'n', 'e', 't', 0};
        uk_proxy_parse("socks4a://u@gw", &px);
        fake_io(&io, r, (int)sizeof(r));
        CHECK(uk_proxy_tunnel(&px, "aminet.net", 80, fake_send, fake_recv, &io, why, sizeof(why)));
        CHECK(io.nsent == (int)sizeof(want) && !memcmp(io.sent, want, sizeof(want)));
        fake_io(&io, no, (int)sizeof(no));
        CHECK(!uk_proxy_tunnel(&px, "aminet.net", 80, fake_send, fake_recv, &io, why, sizeof(why)) &&
              strstr(why, "refused"));
    }

    /* none: nothing sent, open */
    memset(&px, 0, sizeof(px));
    fake_io(&io, "", 0);
    CHECK(uk_proxy_tunnel(&px, "x", 1, fake_send, fake_recv, &io, why, sizeof(why)) && !io.nsent);
}

int main(void)
{
    struct UkRelease r;
    struct UkProject p;
    char host[80], path[200];
    int tls, port, bad;

    /* versions */
    CHECK(uk_vercmp("1.0.0", "1.0.0") == 0);
    CHECK(uk_vercmp("v1.0.1", "1.0.0") > 0);
    CHECK(uk_vercmp("1.0.0", "1.0.1") < 0);
    CHECK(uk_vercmp("1.0.0-3-gabcdef-dirty", "1.0.0") == 0);
    CHECK(uk_vercmp("1.1.0-beta1", "1.1.0") < 0);
    CHECK(uk_vercmp("1.1.0-rc2", "1.0.9") > 0);
    CHECK(uk_vercmp("0.9.10", "0.9.9") > 0);
    CHECK(uk_vercmp("1.0", "1.0.0") == 0);
    CHECK(uk_vercmp("0.3.0", "0.2") > 0);

    /* patterns */
    CHECK(uk_match("ambiance-#?.lha", "ambiance-1.0.1.lha"));
    CHECK(uk_match("Ambiance-*.LHA", "ambiance-1.0.1.lha"));
    CHECK(!uk_match("ambiance-#?.lha", "AmbianceMC.lha"));
    CHECK(uk_match("dosbox-x-aar-?.?.?.lha", "dosbox-x-aar-0.3.0.lha"));
    CHECK(uk_match("dosbox-x.conf", "DOSBox-X.conf"));
    CHECK(!uk_match("#?.conf", "c/x.conf"));           /* a run stops at a drawer */
    CHECK(uk_match("c/#?", "c/games/doom/doom.exe"));  /* a drawer's all, at any depth */
    CHECK(uk_match("c/#?", "C/autoexec.bat"));
    CHECK(!uk_match("c/#?", "c"));
    CHECK(!uk_match("c/#?", "cd/x"));
    CHECK(uk_match("#?.img", "win98.img"));
    CHECK(uk_match("disks/#?/#?", "disks/a/b"));
    CHECK(uk_match_any("dosbox-x.conf; c/#? ;#?.img", "c/x"));
    CHECK(uk_match_any("dosbox-x.conf;c/#?;#?.img", "win98.IMG"));
    CHECK(!uk_match_any("dosbox-x.conf;c/#?;#?.img", "dosbox-x-aar"));
    CHECK(!uk_match_any(NULL, "x"));

    /* GitHub */
    CHECK(uk_from_github(gh, "ambiance-#?.lha", &r));
    CHECK(!strcmp(r.version, "1.0.1") && !strcmp(r.date, "2027-01-15") && !strcmp(r.from, "GitHub"));
    CHECK(!strcmp(r.url, "https://github.com/luvwagn/Ambiance/releases/download/v1.0.1/ambiance-1.0.1.lha"));
    CHECK(strstr(r.notes, "Ambiance 1.0.1 fixes things.\n\nFixed\n- FLAC with an ID3v2 tag plays.") == r.notes);
    CHECK(strstr(r.notes, "- See the issue - flac_io.") != NULL);
    CHECK(strstr(r.notes, "- Caf\xe9 \"quoted\"") != NULL);
    CHECK(uk_from_github(gh, NULL, &r) && strstr(r.url, "/AmbianceMC.lha"));     /* the first .lha */
    CHECK(uk_from_github(gh, "nothing-#?.lha", &r) && !r.url[0]);
    CHECK(!uk_from_github("{\"message\":\"Not Found\"}", NULL, &r));

    /* Aminet */
    CHECK(uk_from_aminet(readme, "mus/play/AmbianceMC", &r));
    CHECK(!strcmp(r.version, "1.0.0") && !strcmp(r.url, "http://aminet.net/mus/play/AmbianceMC.lha"));
    CHECK(!uk_from_aminet("<html>404</html>\n", "x/y/z", &r));

    /* URLs */
    CHECK(uk_split_url("https://github.com/a/b", &tls, host, sizeof(host), &port, path, sizeof(path)) &&
          tls && !port && !strcmp(host, "github.com") && !strcmp(path, "/a/b"));
    CHECK(uk_split_url("http://aminet.net:8080", &tls, host, sizeof(host), &port, path, sizeof(path)) &&
          !tls && port == 8080 && !strcmp(path, "/"));
    CHECK(!uk_split_url("ftp://x/y", &tls, host, sizeof(host), &port, path, sizeof(path)));

    /* a project's description */
    {
        char text[] = "# DOSBox-X for AAR\n"
                      "name = DOSBox-X\n"
                      "version = 0.3.0\r\n"
                      "github = luvwagn/aar-dosbox-x\n"
                      "asset = dosbox-x-aar-#?.lha\n"
                      "install = unpack\n"
                      "drawer = DOSBox-X\n"
                      "keep = \"dosbox-x.conf;c/#?;#?.img\"\n"
                      "https = no\n";
        CHECK(uk_project_parse(text, &p, &bad) == 8);
        CHECK(!strcmp(p.name, "DOSBox-X") && !strcmp(p.version, "0.3.0") && p.install == UK_UNPACK);
        CHECK(!strcmp(p.keep, "dosbox-x.conf;c/#?;#?.img") && !p.https && !strcmp(p.drawer, "DOSBox-X"));
    }
    {
        char text[] = "name = X\nnonsense\n";
        CHECK(uk_project_parse(text, &p, &bad) == -1 && bad == 2);
    }
    {
        char text[] = "install = Installer\ninstaller = Install-Ambiance\n";
        CHECK(uk_project_parse(text, &p, &bad) == 2 && p.install == UK_INSTALLER && p.https == 1);
    }

    {
        char out[40];
        uk_plain("one line here\nsecond line is long enough\nthird", out, sizeof(out));
        CHECK(!strcmp(out, "one line here"));
    }

    proxy_tests();

    if (fails)
        printf("%d failed\n", fails);
    else
        printf("UpdateKit: all passed\n");
    return fails != 0;
}
