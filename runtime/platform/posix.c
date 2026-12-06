// Host layer parts macOS and Linux share (runtime/platform.h): the log file, the fatal error box, child processes.
// The rest is in runtime/platform/macos.c and linux.c; the Makefile builds this file with either.
#ifdef __linux__
#define _GNU_SOURCE
#endif
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <ftw.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../platform.h"
#include "../launcher_cli.h"
#include "../log.h"
#include "posix.h"

// ---- log
// The session log (runtime/log.c): logs/bros35_<date>_<time>.log in the data folder, the newest 10 kept, whether
// bros35 was started from a desktop, Steam or a terminal (which still gets every line). The folder is chosen as
// runtime/paths.c does (rt_paths_init runs later): LARECOMP_DATA_ROOT, the program's own folder in dev mode (the
// starting folder has extracted/; an AppImage's: the folder the AppImage is in - its program sits in a read-only
// mount), else data_dir. (Until 2026-11-28: bros35.log there, written only without a terminal, and
// bros35.previous.log the run before - both join logs/ at the first start.)
void posix_log_to_file(const char *data_dir) {
    if (prime_headless) return;  // keep the setup progress pipe on every POSIX host
    char dir[1000], exe[900];
    const char *env = getenv("LARECOMP_DATA_ROOT"), *appimage = getenv("APPIMAGE");
    struct stat st;
    bool dev = stat("extracted", &st) == 0 && S_ISDIR(st.st_mode);
    if (env && *env) snprintf(dir, sizeof dir, "%s/logs", env);
    else if (dev && appimage && strrchr(appimage, '/'))
        snprintf(dir, sizeof dir, "%.*s/logs", (int)(strrchr(appimage, '/') - appimage), appimage);
    else if (dev && plat_exe_path(exe, sizeof exe) && strrchr(exe, '/') && !strstr(exe, ".app/")) {
        *strrchr(exe, '/') = 0;
        snprintf(dir, sizeof dir, "%s/logs", exe);
    } else if (data_dir && *data_dir) snprintf(dir, sizeof dir, "%s/logs", data_dir);
    else return;
    log_start(dir);
}

// Fatal error without a terminal: the last FATAL / signal line of the log in a message box rather than vanishing
// (as on Windows).
void plat_fatal_notice(void) {
    const char *path = log_path();
    if (!path[0] || log_stderr_elsewhere()) return;  // (a terminal shows it)
    fflush(stderr);
    char text[1200] = "bros35 stopped because of an error.";
    FILE *f = fopen(path, "rb");
    if (f) {
        static char tail[16384];
        fseek(f, 0, SEEK_END);
        long sz = ftell(f), from = sz > (long)sizeof tail - 1 ? sz - (long)sizeof tail + 1 : 0;
        fseek(f, from, SEEK_SET);
        size_t got = fread(tail, 1, sizeof tail - 1, f);
        tail[got] = 0;
        fclose(f);
        char *line = NULL;
        for (char *p = tail; (p = strstr(p, "FATAL: ")) != NULL; p++) line = p;
        if (!line) for (char *p = tail; (p = strstr(p, "*** ")) != NULL; p++) line = p;
        if (line) {
            char *end = strchr(line, '\n');
            if (end) *end = 0;
            snprintf(text, sizeof text, "bros35 stopped because of an error:\n\n%.600s", line);
#ifdef __linux__
            if (strstr(line, "Vulkan") || strstr(line, "VK_") || strstr(line, "vk")) {
                size_t l = strlen(text);
                snprintf(text + l, sizeof text - l, "\n\nbros35 needs a graphics driver with Vulkan 1.3 (Mesa "
                         "RADV / ANV, or NVIDIA's): update your distribution's graphics drivers.");
            }
#endif
        }
    }
    size_t l = strlen(text);
    snprintf(text + l, sizeof text - l, "\n\nDetails: %s", path);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "bros35", text, NULL);
}

