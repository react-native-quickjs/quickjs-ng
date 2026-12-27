/*
 * JIT for the register VM: what it asks of the system, on Windows.
 *
 * The JIT and WebAssembly are written against a few functions of POSIX. Here they are for Windows, as far as those two use them and no further:
 * memory, threads and the files with saved code. To be included behind the system's headers.
 */
#ifndef QUICKJS_JIT_WIN_H
#define QUICKJS_JIT_WIN_H
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* names of ours that these headers define as well */
#undef DELETE
#undef IN
#undef OUT
#undef CONST
#undef VOID
#undef THIS
#undef small
#undef near
#undef far
#undef min
#undef max

/* ---- memory ---- */

/* A range is reserved whole and given back whole. Pages get memory when they are first made accessible, and are zero then. */
#define PROT_NONE       0
#define PROT_READ       1
#define PROT_WRITE      2
#define PROT_EXEC       4
#define MAP_PRIVATE     2
#define MAP_FIXED       0x10
#define MAP_ANONYMOUS   0x20
#define MAP_FAILED      ((void *)-1)

static inline DWORD jwin_prot(int prot)
{
    return prot & PROT_EXEC ? PAGE_EXECUTE_READ : prot & PROT_WRITE ? PAGE_READWRITE : prot & PROT_READ ? PAGE_READONLY : PAGE_NOACCESS;
}

static inline int64_t jwin_pread(int fd, void *p, size_t n, int64_t at)
{
    size_t done = 0;

    if (_lseeki64(fd, at, SEEK_SET) != at)
        return -1;
    while (done < n) {
        int k = _read(fd, (char *)p + done, n - done > (1u << 30) ? 1u << 30 : (unsigned)(n - done));

        if (k < 0)
            return -1;
        if (k == 0)
            break;
        done += (size_t)k;
    }
    return (int64_t)done;
}

static inline int64_t jwin_pwrite(int fd, const void *p, size_t n, int64_t at)
{
    size_t done = 0;

    if (_lseeki64(fd, at, SEEK_SET) != at)
        return -1;
    while (done < n) {
        int k = _write(fd, (const char *)p + done, n - done > (1u << 30) ? 1u << 30 : (unsigned)(n - done));

        if (k <= 0)
            return -1;
        done += (size_t)k;
    }
    return (int64_t)done;
}

/* Nothing is mapped from a file: it is read. Code never runs from one, so that a request for it fails and the caller copies the code. In a range that
   is there already, MAP_FIXED clears the pages. An address asked for that is taken gives any other. */
static inline void *mmap(void *at, size_t size, int prot, int flags, int fd, int64_t off)
{
    void *p;

    if (fd >= 0 && (prot & PROT_EXEC))
        return MAP_FAILED;
    if (flags & MAP_FIXED) {
        DWORD old;

        if (fd >= 0 || !VirtualProtect(at, size, PAGE_READWRITE, &old))
            return MAP_FAILED;
        memset(at, 0, size);
        return VirtualProtect(at, size, jwin_prot(prot), &old) ? at : MAP_FAILED;
    }
    if (prot == PROT_NONE) {
        p = VirtualAlloc(at, size, MEM_RESERVE, PAGE_NOACCESS);
        if (p == NULL && at != NULL)
            p = VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS);
        return p != NULL ? p : MAP_FAILED;
    }
    p = VirtualAlloc(at, size, MEM_RESERVE | MEM_COMMIT, fd >= 0 ? PAGE_READWRITE : jwin_prot(prot));
    if (p == NULL)
        return MAP_FAILED;
    if (fd >= 0) {
        DWORD old;

        if (jwin_pread(fd, p, size, off) < 0 || !VirtualProtect(p, size, jwin_prot(prot), &old)) {
            VirtualFree(p, 0, MEM_RELEASE);
            return MAP_FAILED;
        }
    }
    return p;
}

static inline int munmap(void *p, size_t size)
{
    (void)size;
    return VirtualFree(p, 0, MEM_RELEASE) ? 0 : -1;
}

