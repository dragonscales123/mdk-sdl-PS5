// MDK PS5 - runtime probe (step E1 of PS5_PORT_PLAN.md).
//
// Checks, on the console, what .NET NativeAOT's runtime needs from the
// platform before we spend days building it:
//   1. native ELF TLS (NativeAOT's compiler emits __tls_get_addr / TPOFF
//      accesses; the PS5 toolchain normally uses emulated TLS) in all three
//      models, per thread;
//   2. pthread_kill to a chosen thread with a handler that reads the
//      interrupted rip/rsp from the ucontext (the GC suspends threads this
//      way), for SIGUSR2 and SIGRTMIN;
//   3. reserving big PROT_NONE ranges and committing parts with mprotect
//      (how the GC grows its heap), and how large a reservation succeeds;
//   4. the odds and ends the runtime calls at start (sysconf, clock_gettime,
//      getrlimit, sigaltstack, /proc/self/exe).
//
// Results go to /app0/runtime-probe.txt, flushed per line, so a crash still
// leaves everything up to it. The probe then idles: close it from the PS
// button.

#include <errno.h>
#include <pthread.h>
#include <pthread_np.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>

#include <ps5platform/shm.h> // ps5_vrange_* (direct memory), as rexglue memory_ps5.cpp uses

static FILE *out;

#define LOG(...)                                                                                                       \
    do {                                                                                                               \
        if (out) {                                                                                                     \
            fprintf(out, __VA_ARGS__);                                                                                 \
            fputc('\n', out);                                                                                          \
            fflush(out);                                                                                               \
        }                                                                                                              \
    } while (0)

// ---- 1. TLS ------------------------------------------------------------
__thread int tls_gd = 11;                                                     // general dynamic (default with -fPIC)
static __thread int tls_ld = 22;                                              // local dynamic
__attribute__((tls_model("initial-exec"))) __thread int tls_ie = 33;          // initial exec
__attribute__((tls_model("local-exec"))) static __thread int tls_le = 44;     // local exec
__thread char tls_big[4096];                                                  // a zero-initialised (tbss) block

struct tls_report {
    int gd, ld, ie, le;
    void *agd, *ald, *aie, *ale, *abig;
};

static void tls_read(struct tls_report *r)
{
    r->gd = tls_gd; r->ld = tls_ld; r->ie = tls_ie; r->le = tls_le;
    r->agd = &tls_gd; r->ald = &tls_ld; r->aie = &tls_ie; r->ale = &tls_le; r->abig = tls_big;
}

static void *tls_thread(void *arg)
{
    struct tls_report *r = arg;
    tls_read(r); // must be the initial values, at addresses other than main's
    tls_gd = 1011; tls_ld = 1022; tls_ie = 1033; tls_le = 1044;
    tls_big[4095] = 7;
    return NULL;
}

static void probe_tls(void)
{
    struct tls_report m0, t, m1;
    tls_read(&m0);
    LOG("tls main  : gd=%d ld=%d ie=%d le=%d  &gd=%p &ld=%p &ie=%p &le=%p big=%p", m0.gd, m0.ld, m0.ie, m0.le, m0.agd,
        m0.ald, m0.aie, m0.ale, m0.abig);
    tls_gd = 111; tls_ld = 222; tls_ie = 333; tls_le = 444;
    pthread_t th;
    if (pthread_create(&th, NULL, tls_thread, &t) != 0) {
        LOG("tls FAIL: pthread_create");
        return;
    }
    pthread_join(th, NULL);
    tls_read(&m1);
    LOG("tls main after: gd=%d ld=%d ie=%d le=%d (want 111 222 333 444)", m1.gd, m1.ld, m1.ie, m1.le);
    LOG("tls thread: gd=%d ld=%d ie=%d le=%d  &gd=%p &ld=%p &ie=%p &le=%p big=%p", t.gd, t.ld, t.ie, t.le, t.agd, t.ald,
        t.aie, t.ale, t.abig);
    int ok = t.gd == 11 && t.ld == 22 && t.ie == 33 && t.le == 44 && m1.gd == 111 && m1.ld == 222 && m1.ie == 333 &&
             m1.le == 444 && t.agd != m0.agd && t.aie != m0.aie && t.ale != m0.ale && tls_big[4095] == 0;
    LOG("tls init values (want 11 22 33 44 in both): %s", m0.gd == 11 && m0.ld == 22 && m0.ie == 33 && m0.le == 44 ? "main ok" : "main WRONG");
    extern int mdk_ps5_tls_ready(void);
    LOG("tls image copied in main: %s", mdk_ps5_tls_ready() ? "yes" : "NO");
    LOG("tls %s", ok ? "OK" : "FAIL");
}

// ---- 2. Signals to a thread ------------------------------------------------
static volatile int spin_stop;
static volatile uint64_t seen_rip, seen_rsp;
static volatile int seen_count;

