/*
 * UpdateKit - what was unpacked, installed; a project's text file read
 * Copyright (c) 2026 Brian King. MIT licence.
 *
 * UK_INSTALLER: the archive's Installer script is found (at its top or a
 * drawer down) and a script written that runs Installer on it and then
 * deletes what was unpacked. The program quits, and its last act starts
 * that script on its own (uk_run_at_exit): Installer replaces files the
 * program has open while it runs. An ENV: variable (where_var) says where
 * the program is now, for the Installer script to offer (Ambiance's:
 * (getenv "Ambiance/InstallWhere")).
 *
 * UK_UNPACK: the archive's files (its drawer's, UkProject.drawer) are
 * copied over the program's drawer, each file's protection bits with it.
 * The user's own files (keep patterns) are left alone where they are there
 * already, and so are existing icons (.info: their places and tooltypes
 * are the user's); new ones are copied. A program file the running program
 * is (its own executable) is copied over too: AmigaOS loaded it already.
 */
#include "uk_priv.h"

#include <stdio.h>
#include <string.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

void uk_make_dirs(const char *path);
void uk_delete_tree(const char *path);

static int is_drawer(const char *path)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR oldwin = me->pr_WindowPtr;
    struct FileInfoBlock *fib;
    BPTR l;
    int d = -1;
    me->pr_WindowPtr = (APTR)-1;
    l = Lock((CONST_STRPTR)path, SHARED_LOCK);
    me->pr_WindowPtr = oldwin;
    if (!l)
        return -1;
    if ((fib = AllocDosObject(DOS_FIB, NULL)) != NULL) {
        if (Examine(l, fib))
            d = fib->fib_DirEntryType > 0;
        FreeDosObject(DOS_FIB, fib);
    }
    UnLock(l);
    return d;
}

int uk_where(char *out, int max)
{
    BPTR d = GetProgramDir(), par;
    int ok;
    if (!d || !(par = ParentDir(d)))
        return 0;
    ok = NameFromLock(par, (STRPTR)out, max) != 0;
    UnLock(par);
    return ok;
}

/* ---------------------------------------------------------------- Installer */

static const char *installer_program(void)
{
    static const char *const at[] = { "SYS:Utilities/Installer", "SYS:System/Installer", "C:Installer",
                                      "SYS:Tools/Installer" };
    int i;
    for (i = 0; i < 4; i++)
        if (is_drawer(at[i]) == 0)
            return at[i];
    return NULL;
}

/* The script: dir/<name>, else dir/<a drawer>/<name>. Its drawer into sdir. */
static int find_script(const char *dir, const char *name, char *sdir, int smax)
{
    char path[420];
    BPTR l;
    struct FileInfoBlock *fib;
    int found = 0;
    sprintf(path, "%.300s/%.100s", dir, name);
    if (is_drawer(path) == 0) {
        uk_copy(sdir, dir, smax);
        return 1;
    }
    if (!(l = Lock((CONST_STRPTR)dir, SHARED_LOCK)))
        return 0;
    if ((fib = AllocDosObject(DOS_FIB, NULL)) != NULL) {
        if (Examine(l, fib))
            while (!found && ExNext(l, fib))
                if (fib->fib_DirEntryType > 0) {
                    sprintf(path, "%.200s/%.100s/%.100s", dir, fib->fib_FileName, name);
                    if (is_drawer(path) == 0) {
                        sprintf(path, "%.200s/%.100s", dir, fib->fib_FileName);
                        uk_copy(sdir, path, smax);
                        found = 1;
                    }
                }
        FreeDosObject(DOS_FIB, fib);
    }
    UnLock(l);
    return found;
}

static int install_script(const struct UkProject *p, const char *dir, const char *script, char *why, int wmax)
{
    char sdir[320], s[1100], where[256];
    const char *inst = installer_program();
    BPTR f;
    if (!p->installer || !p->installer[0]) {
        uk_copy(why, "no Installer script named for this program", wmax);
        return UK_FAILED;
    }
    if (!find_script(dir, p->installer, sdir, sizeof(sdir))) {
        sprintf(s, "the archive has no %.60s", p->installer);
        uk_copy(why, s, wmax);
        return UK_FAILED;
    }
    if (!inst) {
        uk_copy(why, "Installer was not found (SYS:Utilities, SYS:System, C:)", wmax);
        return UK_FAILED;
    }
    if (!(f = Open((CONST_STRPTR)script, MODE_NEWFILE))) {
        uk_copy(why, "the script could not be written", wmax);
        return UK_FAILED;
    }
    /* Installer's stack, not the Shell's 4 KB; MINUSER AVERAGE as an
     * icon's default (Novice would answer its questions itself) */
    sprintf(s, "Stack 20000\nCD \"%s\"\n\"%s\" \"%.100s\" APPNAME \"%.40s\" MINUSER AVERAGE\n"
               "CD T:\nDelete >NIL: \"%.300s\" ALL QUIET\n",
            sdir, inst, p->installer, p->name ? p->name : "the program", dir);
    Write(f, s, (LONG)strlen(s));
    Close(f);
    if (p->where_var && p->where_var[0] && uk_where(where, sizeof(where)))
        SetVar((CONST_STRPTR)p->where_var, (CONST_STRPTR)where, -1, GVF_GLOBAL_ONLY);
    uk_log("install: script", script);
    return UK_OK;
}

