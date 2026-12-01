// MDK PS5 - libc functions .NET's System.Native calls that no console module
// exports. None of them is reachable from the game (child processes, users and
// groups, FIFOs, device nodes); each fails the way a system without the
// feature does, so a managed caller gets an ordinary exception. pipe2 and
// posix_fadvise get working versions. tools/link-title.sh keeps these names
// local (a title may not export symbols).

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <netdb.h>
#include <pwd.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

int pipe2(int fds[2], int flags)
{
    if (pipe(fds) != 0) {
        return -1;
    }
    for (int i = 0; i < 2; i++) {
        if ((flags & O_CLOEXEC) && fcntl(fds[i], F_SETFD, FD_CLOEXEC) != 0) {
            goto fail;
        }
        if ((flags & O_NONBLOCK) && fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL) | O_NONBLOCK) != 0) {
            goto fail;
        }
    }
    return 0;
fail:
    close(fds[0]);
    close(fds[1]);
    return -1;
}

int posix_fadvise(int fd, off_t offset, off_t len, int advice)
{
    (void)fd; (void)offset; (void)len; (void)advice;
    return 0; // advice only
}

int mknod(const char *path, mode_t mode, dev_t dev)
{
    (void)path; (void)mode; (void)dev;
    errno = ENOSYS;
    return -1;
}

int mkfifo(const char *path, mode_t mode)
{
    (void)path; (void)mode;
    errno = ENOSYS;
    return -1;
}

char *mkdtemp(char *path_template)
{
    (void)path_template;
    errno = ENOSYS;
    return NULL;
}

int setgid(gid_t gid)
{
    (void)gid;
    errno = EPERM;
    return -1;
}

int waitid(idtype_t idtype, id_t id, siginfo_t *info, int options)
{
    (void)idtype; (void)id; (void)info; (void)options;
    errno = ECHILD; // no child processes on the console
    return -1;
}

int getpwnam_r(const char *name, struct passwd *pwd, char *buf, size_t size, struct passwd **result)
{
    (void)name; (void)pwd; (void)buf; (void)size;
    *result = NULL;
    return 0; // not found
}

int getgrgid_r(gid_t gid, struct group *grp, char *buf, size_t size, struct group **result)
{
    (void)gid; (void)grp; (void)buf; (void)size;
    *result = NULL;
    return 0; // not found
}

int setgrent(void)
{
    return 0;
}
void endgrent(void) {}
struct group *getgrent(void)
{
    return NULL;
}

pid_t fork(void)
{
    errno = ENOSYS; // no child processes on the console
    return -1;
}

pid_t vfork(void)
{
    errno = ENOSYS;
    return -1;
}

int statfs(const char *path, struct statfs *buf)
{
    (void)path; (void)buf;
    errno = ENOSYS;
    return -1;
}

int fstatfs(int fd, struct statfs *buf)
{
    (void)fd; (void)buf;
    errno = ENOSYS;
    return -1;
}

int lchflags(const char *path, unsigned long flags)
{
    (void)path; (void)flags;
    errno = ENOSYS;
    return -1;
}

// What .NET asks: name and path length limits (the console's own pathconf is not exported to titles).
long pathconf(const char *path, int name)
{
    (void)path;
    switch (name) {
    case _PC_NAME_MAX:
        return NAME_MAX;
    case _PC_PATH_MAX:
        return PATH_MAX;
    case _PC_LINK_MAX:
        return LINK_MAX;
    default:
        errno = EINVAL;
        return -1;
    }
}

const char *gai_strerror(int code)
{
    (void)code;
    return "name resolution error";
}

// Network interfaces by name (IPv6 scope ids, packet information): none a title can name.
unsigned int if_nametoindex(const char *name)
{
    (void)name;
    errno = ENXIO;
    return 0;
}

// getcwd: libSceLibcInternal's export jumps to an unmapped address from a
// title (first MDK crash, under Path.GetFullPath). A title cannot chdir and
// /app0 is its folder, so that is the working directory.
char *getcwd(char *buf, size_t size)
{
    static const char cwd[] = "/app0";
    if (buf == NULL) {
        size_t n = size > sizeof cwd ? size : sizeof cwd;
        buf = malloc(n);
        if (buf == NULL) { errno = ENOMEM; return NULL; }
        size = n;
    }
    if (size == 0) { errno = EINVAL; return NULL; }
    if (size < sizeof cwd) { errno = ERANGE; return NULL; }
    memcpy(buf, cwd, sizeof cwd);
    return buf;
}

// isatty: no console module exports it; a title has no terminals.
int isatty(int fd)
{
    struct stat st;
    errno = fstat(fd, &st) == 0 ? ENOTTY : EBADF;
    return 0;
}

// getnameinfo: no console module exports it; reverse lookups always fail.
int getnameinfo(const struct sockaddr *sa, socklen_t salen, char *host, size_t hostlen,
                char *serv, size_t servlen, int flags)
{
    (void)sa; (void)salen; (void)host; (void)hostlen; (void)serv; (void)servlen; (void)flags;
    return EAI_FAIL;
}
