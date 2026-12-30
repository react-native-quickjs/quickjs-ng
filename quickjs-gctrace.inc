/* A record of every stop that memory causes, for measurements (QJS_GC_TRACE, off in every build that ships): when it began, how long it took, which part
   took how much of it, what was looked at and freed. The time of a part is without that of the parts in it. A stop is the outermost part; one shorter than
   GT_MIN_NS is only counted. The file named by the variable QJS_GC_TRACE gets one line for each, and is read by tests/gc/report.py. */
enum { GT_PIN, GT_UNPIN, GT_RECONCILE, GT_ONE_TREE, GT_NURSERY, GT_YOUNG, GT_COUNT, GT_SCAN, GT_FREE, GT_FULL_REST, GT_ZERO, GT_FINAL, GT_TABLE, GT_COPY, GT_SYSTEM, GT_PIECE, GT_KINDS };
#if QJS_GC_TRACE
#define GT_MIN_NS 2000
static const char *const gt_names[GT_KINDS] = { "pin", "unpin", "reconcile", "one-tree", "nursery", "young", "full-count", "full-scan", "full-free", "full-rest", "zero-list",
                                                "finalizer", "table", "copy", "system", "piece" };
typedef struct GTStop { uint64_t at, len, looked, freed, size0, size1; uint32_t part[GT_KINDS]; int mark; } GTStop;
static _Thread_local struct {
    GTStop *v, cur;
    size_t n, cap;
    uint64_t t, small_n, small_t, count0;
    int stk[64], sp, mark;
} gt;
static uint64_t gt_tsc0, gt_ns0;
static const char *gt_path;

static uint64_t gt_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec; }

/* The marks of the program and the stops of the thread that ends the process. */
static void gt_write(void)
{
    double k = (double)(gt_ns() - gt_ns0) / (double)(js_cycles() - gt_tsc0);
    FILE *f = fopen(gt_path, "w");
    size_t i;
    int j;

    if (f == NULL)
        return;
    fprintf(f, "# at len looked freed size0 size1 mark");
    for (j = 0; j < GT_KINDS; j++)
        fprintf(f, " %s", gt_names[j]);
    fprintf(f, "\n# small %llu %.0f\n", (unsigned long long)gt.small_n, gt.small_t * k);
    for (i = 0; i < gt.n; i++) {
        const GTStop *s = &gt.v[i];

        fprintf(f, "%.0f %.0f %llu %llu %llu %llu %d", (double)(s->at - gt_tsc0) * k, s->len * k, (unsigned long long)s->looked, (unsigned long long)s->freed,
                (unsigned long long)s->size0, (unsigned long long)s->size1, s->mark);
        for (j = 0; j < GT_KINDS; j++)
            fprintf(f, " %.0f", s->part[j] * 16.0 * k);
        fputc('\n', f);
    }
    fclose(f);
}

static __attribute__((constructor)) void gt_start(void)
{
    gt_path = getenv("QJS_GC_TRACE");
    gt_ns0 = gt_ns();
    gt_tsc0 = js_cycles();
    if (gt_path != NULL)
        atexit(gt_write);
}

static void gt_put(const GTStop *s)
{
    if (gt_path == NULL)
        return;                     /* nobody asked for the file */
    if (gt.n == gt.cap) {
        size_t cap = gt.cap ? gt.cap * 2 : 4096;
        GTStop *v = realloc(gt.v, cap * sizeof(*v));

        if (v == NULL)
            return;
        gt.v = v;
        gt.cap = cap;
    }
    gt.v[gt.n++] = *s;
}

static no_inline void gt_enter(int kind, size_t size, size_t count)
{
    uint64_t t = js_cycles();

    if (gt.sp == 0) {
        memset(&gt.cur, 0, sizeof(gt.cur));
        gt.cur.at = t;
        gt.cur.size0 = size;
        gt.count0 = count;
    } else {
        gt.cur.part[gt.stk[gt.sp - 1]] += (uint32_t)((t - gt.t) / 16);
    }
    assert(gt.sp < 64);
    gt.stk[gt.sp++] = kind;
    gt.t = t;
}

static no_inline void gt_leave(size_t size, size_t count)
{
    uint64_t t = js_cycles();

    gt.cur.part[gt.stk[--gt.sp]] += (uint32_t)((t - gt.t) / 16);
    gt.t = t;
    if (gt.sp != 0)
        return;
    gt.cur.len = t - gt.cur.at;
    if (gt.cur.len < GT_MIN_NS * 3) {
        gt.small_n++;
        gt.small_t += gt.cur.len;
        return;
    }
    gt.cur.size1 = size;
    gt.cur.freed = gt.count0 > count ? gt.count0 - count : 0;
    gt.cur.mark = gt.mark;
    gt_put(&gt.cur);
}

/* The program says where it is: `mark` goes into every stop from here on, and a line with length 0 says when. */
void JS_GCTraceMark(int mark)
{
    GTStop s = { 0 };

    gt.mark = s.mark = mark;
    s.at = js_cycles();
    gt_put(&s);
}

static inline void gt_leave_rt(JSRuntime **rt) { gt_leave((*rt)->malloc_state.malloc_size, (*rt)->malloc_state.malloc_count); }
/* From here to the end of the block. */
#define GC_TRACE(rt_, kind) \
    __attribute__((cleanup(gt_leave_rt), unused)) JSRuntime *gt_rt_##kind = (rt_); gt_enter(kind, (rt_)->malloc_state.malloc_size, (rt_)->malloc_state.malloc_count)
#define GC_TRACE_LOOKED(n) (gt.cur.looked += (n))
#define GC_TRACE_NOW() js_cycles()
/* What took from `t0` until now was one value: if that is long, it is a part of its own. */
#define GC_TRACE_ONE(t0) do { uint64_t t_ = js_cycles() - (t0); if (t_ > 150000 && gt.sp > 0) { gt.cur.part[GT_ONE_TREE] += (uint32_t)(t_ / 16); gt.t += t_; } } while (0)
#else
#define GC_TRACE(rt, kind) ((void)0)
#define GC_TRACE_LOOKED(n) ((void)0)
#define GC_TRACE_NOW() 0
#define GC_TRACE_ONE(t0) ((void)(t0))
#endif