// ---- process
// End the process at once, skipping the library teardown: as on Windows, the GPU driver's threads crashed in exit()
// while the game's threads still submitted work.
void plat_terminate(void) { _exit(0); }

// Exported symbols only (Linux links with -rdynamic); frames in the generated code are left to the caller, which maps
// them to guest functions (runtime/dispatch.c).
const char *plat_symbol(uint64_t pc, uint64_t *offset) {
    Dl_info di = {0};
    if (!dladdr((void *)(uintptr_t)pc, &di) || !di.dli_sname) return NULL;
    if (offset) *offset = pc - (uint64_t)(uintptr_t)di.dli_saddr;
    return di.dli_sname;
}

const char *rt_host_fn_name(uint64_t pc, uint64_t *offset);  // runtime/dispatch.c

// (static runtime functions come out as the nearest exported symbol: the module offset is for addr2line)
void plat_frame_text(uint64_t pc, char *out, size_t cap) {
    Dl_info di = {0};
    bool have = dladdr((void *)(uintptr_t)pc, &di) != 0;
    const char *mod = have && di.dli_fname ? di.dli_fname : "?";
    if (strrchr(mod, '/')) mod = strrchr(mod, '/') + 1;
    uint64_t moff = have ? pc - (uint64_t)(uintptr_t)di.dli_fbase : pc, off = 0;
    const char *s = rt_host_fn_name(pc, &off);
    if (!s && have && di.dli_sname) s = di.dli_sname, off = pc - (uint64_t)(uintptr_t)di.dli_saddr;
    if (s) snprintf(out, cap, "%s+%llx (%s+%llx)", s, (unsigned long long)off, mod, (unsigned long long)moff);
    else snprintf(out, cap, "%s+%llx", mod, (unsigned long long)moff);
}

// Another thread's call stack (the freeze watch, issue #4): a signal makes the thread take its own backtrace, which the
// watch waits a moment for (a thread that doesn't take the signal by then: no stack). The interrupted instruction comes
// first, from the signal's context, then the frames past the handler and the signal trampoline.
#ifdef __ANDROID__
#include <unwind.h>  // (bionic's backtrace() is API 33+)
typedef struct { void **bt; int n, max; } BtState;
static _Unwind_Reason_Code bt_one(struct _Unwind_Context *ctx, void *arg) {
    BtState *s = arg;
    uintptr_t pc = _Unwind_GetIP(ctx);
    if (pc && s->n < s->max) s->bt[s->n++] = (void *)pc;
    return s->n < s->max ? _URC_NO_REASON : _URC_END_OF_STACK;
}
static int bt_capture(void **bt, int max) {
    BtState s = {bt, 0, max};
    _Unwind_Backtrace(bt_one, &s);
    return s.n;
}
#else
#include <execinfo.h>
#define bt_capture backtrace
#endif
#include <errno.h>
#include <pthread.h>
#include <sys/ucontext.h>

#define BT_SIG SIGUSR2
#define BT_MAX 64
static void *bt_frames[BT_MAX];
static uint64_t bt_pc;
static int bt_count = -1;

static void bt_handler(int sig, siginfo_t *si, void *ctx) {
    (void)sig, (void)si;
    int e = errno;
    ucontext_t *uc = ctx;
#if defined(__APPLE__) && defined(__aarch64__)
    bt_pc = uc->uc_mcontext->__ss.__pc;
#elif defined(__APPLE__)
    bt_pc = uc->uc_mcontext->__ss.__rip;
#elif defined(__aarch64__)
    bt_pc = uc->uc_mcontext.pc;
#else
    bt_pc = (uint64_t)uc->uc_mcontext.gregs[REG_RIP];
#endif
    int n = bt_capture(bt_frames, BT_MAX);
    __atomic_store_n(&bt_count, n, __ATOMIC_RELEASE);
    errno = e;
}