int uk_run_at_exit(const char *script)
{
    char cmd[300];
    BPTR in = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE), out = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    if (!in || !out) {
        if (in)
            Close(in);
        if (out)
            Close(out);
        return UK_FAILED;
    }
    sprintf(cmd, "Execute \"%.280s\"", script);
    if (SystemTags((CONST_STRPTR)cmd, SYS_Input, (ULONG)in, SYS_Output, (ULONG)out, SYS_Asynch, TRUE,
                   SYS_UserShell, TRUE, NP_StackSize, 20000, TAG_END) == -1) {
        Close(in);
        Close(out);
        return UK_FAILED;
    }
    return UK_OK;
}

/* ---------------------------------------------------------------- unpack over */

struct Copy {
    const struct UkProject *p;
    const char *dest;
    int copied, kept;
    char *why;
    int wmax;
    UBYTE *buf;
};

static int copy_file(struct Copy *c, const char *from, const char *to, LONG prot)
{
    BPTR in, out;
    LONG n;
    char tmp[420];
    int ok = 1;
    if (!(in = Open((CONST_STRPTR)from, MODE_OLDFILE)))
        return 0;
    /* into a new name beside it, then over the old: an interrupted copy
     * leaves the old one whole */
    sprintf(tmp, "%.400s.uknew", to);
    if (!(out = Open((CONST_STRPTR)tmp, MODE_NEWFILE))) {
        Close(in);
        return 0;
    }
    while ((n = Read(in, c->buf, 32768)) > 0)
        if (Write(out, c->buf, n) != n) {
            ok = 0;
            break;
        }
    if (n < 0)
        ok = 0;
    Close(in);
    Close(out);
    if (ok) {
        SetProtection((CONST_STRPTR)to, 0);                 /* (a delete-protected one) */
        DeleteFile((CONST_STRPTR)to);
        if (!Rename((CONST_STRPTR)tmp, (CONST_STRPTR)to))
            ok = 0;
        else
            SetProtection((CONST_STRPTR)to, prot);
    }
    if (!ok)
        DeleteFile((CONST_STRPTR)tmp);
    return ok;
}

/* The drawer from (rel: its path under the archive's drawer) over dest */
static int copy_tree(struct Copy *c, const char *from, const char *rel)
{
    BPTR l;
    struct FileInfoBlock *fib;
    int ok = 1;
    if (!(l = Lock((CONST_STRPTR)from, SHARED_LOCK)))
        return 0;
    if (!(fib = AllocDosObject(DOS_FIB, NULL))) {
        UnLock(l);
        return 0;
    }
    if (Examine(l, fib))
        while (ok && ExNext(l, fib)) {
            char src[420], r[300], dst[560], m[320];
            size_t nl = strlen((const char *)fib->fib_FileName);
            sprintf(src, "%.300s/%.107s", from, fib->fib_FileName);
            if (rel[0])
                sprintf(r, "%.180s/%.107s", rel, fib->fib_FileName);
            else
                uk_copy(r, (const char *)fib->fib_FileName, sizeof(r));
            sprintf(dst, "%.300s%s%.250s", c->dest,
                    c->dest[strlen(c->dest) - 1] == ':' ? "" : "/", r);
            if (uk_hooks && uk_hooks->go_on && !uk_hooks->go_on(uk_hooks->user)) {
                uk_copy(c->why, "stopped", c->wmax);
                ok = 0;
                break;
            }
            if (fib->fib_DirEntryType > 0) {
                if (is_drawer(dst) < 0) {
                    BPTR d = CreateDir((CONST_STRPTR)dst);
                    if (d)
                        UnLock(d);
                }
                ok = copy_tree(c, src, r);
                continue;
            }
            if (is_drawer(dst) == 0 &&
                (uk_match_any(c->p->keep, r) || (nl > 5 && !strcmp((const char *)fib->fib_FileName + nl - 5, ".info")))) {
                c->kept++;
                uk_log("install: kept", r);
                continue;
            }
            uk_make_dirs(dst);
            if (!copy_file(c, src, dst, fib->fib_Protection)) {
                sprintf(m, "%.200s could not be written", dst);
                uk_copy(c->why, m, c->wmax);
                ok = 0;
                break;
            }
            c->copied++;
            if (uk_hooks && uk_hooks->progress)
                uk_hooks->progress(uk_hooks->user, (unsigned long)c->copied, 0);
        }
    FreeDosObject(DOS_FIB, fib);
    UnLock(l);
    return ok;
}

