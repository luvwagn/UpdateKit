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

    if (fails)
        printf("%d failed\n", fails);
    else
        printf("UpdateKit: all passed\n");
    return fails != 0;
}
