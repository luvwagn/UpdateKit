# Adding UpdateKit to a program

This is for a program's maintainer: a person, or a Claude session working on that program. Read the README first.

## 1. Publish releases UpdateKit can find

- **GitHub.** Use a public repository with published releases, tagged `v1.2.3` or `1.2.3`. Attach one LhA archive whose name a pattern can pick out, for example `myprog-1.2.3.lha` with the pattern `myprog-#?.lha`. UpdateKit reads `releases/latest`, which skips drafts and pre-releases.
- **Aminet (optional).** Upload under a fixed name. UpdateKit reads `http://aminet.net/<place>.readme` and its `Version:` line, where the place is, say, `util/misc/MyProg`. Aminet's copy can be days behind, so it is the fallback for Amigas without AmiSSL.
- **The version.** The version the program reports must be the release's number, as the tag has it. A build after a tag (`1.2.3-4-gabcdef`) counts as that tag.

## 2. Say how it installs

| The archive has | `install` | Also set |
|---|---|---|
| An Installer script (`Install-MyProg`) | `installer` | `installer`, and `where_var` if the script can read it |
| Only the program's drawer, unpacked by hand so far | `unpack` | `drawer` (its name in the archive), `keep` |
| Something else | `notify` | (UpdateKit only says a newer release is out) |

- **`keep`** lists the user's files, separated by `;`: settings, saves, disk images, drives. Each is a pattern under the program's drawer. `#?` or `*` is any run of characters within a name, and `?` is one character. A pattern ending in `/#?` takes everything in that drawer, at any depth. A kept file is never replaced when it is already there. A new one, such as a default settings file that didn't exist before, is copied. Existing icons (`.info`) are always kept.
- **`where_var`** (installer mode) is an ENV: variable that UpdateKit sets to where the program is now: its drawer's parent, such as `Work:`. Teach the Installer script to offer it:

  ```
  (set #here (getenv "MyProg/InstallWhere"))
  (if (<> #here "") (set @default-dest #here))
  ```

  This takes effect from the first release whose archive carries that script.
- **Unpack mode** copies into the program's drawer: `PROGDIR:`, or `dest`. It can copy over the running program's own file, because AmigaOS has already loaded it. Each file goes to a new name first and then replaces the old one, so an interrupted copy leaves the old file whole.

## 3. Call it

**A program with its own UI.** Link the library (`updatekit.mk`, or `make` for `build/libupdatekit.a`). Then:

1. `uk_check`: show `r.version`, `r.date` and `r.notes`.
2. When the user chooses to update: `uk_download` into T:, then `uk_unpack` into a drawer in T:.
3. `uk_install`:
   - **unpack mode:** done. Tell the user to restart the program.
   - **installer mode:** quit, then call `uk_run_at_exit(script)` as the very last thing.

Rules for a program's UI:

- **Don't check by yourself unless the user turned that on.** Check at most once a week, and only when `uk_net_up()` says there is a network. After a failed try, wait a day.
- **Keep the user's event loop alive.** Run the calls in a process of your own, or stop them through `UkHooks.go_on` (the user's Stop).
- **Say what happens before you quit to install.**
- **Proxies come for free** with `uk_get`, `uk_check` and `uk_download`. They read the usual ENV: variables, or `UkProject.proxy`. A program with network code of its own (Ambiance's for radio, Jellyfin and Plex) can reuse `uk_proxy.c`, which is plain C:
  1. `uk_proxy_pick(setting, getter, user, tls, host, &px)` decides whether a proxy is used. Pass a getter that reads ENV: with `GetVar`.
  2. If it returns 1, connect to `px.host:px.port` rather than to the server.
  3. For HTTPS, and for anything through a SOCKS proxy, call `uk_proxy_tunnel` with your own send and receive calls, then start TLS as usual.
  4. For plain HTTP through an HTTP proxy (`UK_PROXY_FORWARDS`), don't tunnel. Send `uk_proxy_request_line`'s whole address with `uk_proxy_auth`'s header.
  5. Use `uk_proxy_name` in messages, never the proxy string itself, because it can hold a password.
- **amiga.lib's `sprintf` is fine.** A program linking `-lamiga` before libnix gets `RawDoFmt`'s `sprintf`, where `%d` is 16 bits and no count is returned. UpdateKit's sources only use `%ld`/`%lu` with longs, `%s` and `%c`-free formats, and never use `sprintf`'s return value; `make test` checks this.

**A program without a 68k UI** (DOSBox-X for AAR, a script). Ship `UKUpdate` and a project file, for example `DOSBox-X.update` from `examples/`. Either give it a Workbench icon, with `UKUpdate` as the default tool and the project file as a tooltype or argument, or run it from the program's own menu. Read its first output line and its return code, as described in the README.

## 4. Keep the version right

- **Project files:** the `version` in the file is what is compared. Each release's archive must carry its own file with its own number, and then unpack mode updates the file along with the program.
- **Programs linking the library:** pass the version the build knows, such as `git describe` at build time, as Ambiance does.

## 5. Test it

Build a copy that reports an older version than the newest release: for Ambiance, `make FULL_VERSION=0.9.9`. Then:

1. Check: it should find the newest release.
2. Download, unpack and install into a test drawer: set `dest` in unpack mode. Put a file that `keep` names there first, and check that it survives.
3. In installer mode, check the script that `uk_install` writes before running it.
