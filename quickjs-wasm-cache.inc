/*
 * WebAssembly: machine code kept from one run of the program to the next. Included by quickjs-wasm-rt.inc, in engines that compile.
 *
 * What a module was compiled to is written to a file, or given to the host. The code has no addresses in it, so the file is mapped and runs as
 * it is. The name of the file is a checksum of everything the code depends on: the bytes of the module, the compiler, the processor.
 *
 * The contents of the file are executed. The checksum in it finds damage, but not malice: who may write to the folder may run code in this
 * process. So the folder and the files have to belong to this user, and nobody else may write to them.
 *
 * Files are never changed. A new one is written under a name of its own and then gets the final name, so another process sees all of it or none.
 */
#if !defined(_WIN32)
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#endif

#define JW_CACHE_MAGIC  0x3143455341574a51ull
#define JW_CACHE_LEAST  8192            /* bytes of code in a module; less is compiled sooner than a file is found */

typedef struct JWCacheHead {
    uint8_t sum[32];                /* of everything behind it */
    uint64_t magic, total;          /* total: the length of the file */
    uint8_t key[32];
    uint32_t nfuncs, pad;
    uint64_t code, size;            /* where the code is; the offsets of the functions are right behind this */
} JWCacheHead;

static size_t jw_cache_code_at(uint32_t n) { return (sizeof(JWCacheHead) + (size_t)n * 4 + 63) & ~(size_t)63; }

/* The processor's abilities the compiler makes use of. */
static uint32_t jw_cpu_features(void)
{
#if JJ_X64
    return (uint32_t)(__builtin_cpu_supports("sse4.2") != 0) | (uint32_t)(__builtin_cpu_supports("popcnt") != 0) << 1;
#else
    return 0;
#endif
}

static void jw_cache_key(const JWModule *m, uint8_t key[32])
{
    struct { uint8_t sum[32]; uint32_t v[4]; char id[80]; } k;

    memset(&k, 0, sizeof(k));
    jw_blake2b(k.sum, m->bytes, m->len);
    k.v[0] = JW_LAYOUT_VERSION;
    k.v[1] = JW_ARCH;
    k.v[2] = jw_cpu_features();
    k.v[3] = (uint32_t)sizeof(JWInstance);
    snprintf(k.id, sizeof(k.id), "%s", jw_build_id);
    jw_blake2b(key, (const uint8_t *)&k, sizeof(k));
}

static void jw_cache_name(const uint8_t key[32], char name[72])
{
    int i;

    for (i = 0; i < 32; i++)
        snprintf(name + 2 * i, 3, "%02x", key[i]);
    memcpy(name + 64, ".jwc", 5);
}

/* Is this a file of ours that is whole? */
static int jw_cache_good(const uint8_t *p, size_t len, const uint8_t key[32], uint32_t n)
{
    const uint32_t *offs = (const uint32_t *)(const void *)(p + sizeof(JWCacheHead));
    JWCacheHead h;
    uint8_t sum[32];
    uint32_t i;

    if (len < sizeof(h))
        return 0;
    memcpy(&h, p, sizeof(h));
    if (h.magic != JW_CACHE_MAGIC || h.total != len || memcmp(h.key, key, 32) != 0 || h.nfuncs != n || h.code != jw_cache_code_at(n) ||
        h.code > len || h.size != len - h.code)
        return 0;
    jw_blake2b(sum, p + 32, len - 32);
    if (memcmp(sum, h.sum, 32) != 0)
        return 0;
    for (i = 0; i < n; i++)
        if (offs[i] != JW_NO_CODE && (offs[i] >= h.size || (offs[i] & 15) != 0))
            return 0;
    return 1;
}

#if !defined(_WIN32)
/* A file nobody else can have written. -1: there is none. */
static int jw_cache_open(int dir, const char *name, size_t *len)
{
    int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;

    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 022) != 0 || st.st_size <= 0 ||
        st.st_size > INT32_MAX) {
        close(fd);
        return -1;
    }
    *len = (size_t)st.st_size;
    return fd;
}
#endif

/* The code is in `p`, which was checked. Copy it to code memory. */
static int jw_cache_copy(JWStore *st, JWCodes *c, const uint8_t *p, uint32_t n)
{
    size_t at = jw_cache_code_at(n);
    JWCacheHead h;

    memcpy(&h, p, sizeof(h));
    if (h.size == 0 || (c->offs_own = malloc(((size_t)n + 1) * 4)) == NULL)
        return 0;
    c->block = jw_install(st, p + at, (uint32_t)h.size);
    if (c->block == NULL) {
        free(c->offs_own);
        c->offs_own = NULL;
        return 0;
    }
    memcpy(c->offs_own, p + sizeof(h), (size_t)n * 4);
    c->offs = c->offs_own;
    c->base = c->block;
    c->size = (uint32_t)h.size;
    return 1;
}

