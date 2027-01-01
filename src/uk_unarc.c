/*
 * UpdateKit - an archive unpacked (from Ambiance's unarc.c)
 * Copyright (c) 2026 Brian King. MIT licence.
 *
 * xadmaster.library (Aminet util/arc/xadmaster000.lha) is the way: each
 * entry checked (no ':', no leading '/', no "//", no links), then unpacked
 * under the drawer by xadFileUnArc. Without it, LhA in C: ("LhA x archive
 * dest/") unpacks an .lha; its entries can't be checked first, but the
 * archive comes from the project's own release.
 */
#include "uk_priv.h"

#define xadMasterBase uk_xadMasterBase     /* (the program may have its own) */

#include <stdio.h>
#include <string.h>
#include <dos/dostags.h>
#include <libraries/xadmaster.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/xadmaster.h>

struct xadMasterBase *xadMasterBase;

static int safe_name(const char *name)
{
    return name && name[0] && name[0] != '/' && !strchr(name, ':') && !strstr(name, "//");
}

static int exists(const char *path)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    BPTR l;
    me->pr_WindowPtr = (APTR)-1;
    l = Lock((CONST_STRPTR)path, SHARED_LOCK);
    me->pr_WindowPtr = oldwin;
    if (l)
        UnLock(l);
    return l != 0;
}

int uk_unpack_how(void)
{
    struct Library *x = OpenLibrary((CONST_STRPTR)"xadmaster.library", 12);
    if (x) {
        CloseLibrary(x);
        return 2;
    }
    return exists("C:LhA") ? 1 : 0;
}

/* Every drawer on the way to path's last part made */
void uk_make_dirs(const char *path)
{
    char d[400];
    char *s;
    uk_copy(d, path, sizeof(d));
    s = strchr(d, ':');
    s = s ? s + 1 : d;
    while ((s = strchr(s, '/')) != NULL) {
        BPTR l;
        *s = 0;
        if ((l = Lock((CONST_STRPTR)d, SHARED_LOCK)))
            UnLock(l);
        else if ((l = CreateDir((CONST_STRPTR)d)))
            UnLock(l);
        *s++ = '/';
    }
}

/* A drawer and all in it deleted (the unpacking's own, in T:): its names
 * read first, a pass at a time (ExNext does not like a drawer changing
 * under it), until a pass deletes nothing more. */
void uk_delete_tree(const char *path)
{
    char (*names)[108];                 /* (each level its own: AllocVec'd) */
    BPTR l;
    struct FileInfoBlock *fib;
    int pass;
    if (!(names = AllocVec(64 * 108, MEMF_ANY)))
        return;
    if (!(fib = AllocDosObject(DOS_FIB, NULL))) {
        FreeVec(names);
        return;
    }
    for (pass = 0; pass < 1000; pass++) {
        int n = 0, done = 0, i;
        BOOL dirs[64];
        if (!(l = Lock((CONST_STRPTR)path, SHARED_LOCK)))
            break;
        if (Examine(l, fib) && fib->fib_DirEntryType > 0)
            while (n < 64 && ExNext(l, fib)) {
                uk_copy(names[n], (const char *)fib->fib_FileName, sizeof(names[n]));
                dirs[n++] = fib->fib_DirEntryType > 0;
            }
        UnLock(l);
        for (i = 0; i < n; i++) {
            char sub[420];
            sprintf(sub, "%.300s/%.107s", path, names[i]);
            if (dirs[i])
                uk_delete_tree(sub);
            SetProtection((CONST_STRPTR)sub, 0);
            if (DeleteFile((CONST_STRPTR)sub))
                done++;
        }
        if (!n || !done)
            break;
    }
    FreeDosObject(DOS_FIB, fib);
    FreeVec(names);
    DeleteFile((CONST_STRPTR)path);
}