/* Pages that have memory keep what is in them. */
static inline int mprotect(void *p, size_t size, int prot)
{
    if (size == 0)
        return 0;
    if (VirtualAlloc(p, size, MEM_COMMIT, jwin_prot(prot)) == NULL)
        return -1;
    if (prot & PROT_EXEC)
        FlushInstructionCache(GetCurrentProcess(), p, size);
    return 0;
}

#define _SC_PAGESIZE            1
#define _SC_NPROCESSORS_ONLN    2
static inline long sysconf(int what)
{
    SYSTEM_INFO si;

    GetSystemInfo(&si);
    return what == _SC_PAGESIZE ? (long)si.dwPageSize : (long)si.dwNumberOfProcessors;
}

/* ---- files ---- */

#ifndef O_CLOEXEC
#define O_CLOEXEC       (_O_NOINHERIT | _O_BINARY)
#endif
#define jwin_open(name, flags, ...)     _open(name, (flags) | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE)

/* The new file takes the place of one that has the name already. */
static inline int jwin_rename(const char *from, const char *to) { return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1; }

static inline uint64_t jwin_now(void)
{
    LARGE_INTEGER f, t;

    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (uint64_t)(t.QuadPart / f.QuadPart) * 1000000000u + (uint64_t)(t.QuadPart % f.QuadPart) * 1000000000u / (uint64_t)f.QuadPart;
}

/* ---- threads ---- */

/* Under names of their own, because a system may have a library with the usual ones. */
typedef struct { HANDLE h; DWORD id; } jwin_thread;
typedef struct { SIZE_T stack; } jwin_attr;
#undef PTHREAD_MUTEX_INITIALIZER
#define PTHREAD_MUTEX_INITIALIZER   SRWLOCK_INIT
#define pthread_t                   jwin_thread
#define pthread_attr_t              jwin_attr
#define pthread_mutex_t             SRWLOCK
#define pthread_cond_t              CONDITION_VARIABLE
#define pthread_mutex_init(m, a)    InitializeSRWLock(m)
#define pthread_mutex_destroy(m)    ((void)(m))
#define pthread_mutex_lock(m)       AcquireSRWLockExclusive(m)
#define pthread_mutex_unlock(m)     ReleaseSRWLockExclusive(m)
#define pthread_cond_init(c, a)     InitializeConditionVariable(c)
#define pthread_cond_destroy(c)     ((void)(c))
#define pthread_cond_signal(c)      WakeConditionVariable(c)
#define pthread_cond_broadcast(c)   WakeAllConditionVariable(c)
#define pthread_cond_wait(c, m)     ((void)SleepConditionVariableSRW(c, m, INFINITE, 0))
#define pthread_self()              ((jwin_thread){ NULL, GetCurrentThreadId() })
#define pthread_equal(a, b)         jwin_same(a, b)
#define pthread_attr_init(a)        ((void)((a)->stack = 0))
#define pthread_attr_destroy(a)     ((void)(a))
#define pthread_attr_setstacksize(a, n) ((void)((a)->stack = (n)))
#define pthread_create(t, a, f, o)  jwin_start(t, a, f, o)
#define pthread_join(t, r)          jwin_join(t)

static inline int jwin_same(jwin_thread a, jwin_thread b) { return a.id == b.id; }

typedef struct { void *(*run)(void *); void *arg; } JWinStart;

static inline unsigned __stdcall jwin_main(void *arg)
{
    JWinStart s = *(JWinStart *)arg;

    free(arg);
    s.run(s.arg);
    return 0;
}

static inline int jwin_start(jwin_thread *t, const jwin_attr *a, void *(*run)(void *), void *arg)
{
    JWinStart *s = malloc(sizeof(*s));
    unsigned id = 0;

    if (s == NULL)
        return ENOMEM;
    s->run = run;
    s->arg = arg;
    t->h = (HANDLE)_beginthreadex(NULL, (unsigned)a->stack, jwin_main, s, STACK_SIZE_PARAM_IS_A_RESERVATION, &id);
    t->id = id;
    if (t->h == NULL) {
        free(s);
        return EAGAIN;
    }
    return 0;
}

static inline void jwin_join(jwin_thread t)
{
    WaitForSingleObject(t.h, INFINITE);
    CloseHandle(t.h);
}
#endif /* _WIN32 */
#endif /* QUICKJS_JIT_WIN_H */