/* Look for the code of the module. 1: it has it now. */
static int jw_cache_load(JWStore *st, JWModule *m, const uint8_t key[32])
{
    uint32_t n = m->nfuncs - m->nimpf;
    JWCodes *c = m->code;
    char name[72];
    uint8_t *p;
    size_t len = 0;
    int ok;

    jw_cache_name(key, name);
    if (st->cache.load != NULL) {
        p = st->cache.load(st->cache.opaque, name, &len);
        ok = p != NULL && ((uintptr_t)p & 7) == 0 && jw_cache_good(p, len, key, n) && jw_cache_copy(st, c, p, n);
        free(p);
        return ok;
    }
#if defined(_WIN32)
    return 0;
#else
    int fd;

    if (st->cache_dir < 0 || (fd = jw_cache_open(st->cache_dir, name, &len)) < 0)
        return 0;
    p = mmap(NULL, len, PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, 0);
    ok = p != MAP_FAILED;
    if (!ok)                        /* the system lets no file of this folder be executed */
        p = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (p == MAP_FAILED)
        return 0;
    if (!jw_cache_good(p, len, key, n)) {
        munmap(p, len);
        return 0;
    }
    if (!ok) {
        ok = jw_cache_copy(st, c, p, n);
        munmap(p, len);
        return ok;
    }
    c->map = p;
    c->maplen = len;
    c->offs = (const uint32_t *)(const void *)(p + sizeof(JWCacheHead));
    c->base = p + jw_cache_code_at(n);
    c->size = (uint32_t)((const JWCacheHead *)(const void *)p)->size;
#if JJ_ARM64
    __builtin___clear_cache((char *)p, (char *)p + len);
#endif
    return 1;
#endif
}

static int jw_cache_on(const JWStore *st) { return st->cache_dir >= 0 || st->cache.load != NULL || st->cache.store != NULL; }

/* An empty image for `n` functions and `size` bytes of code, or NULL. */
static uint8_t *jw_cache_image(uint32_t n, size_t size)
{
    size_t at = jw_cache_code_at(n);

    return at + size > INT32_MAX ? NULL : calloc(1, at + size);
}

/* The offsets and the code are in the image: finish it and put it away. From any thread. Nothing depends on whether this works. */
static void jw_cache_store(const JWCacheJob *job, uint8_t *p, uint32_t n, size_t size)
{
    size_t len = jw_cache_code_at(n) + size;
    char name[72];
    JWCacheHead h;

    memset(&h, 0, sizeof(h));
    h.magic = JW_CACHE_MAGIC;
    h.total = len;
    h.nfuncs = n;
    h.code = len - size;
    h.size = size;
    memcpy(h.key, job->key, 32);
    memcpy(p, &h, sizeof(h));
    jw_blake2b(p, p + 32, len - 32);
    jw_cache_name(job->key, name);
    if (job->cache.store != NULL)
        job->cache.store(job->cache.opaque, name, p, len);
#if !defined(_WIN32)
    static uint32_t made;
    char tmp[112];
    size_t at;
    int fd;

    if (job->dir < 0)
        return;
    snprintf(tmp, sizeof(tmp), "%s.%ld.%u.tmp", name, (long)getpid(), __atomic_fetch_add(&made, 1, __ATOMIC_RELAXED));
    fd = openat(job->dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    for (at = 0; at < len;) {
        ssize_t k = write(fd, p + at, len - at);

        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            break;
        at += (size_t)k;
    }
    if (close(fd) != 0 || at != len || renameat(job->dir, tmp, job->dir, name) != 0)
        unlinkat(job->dir, tmp, 0);
#endif
}

/* What the thread needs to put the code of a module away. 0: it is not to be kept. */
static int jw_cache_job(const JWStore *st, JWCacheJob *job, const uint8_t key[32])
{
    memset(job, 0, sizeof(*job));
    job->dir = -1;
#if !defined(_WIN32)
    if (st->cache_dir >= 0)
        job->dir = fcntl(st->cache_dir, F_DUPFD_CLOEXEC, 0);
#endif
    job->cache = st->cache;
    memcpy(job->key, key, 32);
    return job->dir >= 0 || job->cache.store != NULL;
}
static void jw_cache_job_end(JWCacheJob *job)
{
#if !defined(_WIN32)
    if (job->dir >= 0)
        close(job->dir);
#endif
    job->dir = -1;
}

#if defined(_WIN32)
/* Who may write to a folder is not found out here: JS_SetWasmCache is for programs that know a safe place. */
int JS_SetWasmCacheDir(JSRuntime *rt, const char *dir) { return rt->wasm != NULL && dir == NULL ? 0 : -1; }
#else
int JS_SetWasmCacheDir(JSRuntime *rt, const char *dir)
{
    JWStore *w = rt->wasm;
    struct stat st;
    int fd;

    if (w == NULL)
        return -1;
    if (w->cache_dir >= 0)
        close(w->cache_dir);
    w->cache_dir = -1;
    if (dir == NULL)
        return 0;
    if (mkdir(dir, 0700) != 0 && errno != EEXIST)
        return -1;
    fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || st.st_uid != geteuid() || (st.st_mode & 022) != 0) {
        close(fd);
        return -1;
    }
    w->cache_dir = fd;
    return 0;
}
#endif

int JS_SetWasmCache(JSRuntime *rt, const JSWasmCache *cache)
{
    if (rt->wasm == NULL)
        return -1;
    if (cache != NULL)
        rt->wasm->cache = *cache;
    else
        memset(&rt->wasm->cache, 0, sizeof(rt->wasm->cache));
    return 0;
}
