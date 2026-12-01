// MDK PS5 - the title's start and end.
//
// A title may not just exit: the shell would be left with a process that is
// gone but not closed. Leaving goes through the system service instead, as
// the Fable II and re:Blue titles do: sceSystemServiceLoadExec("exit"). Both
// ways out lead here: main returning (PS5_Vulkan's app_crt.cpp calls
// catchReturnFromMain) and exit()/_exit()/_Exit() from anywhere (.NET's
// Environment.Exit, SDL), which tools/link-title.sh wraps (--wrap=exit ...).
// /app0/boot.txt gets a line at start and at the end.
//
// A title starts without file descriptors 0, 1 and 2. .NET's Console dups
// them (Console.Error threw at MDK's first launch, the fail-fast aborted), so
// the constructor gives the missing ones a file: stdout and stderr both go to
// /app0/console.txt (new each launch), stdin reads /dev/null. The console may
// refuse dup2 onto 0-2 (it did on the first try), so dup() below falls back to
// those files when asked for a missing 0, 1 or 2.

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, const char *const *argv);
int sceKernelUsleep(unsigned int microseconds);

static void breadcrumb(const char *line)
{
    int fd = open("/app0/boot.txt", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        (void)write(fd, line, strlen(line));
        (void)write(fd, "\n", 1);
        close(fd);
    }
}

// The console file (stdout and stderr) and the stdin stand-in, opened once.
int __real_fcntl(int fd, int cmd, ...);
ssize_t __real_write(int fd, const void *buf, size_t n);
static int console_fd = -1;
static int stdin_fd = -1;

