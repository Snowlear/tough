/* What Tough Launcher needs from the system beyond the engine: other programs run with their output on a
 * pipe, folders listed, a few things handed to the desktop (the file manager, an editor, the clipboard). One
 * file per system implements it: sys_macos.c, sys_windows.c. Paths are UTF-8 with '/' between folders. */
#ifndef TOUGH_LAUNCHER_SYS_H
#define TOUGH_LAUNCHER_SYS_H
#include "tough.h"

typedef struct Proc Proc;
/* argv[0] is the program's full path; it runs in `cwd`, its standard output and errors both on one pipe,
 * in a process group of its own (stopping it stops what it started: the compiler under a build) */
Proc *proc_start(const char *const *argv, const char *cwd);
/* the same for work in the background: it gives way to whatever else wants the processor */
Proc *proc_start_low(const char *const *argv, const char *cwd);
int   proc_pid(const Proc *p);
int   proc_read(Proc *p, char *buf, int cap);        /* what it wrote since the last call (0: nothing yet) */
int   proc_done(Proc *p, int *code);                 /* 1 once it ended; code: its exit code, or -signal */
void  proc_stop(Proc *p);                            /* ends it and what it started; waits for them */
void  proc_free(Proc *p);                            /* after proc_done or proc_stop */

int   sys_exists(const char *path);
i64   sys_mtime(const char *path);                   /* when it was last written, in seconds (0: not there) */
int   sys_list(const char *dir, void (*fn)(void *ctx, const char *name, int is_dir), void *ctx);
int   sys_mkdirs(const char *path);                  /* the folder and those above it */
const char *sys_home(void);
const char *sys_exe_path(void);
const char *sys_config_dir(void);                    /* where the launcher keeps its settings */
f32   sys_ui_scale(void);                            /* screen pixels per point (2 on a Retina screen) */
int   sys_time_of_day(void);                         /* seconds since local midnight */
i64   sys_now(void);                                 /* seconds since 1970 (UTC) */

int   sys_pick_folder(const char *message, char *out, int cap);   /* 1 if one was chosen */
void  sys_reveal(const char *path);                  /* shown in the file manager */
void  sys_terminal(const char *dir);                 /* a terminal opened there */
void  sys_edit(const char *file, int line, int col); /* the file in an editor, at that line if it can */
void  sys_copy(const char *utf8);                    /* onto the clipboard */

#endif
