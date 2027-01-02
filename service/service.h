/* service.h - what the two parts of the service share */
#pragma once
#include <ihu/ihu.h>
#include "util.h"
#include "../ihu/thread.h"
extern wchar_t g_place[300];                           /* "...\0x000000DA\data\" */
void say(const char *f, ...);                          /* a line in data\logs\view-service.log; from any thread */
int setting(const char *t, DWORD n, const char *name, int otherwise);     /* a number of one digit in the text of settings.txt */
int view_runs(void);                                   /* the app is open */
void keep_file(const wchar_t *path, const void *p, DWORD n);     /* on the disk when this comes back */
int wireless_first(void);                              /* wireless.c: before anything else, its note that a start is under way */
void wireless_begin(void);                             /* wireless.c: once, from the service's start */
void wireless_end(void);