int plat_thread_backtrace(uintptr_t thread, uint64_t *pcs, int max) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;  // (one at a time: the two freeze watches)
    static bool installed;
    pthread_t th = (pthread_t)thread;
    if (max <= 0 || pthread_equal(th, pthread_self())) return 0;
    pthread_mutex_lock(&lock);
    if (!installed) {
        void *warm[2];
        bt_capture(warm, 2);  // (the first backtrace loads the unwinder: not in a signal handler)
        struct sigaction sa = {0};
        sa.sa_sigaction = bt_handler;
        sa.sa_flags = SA_SIGINFO | SA_RESTART;  // (the thread's own stack: macOS's backtrace stops at an alternate one)
        sigemptyset(&sa.sa_mask);
        sigaction(BT_SIG, &sa, NULL);
        installed = true;
    }
    bt_pc = 0;
    __atomic_store_n(&bt_count, -1, __ATOMIC_RELEASE);
    int n = 0;
    if (pthread_kill(th, BT_SIG) == 0) {
        uint64_t t0 = plat_now_ns();
        while (__atomic_load_n(&bt_count, __ATOMIC_ACQUIRE) < 0 && plat_now_ns() - t0 < 250000000ull) usleep(1000);
        int got = __atomic_load_n(&bt_count, __ATOMIC_ACQUIRE), from = -1;
        // past the handler and the trampoline: an unwinder (glibc, Android) goes on through the signal frame to the
        // interrupted instruction itself (glibc's __restore_rt has no exported name); macOS's frame-pointer walk
        // goes from _sigtramp to the interrupted function's caller
        for (int i = 1; i < got && i < 6 && from < 0; i++)
            if ((uint64_t)(uintptr_t)bt_frames[i] == bt_pc) from = i + 1;
        for (int i = 1; i < got && i < 4 && from < 0; i++) {
            Dl_info di;
            if (dladdr(bt_frames[i], &di) && di.dli_sname && (strstr(di.dli_sname, "sigtramp") || strstr(di.dli_sname, "restore_rt")))
                from = i + 1;
        }
        if (from < 0) from = 1;
        if (got > 0 && bt_pc) pcs[n++] = bt_pc;
        for (int i = from; i < got && n < max; i++) pcs[n++] = (uint64_t)(uintptr_t)bt_frames[i];
    }
    pthread_mutex_unlock(&lock);
    return n;
}

// ---- child processes
extern char **environ;

PlatProc plat_spawn(const char *const argv[], const char *log_path, bool append_log) {
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, log_path ? log_path : "/dev/null",
                                     O_WRONLY | O_CREAT | (append_log ? O_APPEND : O_TRUNC), 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    posix_spawnattr_t at;  // (its own process group: plat_proc_kill ends what it starts, e.g. a compiler's own child)
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);
    posix_spawnattr_setpgroup(&at, 0);
    sigset_t def;  // (SIGPIPE back to its default: this process ignores it, runtime/main.c)
    sigemptyset(&def);
    sigaddset(&def, SIGPIPE);
    posix_spawnattr_setsigdefault(&at, &def);
    pid_t pid;
    int rc = posix_spawn(&pid, argv[0], &fa, &at, (char *const *)argv, environ);
    posix_spawnattr_destroy(&at);
    posix_spawn_file_actions_destroy(&fa);
    return rc ? 0 : (PlatProc)pid;
}

void plat_proc_kill(PlatProc p) {
    kill(-(pid_t)p, SIGKILL);
    waitpid((pid_t)p, NULL, 0);
}

int plat_proc_wait(PlatProc p, bool block) {
    int st = 0;
    pid_t r = waitpid((pid_t)p, &st, block ? 0 : WNOHANG);
    if (r == 0) return -1;
    if (r < 0) return 255;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 255;
}

static int rm_entry(const char *path, const struct stat *sb, int flag, struct FTW *ftw) {
    (void)sb, (void)flag, (void)ftw;
    return remove(path);
}
bool plat_remove_tree(const char *dir) { return nftw(dir, rm_entry, 16, FTW_DEPTH | FTW_PHYS) == 0; }
bool plat_replace_file(const char *from, const char *to) { return rename(from, to) == 0; }