static void give_standard_fds(void)
{
    char line[160];
    int missing = 0, dup2_errno = 0;
    console_fd = open("/app0/console.txt", O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
    stdin_fd = open("/dev/null", O_RDONLY);
    if (stdin_fd < 0) {
        stdin_fd = open("/app0/boot.txt", O_RDONLY);
    }
    for (int fd = 0; fd <= 2; fd++) {
        if (fcntl(fd, F_GETFD) != -1) {
            continue;
        }
        missing |= 1 << fd;
        int from = fd == 0 ? stdin_fd : console_fd;
        if (from >= 0 && dup2(from, fd) < 0 && dup2_errno == 0) {
            dup2_errno = errno;
        }
    }
    errno = 0;
    int probe = __real_fcntl(2, F_DUPFD_CLOEXEC, 0L);
    int probe_errno = errno;
    if (probe >= 0) {
        close(probe);
    }
    char probe_line[200];
    errno = 0;
    int plain = __real_fcntl(console_fd, F_DUPFD, 0L);
    int plain_errno = errno;
    errno = 0;
    int dupped = dup(console_fd);
    int dup_errno = errno;
    errno = 0;
    long wrote = (long)__real_write(console_fd, "console: open\n", 14);
    int write_errno = errno;
    snprintf(probe_line, sizeof probe_line,
             "title: fcntl(2, F_DUPFD_CLOEXEC) = %d errno %d; fcntl(console, F_DUPFD) = %d errno %d; dup(console) = %d errno %d; write(console) = %ld errno %d",
             probe, probe_errno, plain, plain_errno, dupped, dup_errno, wrote, write_errno);
    breadcrumb(probe_line);
    if (plain >= 0) close(plain);
    if (dupped >= 0) close(dupped);
    snprintf(line, sizeof line,
             "title: std fds missing mask %d (dup2 errno %d), now 0:%s 1:%s 2:%s; console fd %d, stdin fd %d",
             missing, dup2_errno, fcntl(0, F_GETFD) != -1 ? "ok" : "no", fcntl(1, F_GETFD) != -1 ? "ok" : "no",
             fcntl(2, F_GETFD) != -1 ? "ok" : "no", console_fd, stdin_fd);
    breadcrumb(line);
}

// .NET's Console opens stdin/stdout/stderr by duplicating 0, 1 and 2
// (System.Native's SystemNative_Dup uses fcntl F_DUPFD_CLOEXEC). If the
// console would not let us place files there (dup2 above failing), hand out
// copies of the stand-ins instead, so Console.Out/Error write to console.txt.
// tools/link-title.sh wraps fcntl (--wrap=fcntl) so every caller comes here.

// The PS5 kernel rejects F_DUPFD_CLOEXEC with EINVAL (seen on the console),
// so it is done as F_DUPFD followed by FD_CLOEXEC.
static int dup_from(int fd, int cmd, long arg)
{
    int copy = __real_fcntl(fd, cmd, arg);
    if (copy < 0 && cmd == F_DUPFD_CLOEXEC) {
        copy = __real_fcntl(fd, F_DUPFD, arg);
    }
    if (copy < 0 && arg == 0) {
        copy = dup(fd);  // libkernel's dup, in case fcntl cannot duplicate at all
    }
    if (copy >= 0 && cmd == F_DUPFD_CLOEXEC) {
        (void)__real_fcntl(copy, F_SETFD, (long)FD_CLOEXEC);
    }
    return copy;
}

// A title cannot duplicate descriptors at all (console: fcntl F_DUPFD and
// F_DUPFD_CLOEXEC give EINVAL, dup gives EPERM), so a "copy" of 0, 1 or 2 is
// a fresh open of its stand-in file instead.
static int stand_in_fds[32];
static int stand_in_count;

static int is_stand_in(int fd)
{
    for (int i = 0; i < stand_in_count; i++) {
        if (stand_in_fds[i] == fd) {
            return 1;
        }
    }
    return 0;
}

static int stand_in(int fd, int cmd, long arg)
{
    (void)arg;
    int copy = fd == 0 ? open("/dev/null", O_RDONLY) : open("/app0/console.txt", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (copy < 0 && fd == 0) {
        copy = open("/app0/boot.txt", O_RDONLY);
    }
    if (copy >= 0 && cmd == F_DUPFD_CLOEXEC) {
        (void)__real_fcntl(copy, F_SETFD, (long)FD_CLOEXEC);
    }
    if (copy >= 0 && fd != 0 && stand_in_count < 32) {
        stand_in_fds[stand_in_count++] = copy;
    }
    char line[96];
    snprintf(line, sizeof line, "title: stand-in for fd %d is fd %d (errno %d)", fd, copy, copy < 0 ? errno : 0);
    breadcrumb(line);
    return copy;
}

int __wrap_fcntl(int fd, int cmd, ...)
{
    va_list ap;
    va_start(ap, cmd);
    long arg = va_arg(ap, long);
    va_end(ap);
    if (cmd != F_DUPFD && cmd != F_DUPFD_CLOEXEC) {
        return __real_fcntl(fd, cmd, arg);
    }
    int result = dup_from(fd, cmd, arg);
    if (result < 0 && fd >= 0 && fd <= 2) {
        return stand_in(fd, cmd, arg);
    }
    return result;
}

// write: .NET's fail-fast message (and anything else printed with plain
// write(1 or 2, ...)) goes to console.txt. --wrap=write in tools/link-title.sh.

ssize_t __wrap_write(int fd, const void *buf, size_t n)
{
    ssize_t result = __real_write(fd, buf, n);
    if (result < 0 && (fd == 1 || fd == 2 || is_stand_in(fd))) {
        static int reported;
        int saved = errno;
        if (reported < 8) {
            char line[96];
            snprintf(line, sizeof line, "title: write(fd %d, %zu bytes) failed errno %d, sent to console fd", fd, n, saved);
            breadcrumb(line);
            reported++;
        }
        if (console_fd >= 0) {
            result = __real_write(console_fd, buf, n);
        }
        if (result < 0) {
            result = (ssize_t)n;  // console output is best-effort: never fail .NET's Console
        }
    }
    return result;
}

// .NET's Console calls SystemNative_InitializeTerminalAndSignalHandling before
// its first write and throws if it fails, which it does on the console (MDK's
// first Console.Error.WriteLine aborted there). A title has no terminal and no
// SIGINT/SIGCHLD to forward, so the failure is logged and reported as success.
// --wrap=SystemNative_InitializeTerminalAndSignalHandling in tools/link-title.sh.
int __real_SystemNative_InitializeTerminalAndSignalHandling(void);

int __wrap_SystemNative_InitializeTerminalAndSignalHandling(void)
{
    errno = 0;
    int ok = __real_SystemNative_InitializeTerminalAndSignalHandling();
    char line[112];
    snprintf(line, sizeof line, "title: InitializeTerminalAndSignalHandling = %d errno %d%s", ok, errno,
             ok ? "" : " (treated as success)");
    breadcrumb(line);
    return 1;
}

// Diagnostics for MDK's data lookup ("MDK data not found" although
// /app0/TRAVERSE/TRAVSPRT.BNI is there): the first stat/lstat calls from .NET
// go to boot.txt with their result. --wrap=SystemNative_Stat/LStat.
int __real_SystemNative_Stat(const char *path, void *output);
int __real_SystemNative_LStat(const char *path, void *output);
static int stat_reports;

static int report_stat(const char *what, const char *path, int result)
{
    if (stat_reports < 30) {
        int saved = errno;
        char line[400];
        snprintf(line, sizeof line, "title: %s(\"%.300s\") = %d errno %d", what, path ? path : "(null)", result,
                 result < 0 ? saved : 0);
        breadcrumb(line);
        stat_reports++;
        errno = saved;
    }
    return result;
}

int __wrap_SystemNative_Stat(const char *path, void *output)
{
    return report_stat("stat", path, __real_SystemNative_Stat(path, output));
}

// lstat on a file (existing or not) fails with EPERM on the console, while
// stat works; .NET's File.Exists uses lstat. Titles have no symlinks, so an
// EPERM from lstat is answered with stat.
int __wrap_SystemNative_LStat(const char *path, void *output)
{
    int result = __real_SystemNative_LStat(path, output);
    if (result < 0 && errno == EPERM) {
        result = __real_SystemNative_Stat(path, output);
        return report_stat("lstat->stat", path, result);
    }
    return report_stat("lstat", path, result);
}

// A crash report of our own in /app0/crash.txt (the console's klog is not
// always reachable): signal, registers and a frame-pointer walk. Offsets for
// symbolizing are address - 0x400000. The runtime installs its own SIGSEGV/
// SIGFPE handlers later and hands faults outside managed code back to these.
static void put(int fd, const char *text)
{
    (void)__real_write(fd, text, strlen(text));
}

static void put_hex(int fd, const char *label, unsigned long value)
{
    char text[48];
    snprintf(text, sizeof text, "%s%016lx\n", label, value);
    put(fd, text);
}

static void crash_handler(int sig, siginfo_t *info, void *context)
{
    ucontext_t *uc = context;
    int fd = open("/app0/crash.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        char text[64];
        snprintf(text, sizeof text, "signal %d code %d\n", sig, info ? info->si_code : 0);
        put(fd, text);
        put_hex(fd, "addr ", (unsigned long)(info ? info->si_addr : 0));
        put_hex(fd, "rip  ", (unsigned long)uc->uc_mcontext.mc_rip);
        put_hex(fd, "rsp  ", (unsigned long)uc->uc_mcontext.mc_rsp);
        put_hex(fd, "rbp  ", (unsigned long)uc->uc_mcontext.mc_rbp);
        put(fd, "frames (return addresses):\n");
        unsigned long rsp = (unsigned long)uc->uc_mcontext.mc_rsp;
        unsigned long *frame = (unsigned long *)uc->uc_mcontext.mc_rbp;
        for (int i = 0; i < 48; i++) {
            unsigned long at = (unsigned long)frame;
            if (at < rsp || at > rsp + 8 * 1024 * 1024 || (at & 7) != 0) {
                break;
            }
            put_hex(fd, "  ", frame[1]);
            unsigned long *next = (unsigned long *)frame[0];
            if (next <= frame) {
                break;
            }
            frame = next;
        }
        put(fd, "stack words that look like title code:\n");
        unsigned long *word = (unsigned long *)rsp;
        for (int i = 0, found = 0; i < 1024 && found < 64; i++) {
            if (word[i] >= 0x400000 && word[i] < 0x10c0000) {
                put_hex(fd, "  ", word[i]);
                found++;
            }
        }
        close(fd);
    }
    breadcrumb("title: crashed, see crash.txt");
    signal(sig, SIG_DFL);
    raise(sig);
}

static void install_crash_handler(void)
{
    static const int sigs[] = { SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGFPE };
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) {
        sigaction(sigs[i], &sa, NULL);
    }
}

__attribute__((constructor)) static void mdk_title_start(void)
{
    breadcrumb("title: start");
    give_standard_fds();
    install_crash_handler();
    (void)sceSystemServiceHideSplashScreen();
}

__attribute__((noreturn)) static void mdk_title_leave(int status)
{
    char line[80];
    snprintf(line, sizeof line, "title: exit status %d, asking the shell to close the title", status);
    breadcrumb(line);
    fflush(NULL);
    (void)sceSystemServiceLoadExec("exit", NULL);
    for (;;) {
        sceKernelUsleep(100000);
    }
}

void catchReturnFromMain(int status)
{
    mdk_title_leave(status);
}

__attribute__((noreturn)) void __wrap_exit(int status)
{
    mdk_title_leave(status);
}

__attribute__((noreturn)) void __wrap__exit(int status)
{
    mdk_title_leave(status);
}

__attribute__((noreturn)) void __wrap__Exit(int status)
{
    mdk_title_leave(status);
}
