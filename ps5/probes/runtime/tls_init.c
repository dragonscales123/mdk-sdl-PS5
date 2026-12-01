// MDK PS5 - initialise native ELF TLS, which the console's loader leaves at zero.
//
// The PS5 loader sizes the title's static TLS block from PT_TLS (memsz) and
// places it right, but never copies the initialisation image (.tdata) into
// it: every thread's TLS starts as zeros (runtime probe 2). .NET's runtime
// has non-zero thread-locals (its per-thread record starts with a -1 "top of
// stack" marker), so each thread copies the image in itself before any other
// code runs on it:
//   - the main thread from .preinit_array (before every constructor);
//   - other threads in a trampoline: the title's objects call
//     mdk_pthread_create (the build renames their pthread_create with
//     objcopy), which starts the thread through mdk_thread_start and then
//     the real pthread_create (the platform layer's wrap).
//
// The patched layout puts .tdata.mdk_anchor first in .tdata, so the anchor's
// address is the start of this thread's block, and provides the image's
// addresses as ordinary symbols (__mdk_tdata_image, __mdk_tdata_image_end).

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

__attribute__((section(".tdata.mdk_anchor"), used, aligned(16))) __thread unsigned char mdk_tls_anchor = 0xA5;

extern char __mdk_tdata_image[] __attribute__((visibility("hidden")));
extern char __mdk_tdata_image_end[] __attribute__((visibility("hidden")));

void mdk_ps5_tls_init(void)
{
    memcpy(&mdk_tls_anchor, __mdk_tdata_image, (size_t)(__mdk_tdata_image_end - __mdk_tdata_image));
}

// Whether this thread's TLS was initialised (the anchor's image value is 0xA5).
int mdk_ps5_tls_ready(void)
{
    return mdk_tls_anchor == 0xA5;
}

__attribute__((section(".preinit_array"), used)) static void (*const mdk_tls_preinit)(void) = mdk_ps5_tls_init;

struct mdk_thread_start {
    void *(*start)(void *);
    void *arg;
};

static void *mdk_thread_start(void *p)
{
    mdk_ps5_tls_init();
    struct mdk_thread_start s = *(struct mdk_thread_start *)p;
    free(p);
    return s.start(s.arg);
}

int mdk_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg)
{
    struct mdk_thread_start *s = malloc(sizeof *s);
    if (!s) {
        return 12; // ENOMEM
    }
    s->start = start;
    s->arg = arg;
    int rc = pthread_create(thread, attr, mdk_thread_start, s);
    if (rc != 0) {
        free(s);
    }
    return rc;
}
