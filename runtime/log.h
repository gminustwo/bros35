// The session log (runtime/log.c): one file for each play session in logs/, every line with the clock time and the
// seconds since the start, the player's home folder hidden, the newest 10 kept.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Starts this session's log in dir (made if missing): stderr (and stdout, when nothing else takes it) goes through a
// pipe to a writer thread. Whatever stderr was before (a console, a test's redirection, RecompLauncher) still gets
// every line, unchanged. A process started again by this one (log_before_exec) goes on in the same file. 0: started.
int log_start(const char *dir);
const char *log_path(void);  // this session's file ("": none)
bool log_active(void);
bool log_stderr_elsewhere(void);  // (stderr also goes to what it was given: a console, a script's file, a launcher's)
// The start's lines: the build, the package, how the program was started, its folder, the PC (how: the start screen
// or a direct start)
void log_start_lines(const char *how);
// A crash: everything written so far is in the file, and from here on stderr goes straight to it
void log_crash_sync(void);
// The session's end: an "[exit]" line with its length (a log without one ended in a crash or a killed process)
void log_finish(const char *how);
// The program starts itself again (an update, plat_exec): this session's file goes on in the new process. Returns
// what stderr was before the log took it (Windows: a HANDLE, -1 none; elsewhere a file descriptor, -1 none), for the
// new process.
intptr_t log_before_exec(const char *why);
// The session logs in the folder, the newest first (the Report a bug page: runtime/report.c): how many, at most max
typedef struct {
    char path[1100];
    char name[64];     // "bros35_2026-11-28_19-30-05.log"
    bool this_run;     // the log this session writes
    int64_t size;      // bytes
    int64_t started;   // time(NULL) seconds: when its session started, from its name (0: not in it)
    int64_t modified;  // ... and when it was last written: about when the session ended
} LogFile;
#define LOG_FILES_MAX 10  // (as many as are kept)
int log_files(LogFile *out, int max);
bool log_from_steam(void);             // started through Steam
void log_cpu_text(char *out, size_t n);  // the CPU's name, its logical processors, AVX2
// The presenter, each frame: a [perf] line every 30 s (frame rate, average and worst frame times, memory)
void log_frame_presented(void);

#ifdef __cplusplus
}
#endif