__attribute__((noinline)) static void spin_body(void)
{
    while (!spin_stop) {
        __asm__ volatile("pause");
    }
}
__attribute__((noinline)) static void spin_end(void) {}

static void on_signal(int sig, siginfo_t *info, void *ctx)
{
    int saved = errno;
    ucontext_t *uc = ctx;
    seen_rip = (uint64_t)uc->uc_mcontext.mc_rip;
    seen_rsp = (uint64_t)uc->uc_mcontext.mc_rsp;
    seen_count++;
    errno = saved;
}

static void *spin_thread(void *arg)
{
    spin_body();
    return NULL;
}

static void probe_signal(int sig, const char *name)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    if (sigaction(sig, &sa, NULL) != 0) {
        LOG("signal %s(%d): sigaction failed errno=%d", name, sig, errno);
        return;
    }
    spin_stop = 0;
    seen_count = 0;
    seen_rip = seen_rsp = 0;
    pthread_t th;
    pthread_create(&th, NULL, spin_thread, NULL);
    usleep(20000);
    int rc = pthread_kill(th, sig);
    for (int i = 0; i < 200 && !seen_count; i++) {
        usleep(1000);
    }
    spin_stop = 1;
    pthread_join(th, NULL);
    int in_spin = seen_rip >= (uint64_t)(uintptr_t)spin_body && seen_rip < (uint64_t)(uintptr_t)spin_end;
    LOG("signal %s(%d): pthread_kill=%d handled=%d rip=%#llx (spin %p..%p) rsp=%#llx -> %s", name, sig, rc, seen_count,
        (unsigned long long)seen_rip, (void *)spin_body, (void *)spin_end, (unsigned long long)seen_rsp,
        seen_count && in_spin ? "OK" : "FAIL");
}

// ---- 3. Reserve and commit -------------------------------------------------
static void probe_memory(void)
{
    LOG("page size: %ld", sysconf(_SC_PAGESIZE));
    static const unsigned shifts[] = { 30, 32, 34, 36, 38 }; // 1, 4, 16, 64, 256 GiB
    for (unsigned i = 0; i < sizeof shifts / sizeof shifts[0]; i++) {
        size_t size = (size_t)1 << shifts[i];
        void *p = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p == MAP_FAILED) {
            LOG("reserve %4zu GiB: FAIL errno=%d", size >> 30, errno);
            continue;
        }
        // Commit 64 MiB in the middle and touch every page, as the GC does.
        size_t commit = (size_t)64 << 20;
        char *c = (char *)p + size / 2;
        int rc = mprotect(c, commit, PROT_READ | PROT_WRITE);
        int touched = 0;
        if (rc == 0) {
            for (size_t o = 0; o < commit; o += 16384) {
                c[o] = 1;
            }
            touched = 1;
            // Decommit as the GC does (MADV_DONTNEED, then PROT_NONE).
            madvise(c, commit, MADV_DONTNEED);
            mprotect(c, commit, PROT_NONE);
        }
        LOG("reserve %4zu GiB at %p: commit 64 MiB %s (errno=%d)%s", size >> 30, p, rc == 0 ? "ok" : "FAIL",
            rc == 0 ? 0 : errno, touched ? ", touched" : "");
        munmap(p, size);
    }
    // How much can be committed in total (flexible memory budget), 64 MiB at a time.
    size_t total = 0;
    void *blocks[64];
    int n = 0;
    for (; n < 64; n++) {
        void *p = mmap(NULL, (size_t)64 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (p == MAP_FAILED) {
            break;
        }
        for (size_t o = 0; o < ((size_t)64 << 20); o += 16384) {
            ((char *)p)[o] = 1;
        }
        blocks[n] = p;
        total += (size_t)64 << 20;
    }
    LOG("committed and touched %zu MiB of anonymous memory before failing (cap 4096)", total >> 20);
    while (n--) {
        munmap(blocks[n], (size_t)64 << 20);
    }
}