static int install_copy(const struct UkProject *p, const char *dir, int *copied, int *kept, char *why, int wmax)
{
    char from[420], dest[320], m[200];
    struct Copy c;
    int ok;
    if (p->drawer && p->drawer[0])
        sprintf(from, "%.300s/%.100s", dir, p->drawer);
    else
        uk_copy(from, dir, sizeof(from));
    if (is_drawer(from) != 1) {
        sprintf(m, "the archive has no drawer %.80s", p->drawer ? p->drawer : "");
        uk_copy(why, m, wmax);
        return UK_FAILED;
    }
    if (p->dest && p->dest[0])
        uk_copy(dest, p->dest, sizeof(dest));
    else if (!GetProgramDir() || !NameFromLock(GetProgramDir(), (STRPTR)dest, sizeof(dest))) {
        uk_copy(why, "the program's drawer is not known", wmax);
        return UK_FAILED;
    }
    memset(&c, 0, sizeof(c));
    c.p = p;
    c.dest = dest;
    c.why = why;
    c.wmax = wmax;
    if (!(c.buf = AllocVec(32768, MEMF_ANY))) {
        uk_copy(why, "not enough memory", wmax);
        return UK_FAILED;
    }
    ok = copy_tree(&c, from, "");
    FreeVec(c.buf);
    if (copied)
        *copied = c.copied;
    if (kept)
        *kept = c.kept;
    sprintf(m, "%ld files into %.120s, %ld of the user's kept%s", (long)c.copied, dest, (long)c.kept, ok ? "" : " (failed)");
    uk_log("install", m);
    if (ok)
        uk_delete_tree(dir);
    return ok ? UK_OK : UK_FAILED;
}

int uk_install(const struct UkProject *p, const char *dir, const char *script, const struct UkHooks *h,
               int *copied, int *kept, char *why, int wmax)
{
    const struct UkHooks *was = uk_hooks;
    int r;
    uk_hooks = h;
    why[0] = 0;
    if (copied)
        *copied = 0;
    if (kept)
        *kept = 0;
    if (p->install == UK_INSTALLER)
        r = install_script(p, dir, script, why, wmax);
    else if (p->install == UK_UNPACK)
        r = install_copy(p, dir, copied, kept, why, wmax);
    else {
        uk_copy(why, "this program's updates are only said, not installed", wmax);
        r = UK_FAILED;
    }
    uk_hooks = was;
    return r;
}

/* ---------------------------------------------------------------- a project's file */

int uk_project_load(const char *path, struct UkProject *p, char *why, int wmax)
{
    BPTR f;
    LONG size;
    char *text, m[120];
    int bad = 0, n;
    memset(p, 0, sizeof(*p));
    why[0] = 0;
    if (!(f = Open((CONST_STRPTR)path, MODE_OLDFILE))) {
        sprintf(m, "%.80s could not be read", path);
        uk_copy(why, m, wmax);
        return UK_FAILED;
    }
    Seek(f, 0, OFFSET_END);
    size = Seek(f, 0, OFFSET_BEGINNING);
    if (size <= 0 || size > 16384 || !(text = AllocVec(size + 1, MEMF_ANY | MEMF_CLEAR)) ||
        Read(f, text, size) != size) {
        Close(f);
        uk_copy(why, "the project file is empty or too big", wmax);
        return UK_FAILED;
    }
    Close(f);
    if ((n = uk_project_parse(text, p, &bad)) < 0) {
        FreeVec(text);
        memset(p, 0, sizeof(*p));
        sprintf(m, "%.60s: line %ld not understood", path, (long)bad);
        uk_copy(why, m, wmax);
        return UK_FAILED;
    }
    p->text = text;
    return UK_OK;
}

void uk_project_free(struct UkProject *p)
{
    if (p->text)
        FreeVec(p->text);
    memset(p, 0, sizeof(*p));
}
