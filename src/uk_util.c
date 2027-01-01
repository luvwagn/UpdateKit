/*
 * UpdateKit - small things its parts share (apart from uk_http.c, so a
 * program can link the parsing and installing alone, without the HTTP
 * client and its AmiSSL code)
 * Copyright (c) 2026 Brian King. MIT licence.
 */
#include "uk_priv.h"

#include <proto/dos.h>

const struct UkHooks *uk_hooks;

void uk_copy(char *to, const char *from, LONG max)
{
    LONG n = 0;
    if (max <= 0)
        return;
    while (from && from[n] && n < max - 1) {
        to[n] = from[n];
        n++;
    }
    to[n] = 0;
}

void uk_log(const char *what, const char *msg)
{
    if (uk_hooks && uk_hooks->log)
        uk_hooks->log(uk_hooks->user, what, msg);
}

ULONG uk_ms(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return ((ULONG)ds.ds_Days * 86400UL + (ULONG)ds.ds_Minute * 60UL) * 1000UL +
           (ULONG)ds.ds_Tick * (1000UL / TICKS_PER_SECOND);
}