// ---- 3b. Direct memory through the platform layer --------------------------
// The GC's OS layer (VirtualReserve/Commit/Decommit/Release) maps onto these.
static void probe_vrange(void)
{
    static const unsigned shifts[] = { 30, 34, 36, 38 }; // 1, 16, 64, 256 GiB
    for (unsigned i = 0; i < sizeof shifts / sizeof shifts[0]; i++) {
        size_t size = (size_t)1 << shifts[i];
        void *p = NULL;
        int rc = ps5_vrange_reserve(size, NULL, (size_t)64 << 10, &p);
        if (rc != 0 || !p) {
            LOG("vrange reserve %4zu GiB: FAIL rc=%#x", size >> 30, (unsigned)rc);
            continue;
        }
        size_t commit = (size_t)64 << 20;
        char *c = (char *)p + size / 2;
        int rc_c = ps5_vrange_commit(c, commit, PROT_READ | PROT_WRITE);
        int zero1 = 1, zero2 = 1, rc_d = -1, rc_c2 = -1;
        if (rc_c == 0) {
            for (size_t o = 0; o < commit; o += 16384) {
                zero1 &= c[o] == 0;
                c[o] = 1;
            }
            rc_d = ps5_vrange_decommit(c, commit);
            rc_c2 = ps5_vrange_commit(c, commit, PROT_READ | PROT_WRITE);
            if (rc_c2 == 0) {
                for (size_t o = 0; o < commit; o += 16384) {
                    zero2 &= c[o] == 0;
                }
                ps5_vrange_decommit(c, commit);
            }
        }
        int rc_r = ps5_vrange_release(p, size);
        LOG("vrange reserve %4zu GiB at %p: commit=%#x zeroed=%d decommit=%#x recommit=%#x rezeroed=%d release=%#x",
            size >> 30, p, (unsigned)rc_c, zero1, (unsigned)rc_d, (unsigned)rc_c2, zero2, (unsigned)rc_r);
    }
    // One 256 MiB commit (probe 2's budget test failed its first 256 MiB step).
    {
        void *q = NULL;
        if (ps5_vrange_reserve((size_t)1 << 30, NULL, (size_t)64 << 10, &q) == 0 && q) {
            int rc = ps5_vrange_commit((char *)q + ((size_t)256 << 20), (size_t)256 << 20, PROT_READ | PROT_WRITE);
            LOG("vrange: one 256 MiB commit rc=%#x", (unsigned)rc);
            if (rc == 0) {
                ps5_vrange_decommit((char *)q + ((size_t)256 << 20), (size_t)256 << 20);
            }
            ps5_vrange_release(q, (size_t)1 << 30);
        }
    }
    // The direct-memory budget: commit 64 MiB at a time inside one 64 GiB reservation (cap 12 GiB).
    void *p = NULL;
    size_t span = (size_t)64 << 30, step = (size_t)64 << 20, total = 0;
    if (ps5_vrange_reserve(span, NULL, (size_t)64 << 10, &p) == 0 && p) {
        for (; total < ((size_t)12 << 30); total += step) {
            char *c = (char *)p + total;
            int rc = ps5_vrange_commit(c, step, PROT_READ | PROT_WRITE);
            if (rc != 0) {
                LOG("vrange: commit at +%zu MiB failed rc=%#x", total >> 20, (unsigned)rc);
                break;
            }
            for (size_t o = 0; o < step; o += 16384) {
                c[o] = 1;
            }
        }
        LOG("vrange: committed and touched %zu MiB before failing (cap 12288)", total >> 20);
        if (total) {
            ps5_vrange_decommit(p, total);
        }
        ps5_vrange_release(p, span);
    } else {
        LOG("vrange: 64 GiB reservation for the budget test failed");
    }
}

// ---- 4. Odds and ends ------------------------------------------------------
static void probe_misc(void)
{
    LOG("cpus: onln=%ld conf=%ld", sysconf(_SC_NPROCESSORS_ONLN), sysconf(_SC_NPROCESSORS_CONF));
    struct timespec ts;
    LOG("clock_gettime MONOTONIC=%d REALTIME=%d", clock_gettime(CLOCK_MONOTONIC, &ts), clock_gettime(CLOCK_REALTIME, &ts));
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl) == 0) {
        LOG("rlimit stack cur=%#llx max=%#llx", (unsigned long long)rl.rlim_cur, (unsigned long long)rl.rlim_max);
    } else {
        LOG("getrlimit(STACK) failed errno=%d", errno);
    }
    stack_t ss;
    static char altstack[65536];
    ss.ss_sp = altstack;
    ss.ss_size = sizeof altstack;
    ss.ss_flags = 0;
    LOG("sigaltstack=%d errno=%d", sigaltstack(&ss, NULL), errno);
    char buf[512];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof buf - 1);
    LOG("readlink(/proc/self/exe)=%zd%s", len, len < 0 ? " (expected: no /proc)" : "");
    pthread_attr_t attr;
    void *stack_addr = NULL;
    size_t stack_size = 0;
    if (pthread_attr_init(&attr) == 0 && pthread_attr_get_np(pthread_self(), &attr) == 0 &&
        pthread_attr_getstack(&attr, &stack_addr, &stack_size) == 0) {
        LOG("main thread stack %p size %#zx", stack_addr, stack_size);
    } else {
        LOG("pthread_attr_get_np failed");
    }
}

int main(int argc, char **argv)
{
    out = fopen("/app0/runtime-probe.txt", "w");
    LOG("MDK PS5 runtime probe 3");
    probe_misc();
    probe_tls();
    probe_signal(SIGUSR2, "SIGUSR2");
#ifdef SIGRTMIN
    probe_signal(SIGRTMIN, "SIGRTMIN");
#endif
    probe_memory();
    probe_vrange();
    LOG("done");
    if (out) {
        fclose(out);
        out = NULL;
    }
    for (;;) {
        sleep(1);
    }
}
