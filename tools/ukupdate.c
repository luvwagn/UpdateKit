/*
 * UKUpdate - UpdateKit as a command: a program's update found and installed
 * from its project file. Copyright (c) 2026 Brian King. MIT licence.
 *
 *   UKUpdate PROJECT/A,CHECK/S,INSTALL/S,YES/S,NOTES/S
 *
 *   PROJECT  the program's UpdateKit file (e.g. PROGDIR:DOSBox-X.update)
 *   CHECK    only say whether a newer release is out (the default)
 *   INSTALL  download and install it (asks first, unless YES)
 *   NOTES    print its release notes too
 *
 * Return code: 0 up to date (or installed), 5 a newer release is out
 * (CHECK), 10 failed. Its first line says what it found, for a program
 * that runs it and shows the answer:
 *   "newer 1.0.1 2027-01-15 GitHub", "newest 1.0.0 ...", "failed <why>".
 */
#include "updatekit.h"

#include <stdio.h>
#include <string.h>
#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

static const char version[] = "$VER: UKUpdate " UK_VERSION_STRING " (" __DATE__ ")";

static ULONG last_shown = ~0UL;

static void progress(void *u, unsigned long got, unsigned long size)
{
    (void)u;
    if (got / 262144 == last_shown)
        return;
    last_shown = got / 262144;          /* (every 256 KB: a log stays short) */
    if (size)
        printf("\r  %lu of %lu KB ", got >> 10, size >> 10);
    else
        printf("\r  %lu ", got);
    fflush(stdout);
}

static int go_on(void *u)
{
    (void)u;
    return !(SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C);
}

static int verbose;
static void logit(void *u, const char *what, const char *msg)
{
    (void)u;
    if (verbose)
        printf("  (%s: %s)\n", what, msg);
}

int main(void)
{
    static const char tmpl[] = "PROJECT/A,CHECK/S,INSTALL/S,YES/S,NOTES/S,VERBOSE/S";
    LONG args[6] = { 0, 0, 0, 0, 0, 0 };
    struct RDArgs *rd;
    struct UkProject p;
    struct UkRelease r;
    struct UkHooks h;
    char why[200], archive[120], dir[120], script[120];
    int st, rc = 10;
    (void)version;
    if (!(rd = ReadArgs((CONST_STRPTR)tmpl, args, NULL))) {
        PrintFault(IoErr(), (CONST_STRPTR)"UKUpdate");
        return 10;
    }
    verbose = args[5] != 0;
    memset(&h, 0, sizeof(h));
    h.go_on = go_on;
    h.log = logit;
    if (uk_project_load((const char *)args[0], &p, why, sizeof(why)) != UK_OK) {
        printf("failed %s\n", why);
        FreeArgs(rd);
        return 10;
    }
    st = uk_check(&p, &h, &r, why, sizeof(why));
    if (st == UK_FAILED) {
        printf("failed %s\n", why);
        goto out;
    }
    printf("%s %s %s %s\n", st == UK_NEWER ? "newer" : "newest", r.version, r.date[0] ? r.date : "-", r.from);
    if (st == UK_NEWER)
        printf("%s %s is out (this is %s).\n", p.name ? p.name : "A newer release", r.version,
               p.version ? p.version : "?");
    else
        printf("%s %s is the newest%s.\n", p.name ? p.name : "This", p.version ? p.version : "",
               uk_vercmp(r.version, p.version) < 0 ? " (what was found is older: it can lag)" : "");
    if (args[4] && r.notes[0])
        printf("\n%s\n\n", r.notes);
    rc = st == UK_NEWER ? 5 : 0;
    if (st != UK_NEWER || !args[2])
        goto out;
    if (p.install == UK_NOTIFY) {
        printf("This program's updates are installed by hand: %s\n", r.url);
        goto out;
    }
    if (!args[3]) {
        char a[8];
        printf("Install %s %s now? (y/n) ", p.name ? p.name : "it", r.version);
        fflush(stdout);
        if (!fgets(a, sizeof(a), stdin) || (a[0] != 'y' && a[0] != 'Y'))
            goto out;
    }
    sprintf(archive, "T:%.40s-update.lha", p.name ? p.name : "UKUpdate");
    sprintf(dir, "T:%.40s-update", p.name ? p.name : "UKUpdate");
    sprintf(script, "T:%.40s-update.script", p.name ? p.name : "UKUpdate");
    h.progress = progress;
    printf("Downloading %s\n", r.url);
    last_shown = ~0UL;
    if (uk_download(&p, &h, &r, archive, why, sizeof(why)) != UK_OK) {
        printf("\nfailed %s\n", why);
        rc = 10;
        goto out;
    }
    printf("\nUnpacking...\n");
    last_shown = ~0UL;
    if (uk_unpack(archive, dir, &h, why, sizeof(why)) != UK_OK) {
        printf("\nfailed %s\n", why);
        rc = 10;
        goto cleanup;
    }
    printf("\n");
    {
        int copied = 0, kept = 0;
        if (uk_install(&p, dir, script, &h, &copied, &kept, why, sizeof(why)) != UK_OK) {
            printf("failed %s\n", why);
            rc = 10;
            goto cleanup;
        }
        if (p.install == UK_UNPACK) {
            printf("Installed %s %s: %d files, %d of yours kept.\n", p.name ? p.name : "", r.version,
                   copied, kept);
            rc = 0;
        } else {
            /* the command has nothing open: Installer now, waited for */
            char cmd[160];
            sprintf(cmd, "Execute \"%.140s\"", script);
            printf("Starting Installer...\n");
            rc = SystemTags((CONST_STRPTR)cmd, TAG_END) == 0 ? 0 : 10;
            DeleteFile((CONST_STRPTR)script);
        }
    }
cleanup:
    DeleteFile((CONST_STRPTR)archive);
out:
    uk_project_free(&p);
    FreeArgs(rd);
    return rc;
}
