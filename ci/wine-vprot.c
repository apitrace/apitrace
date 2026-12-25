/*
 * LD_PRELOAD library to reduce the memory used by processes with ASan under
 * WINE, from over 4 GiB to tens of MiB each.
 *
 * WINE has a byte for each page of address space (set_page_vprot in
 * dlls/ntdll/unix/virtual.c), including those merely reserved, and ASan
 * reserves 16 TiB for its shadow memory.  So WINE fills 4 GiB, in blocks of
 * 1 MiB, nearly all with the same value.  This maps the same copy-on-write
 * block for them instead.
 *
 * Used by ci/build-mingw.sh.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* WINE's pages_vprot blocks */
#define BLOCK (1 << 20)

/* Not a loop, as compilers would turn it into a call to memset. */
static inline void
fill(void *d, int c, size_t n)
{
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
}

static int
from_ntdll(void *addr)
{
    Dl_info info;
    const char *s;
    return dladdr(addr, &info) && info.dli_fname &&
           (s = strrchr(info.dli_fname, '/')) && !strcmp(s, "/ntdll.so");
}

/* WINE holds its virtual memory lock when calling this. */
static int
map_block(void *d, unsigned char c)
{
    static int fds[4] = {-1, -1, -1, -1};
    if (fds[c] < 0) {
        int fd = memfd_create("vprot", MFD_CLOEXEC);
        void *p;
        if (fd < 0) {
            return 0;
        }
        if (ftruncate(fd, BLOCK) ||
            (p = mmap(NULL, BLOCK, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED) {
            close(fd);
            return 0;
        }
        fill(p, c, BLOCK);
        munmap(p, BLOCK);
        fds[c] = fd;
    }
    return mmap(d, BLOCK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED | MAP_NORESERVE,
                fds[c], 0) != MAP_FAILED;
}

void *
memset(void *d, int c, size_t n)
{
    /* Pages reserved with PAGE_NOACCESS are 0, and with PAGE_READWRITE are 3 */
    if (n == BLOCK && ((uintptr_t)d & 4095) == 0 && ((unsigned char)c == 0 || (unsigned char)c == 3) &&
        from_ntdll(__builtin_return_address(0)) && map_block(d, c)) {
        return d;
    }
    fill(d, c, n);
    return d;
}
