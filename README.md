# UpdateKit

Update checks and installs for Amiga programs released as LhA archives on GitHub or Aminet.

A program describes itself once: where its releases are, what its archive is called, and how it is installed. UpdateKit then does the following:

1. **Checks** GitHub's newest release over HTTPS when AmiSSL is installed, and otherwise reads the program's Aminet readme over plain HTTP.
2. **Compares** that release's version with the one that is running.
3. **Downloads** the archive into T:, following redirects. This includes GitHub's signed download addresses.
4. **Unpacks** it with xadmaster.library, or with LhA in C: when xadmaster isn't there.
5. **Installs** it in one of two ways:
   - **Installer:** runs the archive's Installer script after the program has quit. An ENV: variable tells the script where the program is now.
   - **Unpack over:** copies the archive's files over the program's drawer. The user's own files, such as settings and disk images, are left alone, and so are existing icons.

UpdateKit sends nothing about the Amiga, only the requests themselves. It needs AmigaOS 3.x and a TCP/IP stack. AmiSSL 5 or 6 is needed only for GitHub.

## Using it

There are two ways.

**As a library.** Add UpdateKit as a git submodule, link `build/libupdatekit.a` (or build `updatekit.mk`'s sources yourself), and call it from your program's own UI:

```c
#include "updatekit.h"

struct UkProject p = {
    .name = "Ambiance", .version = "1.0.0",
    .github = "luvwagn/Ambiance", .asset = "ambiance-#?.lha",
    .aminet = "mus/play/AmbianceMC",
    .install = UK_INSTALLER, .installer = "Install-Ambiance",
    .where_var = "Ambiance/InstallWhere", .https = 1,
};
struct UkRelease r;
char why[200];

if (uk_check(&p, NULL, &r, why, sizeof(why)) == UK_NEWER) {
    /* r.version is out: r.notes says what is new */
    uk_download(&p, NULL, &r, "T:Ambiance-update.lha", why, sizeof(why));
    uk_unpack("T:Ambiance-update.lha", "T:Ambiance-update", NULL, why, sizeof(why));
    uk_install(&p, "T:Ambiance-update", "T:Ambiance-update.script", NULL, NULL, NULL, why, sizeof(why));
    /* ...quit, and as the last thing: uk_run_at_exit("T:Ambiance-update.script") */
}
```

Every call waits until its work is done. Through `struct UkHooks` it reports progress, asks whether to go on (so the user can stop it), and writes to your log. A program with an event loop to keep alive should run these calls in a process of its own. See `include/updatekit.h`.

**As a command.** Ship `UKUpdate` with a project file (see `examples/`):

```
UKUpdate PROJECT=PROGDIR:DOSBox-X.update            ; is a newer one out?
UKUpdate PROJECT=PROGDIR:DOSBox-X.update INSTALL    ; download and install it (asks first)
```

Its first output line is meant for a program to read: `newer 1.0.1 2027-01-15 GitHub`, `newest ...` or `failed <why>`. Its return code is 0 when up to date, 5 when a newer release is out, and 10 when it failed.

A project file's keys are `name`, `version`, `github`, `asset`, `aminet`, `install` (`installer`, `unpack` or `notify`), `installer`, `where_var`, `drawer`, `dest`, `keep`, `certs`, `https` and `proxy`. See `docs/INTEGRATION.md`.

## Things to know

- **GitHub's releases must be public.** A private repository's releases can't be seen without signing in, and UpdateKit does not sign in. Only published releases count, not drafts: `releases/latest` never returns a pre-release.
- **Name the archive clearly.** Give each release's archive a name the `asset` pattern can match, such as `program-<version>.lha`.
- **Aminet can lag.** A new upload may wait days before it reaches its place. Prefer GitHub, and treat Aminet as the fallback for Amigas without AmiSSL.
- **Proxies.** UpdateKit finds a proxy the way curl and wget do, from the ENV: variables `https_proxy`, `http_proxy` and `all_proxy` (in lower or upper case). A project can set its own with `proxy = …`, or `proxy = none` to never use one.
  - **Kinds:** HTTP proxies (`http://host:3128`, or just `host:3128`) and SOCKS (`socks5h://`, `socks5://`, `socks4a://`, `socks4://`). A name and password can go in front, as in `socks5h://me:secret@host:1080`; write `%40` for an `@` in the password.
  - **How:** HTTPS goes through the proxy in a tunnel and stays encrypted to the server. Plain HTTP (Aminet) is sent to an HTTP proxy as a request with the whole address.
  - **What skips the proxy:** local addresses never use one. These are `localhost`, 10.x, 172.16–31.x, 192.168.x, 169.254.x, names without a dot, and names ending `.local`, `.lan`, `.home`, `.home.arpa`, `.internal` or `.localdomain`. `no_proxy` adds others: names (which match their subdomains too), addresses, ranges such as `100.64.0.0/10`, or `*` for everything.
  - **Privacy:** the proxy's name and password are never logged.
- **Certificates.** HTTPS checks the server's certificate against the project's `certs` file (PEM), or against AmiSSL's own (`AmiSSL:Certs`). Because an update is a program that will be run, a connection whose certificate can't be checked is refused.

## Building

You need `m68k-amigaos-gcc` (AmigaPorts), with the AmiSSL 5 SDK in its includes. AmiSSL 6's SDK headers are in `extras/amissl6` (Apache 2.0).

```
make          # build/libupdatekit.a and build/UKUpdate
make test     # the host test of the plain C part
make proxy-test  # the proxy code against real proxies (pip install pproxy; OpenSSH for SOCKS4a)
```

MIT licence. It began as Ambiance's update checker. Its TLS code is Ambiance's, for AmiSSL 5 and 6. PrismRTG's PrismUpdate showed the idea; none of its code is used.