static int xad_unpack(const char *archive, const char *dest, char *why, int wmax)
{
    struct xadArchiveInfo *ai;
    struct xadFileInfo *fi;
    LONG e, files = 0, skipped = 0;
    int ok = 1;
    char m[200];
    if (!(xadMasterBase = (struct xadMasterBase *)OpenLibrary((CONST_STRPTR)"xadmaster.library", 12))) {
        uk_copy(why, "xadmaster.library could not be opened", wmax);
        return 0;
    }
    if (!(ai = (struct xadArchiveInfo *)xadAllocObjectA(XADOBJ_ARCHIVEINFO, NULL))) {
        CloseLibrary((struct Library *)xadMasterBase);
        xadMasterBase = NULL;
        uk_copy(why, "not enough memory", wmax);
        return 0;
    }
    if ((e = xadGetInfo(ai, XAD_INFILENAME, (ULONG)archive, TAG_DONE)) != XADERR_OK) {
        sprintf(m, "the archive could not be read (%.60s)", (const char *)xadGetErrorText(e));
        uk_copy(why, m, wmax);
        ok = 0;
    } else {
        for (fi = ai->xai_FileInfo; fi && ok; fi = fi->xfi_Next) {
            char out[400];
            const char *name = (const char *)fi->xfi_FileName;
            if (!safe_name(name) || (fi->xfi_Flags & XADFIF_LINK)) {
                skipped++;
                uk_log("unpack: left out", name ? name : "(no name)");
                continue;
            }
            sprintf(out, "%.200s/%.190s", dest, name);
            if (fi->xfi_Flags & XADFIF_DIRECTORY) {
                strcat(out, "/");
                uk_make_dirs(out);
                continue;
            }
            uk_make_dirs(out);
            if (uk_hooks && uk_hooks->go_on && !uk_hooks->go_on(uk_hooks->user)) {
                uk_copy(why, "stopped", wmax);
                ok = 0;
                break;
            }
            e = xadFileUnArc(ai, XAD_ENTRYNUMBER, fi->xfi_EntryNumber, XAD_OUTFILENAME, (ULONG)out,
                             XAD_MAKEDIRECTORY, TRUE, XAD_OVERWRITE, TRUE, TAG_DONE);
            if (e != XADERR_OK) {
                sprintf(m, "%.40s could not be unpacked (%.60s)", name, (const char *)xadGetErrorText(e));
                uk_copy(why, m, wmax);
                ok = 0;
            } else {
                files++;
                if (uk_hooks && uk_hooks->progress)
                    uk_hooks->progress(uk_hooks->user, (unsigned long)files, 0);
            }
        }
        xadFreeInfo(ai);
    }
    xadFreeObjectA(ai, NULL);
    CloseLibrary((struct Library *)xadMasterBase);
    xadMasterBase = NULL;
    sprintf(m, "%.120s: %ld files by xadmaster.library, %ld left out%s", archive, (long)files,
            (long)skipped, ok ? "" : " (failed)");
    uk_log("unpack", m);
    return ok;
}

static int lha_unpack(const char *archive, const char *dest, char *why, int wmax)
{
    char cmd[700], d[320], m[120];
    LONG rc;
    BPTR nil;
    sprintf(d, "%.300s/", dest);            /* LhA takes a drawer with its '/' */
    uk_make_dirs(d);
    sprintf(cmd, "C:LhA -q x \"%.290s\" \"%.300s\"", archive, d);
    if (!(nil = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE))) {
        uk_copy(why, "NIL: could not be opened", wmax);
        return 0;
    }
    rc = SystemTags((CONST_STRPTR)cmd, SYS_Input, 0, SYS_Output, (ULONG)nil, NP_StackSize, 16384, TAG_DONE);
    Close(nil);
    sprintf(m, "C:LhA returned %ld", (long)rc);
    uk_log("unpack", m);
    if (rc) {
        sprintf(m, "LhA could not unpack it (it returned %ld)", (long)rc);
        uk_copy(why, m, wmax);
        return 0;
    }
    return 1;
}

int uk_unpack(const char *archive, const char *dir, const struct UkHooks *h, char *why, int wmax)
{
    const struct UkHooks *was = uk_hooks;
    int how = uk_unpack_how(), ok = 0;
    size_t n = strlen(archive);
    uk_hooks = h;
    why[0] = 0;
    uk_delete_tree(dir);                    /* (a try before: gone) */
    if (how == 2)
        ok = xad_unpack(archive, dir, why, wmax);
    else if (how == 1 && n > 4 && !strcmp(archive + n - 4, ".lha"))
        ok = lha_unpack(archive, dir, why, wmax);
    else
        uk_copy(why, how ? "LhA unpacks only .lha archives: install xadmaster.library"
                         : "nothing here unpacks archives: install xadmaster.library "
                           "(Aminet util/arc/xadmaster000.lha) or LhA in C:", wmax);
    uk_hooks = was;
    return ok ? UK_OK : UK_FAILED;
}
