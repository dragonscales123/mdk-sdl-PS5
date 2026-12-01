# MDK PS5 - answers for the configure checks that run a program (they can't
# run while cross-compiling). Exit code 0 = works on the console.
set(HAVE_PROCFS_STATM_EXITCODE 1 CACHE STRING "no /proc on the PS5")
set(HAVE_SCHED_GETCPU_EXITCODE 1 CACHE STRING "not relied on")
set(HAVE_SHM_OPEN_THAT_WORKS_WELL_ENOUGH_WITH_MMAP_EXITCODE 1 CACHE STRING "shm views go through direct memory")
set(HAVE_CLOCK_MONOTONIC_EXITCODE 0 CACHE STRING "runtime probe: works")
set(HAVE_CLOCK_REALTIME_EXITCODE 0 CACHE STRING "runtime probe: works")

# PS5 headers are FreeBSD 9-era: no netinet/tcp_var.h layout System.Native
# expects (network statistics are stubbed), no glibc-style CPU_ALLOC sets
# (thread affinity is left to the system).
set(HAVE_NETINET_TCP_VAR_H 0 CACHE INTERNAL "PS5")
set(HAVE_PTHREAD_SETAFFINITY_NP 0 CACHE INTERNAL "PS5")
set(HAVE_SCHED_SETAFFINITY 0 CACHE INTERNAL "PS5")

# The platform layer's readdir (ps5_readdir, bound by PS5_Vulkan's link
# recipe) fills d_name and d_type but leaves d_namlen at 0: System.Native
# measures names itself instead (hello 1 listed /app0 as empty).
set(HAVE_DIRENT_NAME_LEN 0 CACHE INTERNAL "PS5")
