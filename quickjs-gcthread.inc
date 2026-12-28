/* A second thread finds the garbage in cycles and proves that it is garbage, and the JS thread frees it (JS_SetGCThread).

   The reader only reads the heap, while the program goes on and changes it. What it reads can be out of date, half written or no object any more.

   1. The walk. It follows the references from the roots that it knows: the registers, the contexts, and what the last walks found held from outside
      ("learned": a handle of the host, a timer). Only for the objects that it does not come to, the suspects, it counts references: those that have more than
      the other suspects explain are held, with all that they reach, and are learned. A learned root whose references have all been met is forgotten. What is left
      is most likely garbage. These are the members, numbered by address. Nothing depends on this being right.
   2. The proof. The JS thread arms the members: it takes the count out of each and keeps it, so that whoever uses one shows. One less goes to a slow function
      (gcp_touch), one more stays to be seen. Then
        T0    in a reconcile, the registers pinned, nothing parked, the nursery empty: what a register names is touched
        note  the reader notes how many slots each member has
        T0'   a poll of the JS thread: every store of a slot below that number is over
        read  the reader reads exactly these slots, once, and writes a log: which members each member names
        T2    a poll of the JS thread: it tells which members were touched so far
      Refused is what was touched, has a count, has changed its slots, or has not as many references from members as its count was. A refused member's
      references are taken away from the others, by the log, until nothing changes. The rest is garbage.
   3. The commit, in one stop. What was touched since T2 is left out with all that the log says it reaches. The rest is dead, and nobody can come to it any more.
   4. The dead are freed, the others get their counts back, a piece at a time, at polls. That needs no reconcile: what loses its last reference outside is parked.
      First those that a finalizer, a weak reference or a frame belongs to: they get their counts, too, and go the way of all garbage (gcp_free), while the memory of
      the others stands: what they give up of those is not counted. Then the plain ones, each in one go (gcw_free_plain): what one holds of the other plain
      ones may be gone, so the table is asked and not the object. Then the shapes, which were read for that, and the memory of the first.

   So whoever changes what a member holds without changing a count has to touch the member: elements that change places, storage that is replaced, a property
   that changes its kind, a deleted record of a Map, whose place a new one can take. And who takes a reference by a pointer that counts nothing asks gcp_gone.

   The JS thread never waits for the reader. It wakes it, and looks at `state` at its polls. Whose turn it is:

     GCW_IDLE    nobody's; the JS thread begins a walk when the heap has grown
     GCW_WALK    reader     GCW_COPY   both: the JS thread copies what those objects hold of whose class only a mark function knows
     GCW_REST    reader     GCW_ARM    JS     GCW_ARMED  JS, in a reconcile (T0)
     GCW_NOTE    reader     GCW_NOTED  JS: T0', and it copies the same for members     GCW_READ   reader
     GCW_ASK     JS: T2     GCW_PROVE  reader GCW_PROVEN JS: the commit, and the walk ends
     GCW_READY   JS: there is nothing to do, the walk ends
     GCW_CARRY   is no turn: the JS thread frees what the last walk found (`carrying`), and the next walk goes on until its members are to be armed
     GCW_DROP    reader: it gives back the memory of the walk

   Where the reader may look. Everything it follows is first looked up: it has to lie in a region of the allocator, in a block of the backing allocator that
   is listed, or in the nursery's range. During a walk such memory is used again but not given back to the system (gcw_keep). A block that is no object has
   the type JS_GC_OBJ_NONE, which is written when it is freed. */

#define GCW_RING 32                             /* objects under way, so that their lines are in the cache when they are looked at; a power of two */
#define GCW_LEAVE 2000                          /* so many entries of the log does the JS thread follow in a commit; three times, then all */
#define GCW_HELD (1 << 30)                      /* a count that no references explain */
#define GCW_SHAPES 4096
#define GCW_TOP (1u << 17)                      /* addresses of 48 bits, by 2 GB */
#define GCW_LEAF 1024
#define GCW_RECS (JS_REGION_SIZE >> 11)
#define GCW_PLACE(a) (((uint64_t)(a) & (((uint64_t)1 << 56) - 1)) >> 21)     /* the allocator of Android has a tag in the upper byte */

/* `dead` of a member: what goes the way of all garbage, or an ordinary object, an array, a function or a closed variable without a weak reference */
enum { GCW_DEAD = 1, GCW_PLAIN = 2 };
enum { GCW_IDLE, GCW_WALK, GCW_COPY, GCW_REST, GCW_READY, GCW_DROP, GCW_ARM, GCW_ARMED, GCW_NOTE, GCW_NOTED, GCW_READ, GCW_ASK, GCW_PROVE, GCW_PROVEN, GCW_CARRY };
/* in the low bits of an address that is handed to the JS thread: how it finds out whether that is an object */
enum { GCW_TAG_REGION, GCW_TAG_PLAIN, GCW_TAG_LARGE };
_Static_assert(GCW_TAG_REGION == 0 && GCW_TAG_PLAIN == 1 && GCW_TAG_LARGE == 2, "the tag fits below an address of 8 bytes, and no macro has its name");

/* For 2 KB of heap, a bit for each 32 bytes: an object begins there; it is reached; only the JS thread knows all it holds; it is a suspect; and in which of the
   four places of 8 bytes it begins (what the collector knows is a block of 32 bytes or more, so there is one object at most). A learned root is in `mark` and not
   in `obj`. And how many of the special ones and of the suspects there are before. */
typedef struct GCWRec { uint64_t obj, mark, spec, susp, at[2]; uint32_t nspec, nsusp; } GCWRec;
_Static_assert(sizeof(JSVarRef) + offsetof(JSMallocBlockHeader, user_data) >= 32 && sizeof(JSGCObjectHeader) + sizeof(void *) + offsetof(JSMallocBlockHeader, user_data) >= 32,
               "two objects in 32 bytes");
/* 2 MB of addresses: all of them can be read, or what is listed in `huge` */
typedef struct GCWWin { GCWRec *rec; bool whole, part; } GCWWin;
typedef struct GCWShape { uintptr_t sh; uint32_t n; bool plain, odd; } GCWShape;
typedef struct GCWRoot { uintptr_t p; int32_t met; bool used; } GCWRoot;
/* What an object holds: its shape, where its properties and its elements are, how many properties, and how many elements or records */
typedef struct GCWNote { uintptr_t sh, prop, vals; uint32_t n, m; } GCWNote;
typedef struct GCWSpec { uintptr_t p; uint32_t i; } GCWSpec;

struct JSGCReader {
    int state, cancel, quit, refs;              /* atomic */
    sem_t wake;
    bool started, late;
    /* what a walk begins with, written by the JS thread */
    uintptr_t *reg; size_t reg_n, reg_cap;      /* the regions; the lowest bit: one of arenas */
    GCWHuge *huge; size_t huge_n, huge_cap;
    uintptr_t *large; size_t large_n, large_cap; /* the objects in large blocks */
    uint8_t *special; uint32_t special_n;       /* by class: only a mark function knows what such an object holds */
    void **root; size_t root_n, root_cap;       /* what the registers held */
    void *nursery; uint32_t chunks;
    /* What the reader writes all the time and the JS thread reads now and then: in a line of memory of its own, for `state` is read at every poll. */
    uint8_t apart[64];
    uint32_t beat;                              /* atomic: it counts on while it works */
    uint64_t cycles;                            /* atomic: it has used so many */
    uint8_t apart1[64];
    /* the reader's, for one walk */
    uint8_t *map; size_t map_size, map_at;      /* all tables by address: pages of zeros that the system gives when they are touched */
    GCWWin **top; GCWRec **recs; uintptr_t *rec_of; uint32_t rec_n;
    GCWShape *shapes;
    uintptr_t *stk; size_t sp, stk_cap;
    uintptr_t *wait; size_t wait_n, wait_cap;   /* reached, but what they hold is not copied yet */
    int32_t *rest; uint32_t cur;
    GCWRoot *lt; size_t lt_cap; size_t seen;
    bool explained;                             /* the references of all suspects are counted */
    bool failed;                                /* no memory */
    /* and from walk to walk */
    uintptr_t *learned; size_t learned_n, learned_cap;
    uintptr_t *loose; size_t loose_n, loose_cap; /* contexts that nobody outside holds: no roots */
    bool again, was_again;
    int stall;                                  /* for tests: so many ms pass before a walk begins */
    /* for the JS thread: whose references to copy; and what it copied: how much one holds, and that. `at`: where, plus 1, by the number of the object */
    GCWSpec *spec; size_t spec_n, spec_cap;
    uint32_t *at, at_n;
    void **held; size_t held_n, held_cap;
    /* The members, by number: their addresses, tagged; the counts they had; what the proof says; how often members name them. */
    uintptr_t *mem; uint32_t mem_n;
    int32_t *rc, *sum;
    uint8_t *dead;
    uint64_t *note;                             /* what each held after T0, in one word (gcw_note_word) */
    uint32_t *lg_at, *lg; size_t lg_n, lg_cap;  /* the log: where the members begin that each member names */
    uint32_t *todo; size_t todo_n, todo_cap;    /* refused, but their references are not taken away yet */
    uint32_t *hit; uint32_t hit_n, hit_t2;     /* the touched ones, and how many of them were told */
    uint8_t *off;                               /* of the JS thread: it has its count again */
    size_t tabs, tabs_most;                     /* atomic: bytes of all tables but `map`, touched or not, and the most there were */
    uint64_t walk_most, walk_all;
    struct { uint64_t table_most, learned_new, forgotten, learned, suspects; } told, tell;    /* for gcw_stats: `tell` is the reader's, `told` what it was after the last walk */
    /* of the JS thread alone */
    void *kept; size_t kept_now, kept_most;     /* memory that goes when the walk has ended, linked through its second word */
    uint64_t kept_out;                          /* walks that were given up for that */
    bool kept_gone;                             /* this one was */
    uint8_t kept_row;                           /* how many times the allowance was doubled: once for each such walk, and back when so much is not needed */
    bool own; uint64_t own_at;                  /* the thread of the program searches instead, to the end: how many searches it had made before that */
    uint8_t turns;                              /* and so many times before the next walk: the first is due at once, the others when the heap has grown */
    uint8_t kept_turns;                         /* so many the last time that was for memory that was kept; 0: a walk has ended since then */
    size_t alive;                               /* what was alive after the last walk or search that says so: `base` is a guess after one that was given up */
    size_t base, size0, spec_at; uint32_t arm_at;       /* what is taken to be alive after the last walk, and what was in use when this one began */
    uint32_t plain_at;                          /* so far are the plain members freed that are dead */
    size_t freed;                               /* bytes, of the garbage of this walk */
    /* What is being freed has the tables of its walk here (gcw_commit), so that the next walk can begin meanwhile; but no member is armed before all is freed. */
    struct JSGCReader *cr;
    bool carrying, turn;
    int old_tables;                             /* atomic: those of `cr` are done with, and the reader gives them back when it does so the next time */
    size_t before;                              /* in use when the walk began whose dead are being freed, or that is on (`began`) */
    size_t began;
    size_t dead_size;                           /* about so many bytes the dead of the last walk had when it ended */
    uint32_t beat_seen, given_row;              /* the reader's count when it was looked at; how many walks in a row were given up */
    uint64_t beat_t, beat_look;                 /* when that count was last seen to change, and when it was last looked at */
    bool armed, committed;                      /* the members have no counts; the dead ones are known */
    bool has_shapes, has_observed;              /* there are shapes among the members, and such as compiled code looked at */
    uint8_t asks;                               /* so often the reader was asked again */
    uint8_t read_all; bool check;               /* for tests: everything is a member; each commit is counted anew */
    size_t arm_size; uint64_t arm_t;            /* when the arming ended */
    size_t carry_size;                          /* the heap at the end of the last piece of the freeing */
    bool ending;                                /* JS_SetGCThread(rt, false): no walk begins, and it goes when nothing is left (gcw_leave) */
    bool timed; int perf_fd;                    /* QJS_GC_STATS: gcw_clock */
    uint64_t t_done, t_seen, took[6];           /* when a part ended and the next began, and what each part of all walks took: see gcw_stats */
    uint64_t work[3];                           /* cycles of this thread: copying, checking, freeing */
    uint32_t by_class[256];                     /* so many were copied, by class; the last: no objects */
    uint64_t t0, walks, looked, suggested, found, refused_n, copied, given_up, commits, asked, let_go, checked, commit_most;
};
typedef struct JSGCReader JSGCReader;

/* Whether memory has to stay: from the begin of a walk until its suggestions are done with, which are addresses. */
static bool gcw_reads(JSRuntime *rt)
{
    int s = rt->gcw != NULL ? __atomic_load_n(&rt->gcw->state, __ATOMIC_ACQUIRE) : GCW_IDLE;

    return s != GCW_IDLE && s != GCW_DROP;
}

/* Who has the tables of the members that are without a count now: the walk, or what is being freed. */
static inline JSGCReader *gcw_holder(JSRuntime *rt) { return rt->gcw->carrying ? rt->gcw->cr : rt->gcw; }
/* Whether a walk can begin as far as the last one goes: half of what that found dead is freed. One that begins at once goes through all that waits, and ends
   before most of the garbage is there that is made meanwhile. */
static inline bool gcw_free_enough(const JSGCReader *w) { return !w->carrying || w->cr->freed >= w->dead_size / 2; }
/* What is in use, without what is known to be dead and only waits. */
static inline size_t gcw_size(JSRuntime *rt)
{
    const JSGCReader *w = rt->gcw;
    size_t size = js_old_size(rt), dead = w->carrying && w->dead_size > w->cr->freed ? w->dead_size - w->cr->freed : 0;

    return size > dead ? size - dead : 0;
}

/* What a walk may cost in memory before the program's thread searches instead: less is not worth its time. */
#define GCW_COSTLY ((size_t)(gcp_small > 1 ? 2 : 64) << 20)
/* Whether the reader is somewhere in the heap now. Else it waits for the JS thread. */
static inline bool gcw_runs(int s) { return s == GCW_WALK || s == GCW_COPY || s == GCW_REST || s == GCW_NOTE || s == GCW_READ || s == GCW_PROVE; }
static void js_mem_free_kept(void *p);
/* A block of memory that the reader may look into is not used any more. True: it is kept until the walk is over. The walk is given up when that becomes too much:
   an eighth of what was in use when it began, or what would exceed the limit of the runtime. A program that replaces a large part of its memory all the time
   would have every walk given up: so each time the next one may keep twice as much, up to all that was in use, but from 64 MB on the program's thread searches instead: twice, and
   after the next such walk four times, then eight, until one ends. The reader sees very soon that a walk was given up, also when the program is in the middle of a long call, and does not look at the heap
   again. From then on nothing more is kept, and what was is freed here. */
static bool gcw_keep(JSRuntime *rt, void *p, size_t size)
{
    JSGCReader *w = rt->gcw;
    size_t limit = js_memory_limit(rt), most;

    if (!gcw_reads(rt))
        return false;
    if (likely(!__atomic_load_n(&w->cancel, __ATOMIC_RELAXED))) {
        most = w->size0 / 8 << w->kept_row;
        if (most < (size_t)4 << 20)
            most = (size_t)4 << 20;
        if (w->kept_now + size > most || (limit != 0 && rt->malloc_state.malloc_size + w->kept_now + size > limit - limit / 8)) {
            w->kept_out++;
            w->kept_gone = true;
            __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
            if (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE) == GCW_COPY)
                sem_post(&w->wake);             /* it may wait for a copy */
        }
    }
    if (__atomic_load_n(&w->cancel, __ATOMIC_RELAXED) && !gcw_runs(__atomic_load_n(&w->state, __ATOMIC_ACQUIRE))) {
        js_mem_free_kept(w->kept);
        w->kept = NULL;
        w->kept_now = 0;
        return false;
    }
    assert(size >= 2 * sizeof(void *));         /* an arena, a region, or a block too large for an arena */
    ((void **)p)[1] = w->kept;                  /* the first word of a large block is its header: it goes on saying that this is no object (gcw_tagged) */
    w->kept = p;
    w->kept_now += size;
    if (w->kept_now > w->kept_most)
        w->kept_most = w->kept_now;
    return true;
}

/* A table begins with zeros. One that is not small has pages of its own: it grows without a copy, what nobody has touched of it costs nothing, and all of it goes
   back to the system at once, where malloc would keep it for the next time of the thread that gave it back. Its size stands in front of it. */
#if defined(__SANITIZE_ADDRESS__) || (defined(__has_feature) && __has_feature(address_sanitizer))
#define GCW_TAB_PAGES SIZE_MAX                  /* malloc shows who writes behind a table */
#else
#define GCW_TAB_PAGES ((size_t)64 << 10)
#endif
typedef struct GCWTab { size_t size; uint8_t pages; _Alignas(16) uint8_t at[]; } GCWTab;

static void *gcw_pages(size_t size)
{
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);

    if (p == MAP_FAILED)
        return NULL;
#ifdef MADV_NOHUGEPAGE
    madvise(p, size, MADV_NOHUGEPAGE);          /* a huge page is all there as soon as a byte of it is */
#endif
    return p;
}
static inline void gcw_tab_note(JSGCReader *w, size_t more, size_t less)
{
    size_t now = __atomic_add_fetch(&w->tabs, more - less, __ATOMIC_RELAXED);

    if (now > __atomic_load_n(&w->tabs_most, __ATOMIC_RELAXED))
        __atomic_store_n(&w->tabs_most, now, __ATOMIC_RELAXED);     /* for gcw_stats, so nearly right is enough */
}
/* `p`: the table as it was, or NULL. It has `size` bytes then, or stays as it is if there is no memory: NULL. */
static no_inline void *gcw_tab(JSGCReader *w, void *p, size_t size)
{
    GCWTab *o = p != NULL ? container_of(p, GCWTab, at) : NULL, *t;
    size_t had = o != NULL ? o->size : 0;

    size += sizeof(GCWTab);
    if (size < GCW_TAB_PAGES) {
        t = __builtin_calloc(1, size);
    } else {
        size = (size + 0xffff) & ~(size_t)0xffff;
        if (o != NULL && o->pages) {
            t = mremap(o, had, size, MREMAP_MAYMOVE);
            if (t == MAP_FAILED)
                return NULL;
            t->size = size;
            gcw_tab_note(w, size, had);
            return t->at;
        }
        t = gcw_pages(size);
        if (t != NULL)
            t->pages = 1;
    }
    if (t == NULL)
        return NULL;
    t->size = size;
    if (o != NULL) {                            /* a small one, or it gets smaller, which nobody asks for */
        memcpy(t->at, o->at, (had < size ? had : size) - sizeof(GCWTab));
        __builtin_free(o);
    }
    gcw_tab_note(w, size, had);
    return t->at;
}
static void gcw_tab_free(JSGCReader *w, void *p)
{
    GCWTab *t = p != NULL ? container_of(p, GCWTab, at) : NULL;

    if (t == NULL)
        return;
    gcw_tab_note(w, 0, t->size);
    if (t->pages)
        munmap(t, t->size);
    else
        __builtin_free(t);
}

static bool gcw_grow(JSGCReader *w, void *pt, size_t *cap, size_t need, size_t size)
{
    size_t n = need > *cap * 2 ? need : *cap * 2;
    void *t;

    if (n < 256)
        n = 256;
    t = gcw_tab(w, *(void **)pt, n * size);
    if (t == NULL)
        return false;
    *(void **)pt = t;
    *cap = n;
    return true;
}

/* ---- the reader ---- */

/* The JS thread writes what is read here at the same time. That is meant: each word is read once, whole, and every use of it holds for any value. ThreadSanitizer
   would report each such pair, so these few functions, and no others, are not instrumented. */
#if defined(__SANITIZE_THREAD__) || (defined(__has_feature) && __has_feature(thread_sanitizer))
#define GCW_RACY __attribute__((no_sanitize("thread")))
#define GCW_INLINE no_inline
#else
#define GCW_RACY
#define GCW_INLINE inline __attribute__((always_inline))
#endif

static GCW_INLINE GCW_RACY uint64_t gcw_u64(const void *p) { return *(const volatile uint64_t *)p; }
static GCW_INLINE GCW_RACY uint8_t gcw_u8(const void *p) { return *(const volatile uint8_t *)p; }
static GCW_INLINE GCW_RACY uint16_t gcw_u16(const void *p) { return *(const volatile uint16_t *)p; }
static GCW_INLINE GCW_RACY uint32_t gcw_u32(const void *p) { return *(const volatile uint32_t *)p; }
static GCW_INLINE GCW_RACY JSValue gcw_value(const JSValue *p)
{
    union { JSValue v; uint64_t w[(sizeof(JSValue) + 7) / 8]; } u;
    size_t i;

    for (i = 0; i < countof(u.w); i++)
        u.w[i] = ((const volatile uint64_t *)p)[i];
    return u.v;
}
static GCW_INLINE GCW_RACY void gcw_words(void *to, const void *from, size_t size)
{
    size_t i;

    for (i = 0; i < size / 8; i++)
        ((uint64_t *)to)[i] = ((const volatile uint64_t *)from)[i];
}

static inline uint32_t gcw_hash(uintptr_t k) { return (uint32_t)(k * 0x9E3779B1u) ^ (uint32_t)(k >> 7); }

static inline bool gcw_push(JSGCReader *w, void ***t, size_t *n, size_t *cap, void *p)
{
    if (unlikely(*n == *cap) && !gcw_grow(w, t, cap, *n + 1, sizeof(void *))) {
        w->failed = true;
        return false;
    }
    (*t)[(*n)++] = p;
    return true;
}


static inline GCWWin *gcw_win(const JSGCReader *w, uintptr_t a)
{
    uintptr_t i = GCW_PLACE(a);
    GCWWin *l;

    if (unlikely(i >= (uintptr_t)GCW_TOP * GCW_LEAF) || (l = w->top[i / GCW_LEAF]) == NULL)
        return NULL;
    return &l[i % GCW_LEAF];
}

static no_inline bool gcw_ok_huge(const JSGCReader *w, uintptr_t a, size_t size)
{
    size_t lo = 0, hi = w->huge_n;              /* the last that begins at or before `a` */

    while (lo < hi) {
        size_t m = (lo + hi) / 2;

        if ((w->huge[m].p & ~(uintptr_t)1) <= a)
            lo = m + 1;
        else
            hi = m;
    }
    if (lo == 0)
        return false;
    a -= w->huge[lo - 1].p & ~(uintptr_t)1;
    return a < w->huge[lo - 1].size && size <= w->huge[lo - 1].size - a;
}

/* Whether `size` bytes from `a` can be read. */
static inline bool gcw_ok(const JSGCReader *w, uintptr_t a, size_t size)
{
    GCWWin *x;

    if (unlikely((a & 7) != 0) || (x = gcw_win(w, a)) == NULL)
        return false;
    if (likely(x->whole))
        return (a & (JS_REGION_SIZE - 1)) + size <= JS_REGION_SIZE;
    return x->part && gcw_ok_huge(w, a, size);
}

static void *gcw_map_take(JSGCReader *w, size_t size)
{
    void *p = w->map + w->map_at;

    if (w->map_at + size > w->map_size) {
        w->failed = true;
        return NULL;
    }
    w->map_at += size;
    return p;
}

static GCWWin *gcw_win_new(JSGCReader *w, uintptr_t a)
{
    uintptr_t i = GCW_PLACE(a);

    if (i >= (uintptr_t)GCW_TOP * GCW_LEAF)
        return NULL;
    if (w->top[i / GCW_LEAF] == NULL && (w->top[i / GCW_LEAF] = gcw_map_take(w, GCW_LEAF * sizeof(GCWWin))) == NULL)
        return NULL;
    return &w->top[i / GCW_LEAF][i % GCW_LEAF];
}

static inline GCWRec *gcw_rec(const JSGCReader *w, uintptr_t p)
{
    GCWWin *x = gcw_win(w, p);

    return unlikely(x == NULL || x->rec == NULL) ? NULL : &x->rec[(p & (JS_REGION_SIZE - 1)) >> 11];
}
/* the address of the object with the bit `i` of the record number `k` */
#define GCW_ADDR(w, r, k, i) ((w)->rec_of[(k) / GCW_RECS] + ((k) % GCW_RECS) * 2048 + (uintptr_t)(i) * 32 + ((r)->at[0] >> (i) & 1) * 8 + ((r)->at[1] >> (i) & 1) * 16)
#define GCW_BIT(p) ((uint64_t)1 << (((uintptr_t)(p) >> 5) & 63))

static inline bool gcw_cancelled(JSGCReader *w)
{
    __atomic_store_n(&w->beat, w->beat + 1, __ATOMIC_RELAXED);
    return w->failed || __atomic_load_n(&w->cancel, __ATOMIC_ACQUIRE) || __atomic_load_n(&w->quit, __ATOMIC_RELAXED);
}

typedef void GCWRef(JSGCReader *w, void *p);

static inline union GCWHead { JSMallocBlockHeader h; uint64_t w; } gcw_head(const void *p)
{
    union GCWHead h;

    h.w = gcw_u64((const uint8_t *)p - offsetof(JSMallocBlockHeader, user_data));
    return h;
}

/* What an object is can change between two reads of it: its block may belong to something smaller by now, and the structure that was expected would go past the end of
   the arena. So whoever reads one asks for its whole size first. */
typedef union GCWObject { JSObject o; uint64_t w[sizeof(JSObject) / 8]; } GCWObject;
/* The words of an object, those of its class only if it has them: the block of a plain object can be smaller. False: it is no object any more. */
static inline __attribute__((always_inline)) bool gcw_object(const JSGCReader *w, GCWObject *o, const void *p)
{
    if (unlikely(!gcw_ok(w, (uintptr_t)p, offsetof(JSObject, u))))
        return false;
    gcw_words(o, p, offsetof(JSObject, u));
    if (o->o.class_id == JS_CLASS_OBJECT)
        return true;
    if (unlikely(!gcw_ok(w, (uintptr_t)p, sizeof(*o))))
        return false;
    gcw_words(&o->w[offsetof(JSObject, u) / 8], (const uint8_t *)p + offsetof(JSObject, u), sizeof(*o) - offsetof(JSObject, u));
    return true;
}

/* What a walk remembers of a shape: how many properties, whether all are plain values, and whether there are some that only the JS thread can read. */
static no_inline void gcw_shape_read(JSGCReader *w, GCWShape *e, uintptr_t p)
{
    JSShape *sh = (JSShape *)p;
    uint32_t n, mask, i;
    JSShapeProperty *pr;

    e->sh = p;
    e->n = 0;
    e->plain = true;
    e->odd = false;
    if (!gcw_ok(w, p, sizeof(*sh)))
        return;
    n = gcw_u32(&sh->prop_count);
    mask = gcw_u32(&sh->prop_hash_mask);
    if (n == 0 || n >= (1u << 24) || mask >= (1u << 26))
        return;
    pr = (JSShapeProperty *)((uint32_t *)sh->hash_table + (size_t)mask + 1);
    if (!gcw_ok(w, (uintptr_t)pr & ~(uintptr_t)7, n * sizeof(*pr) + 8))
        return;
    for (i = 0; i < n; i++, pr++) {
        union { uint32_t w; struct { uint32_t next : 26, flags : 6; } b; } u;
        uint32_t t;

        u.w = gcw_u32(pr);
        t = u.b.flags & JS_PROP_TMASK;
        if (t != 0 || gcw_u32((uint32_t *)pr + 1) == JS_ATOM_NULL)
            e->plain = false;
        if (t == JS_PROP_GETSET || t == JS_PROP_AUTOINIT)
            e->odd = true;
    }
    e->n = n;
}
static inline const GCWShape *gcw_shape(JSGCReader *w, uintptr_t p)
{
    GCWShape *e = &w->shapes[(p >> 5) & (GCW_SHAPES - 1)];

    if (unlikely(e->sh != p))
        gcw_shape_read(w, e, p);
    return e;
}

static inline __attribute__((always_inline)) void gcw_value_edge(JSGCReader *w, const JSValue *p, GCWRef *f)
{
    JSValue v = gcw_value(p);

    if (JS_VALUE_HAS_REF_COUNT(v) && (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT || JS_VALUE_GET_TAG(v) == JS_TAG_FUNCTION_BYTECODE))
        f(w, JS_VALUE_GET_PTR(v));
}

/* What `gp` holds, as far as it can be read. */
static inline __attribute__((always_inline)) void gcw_edges(JSGCReader *w, void *gp, GCWRef *f)
{
    GCWObject o;
    const GCWShape *e;
    uint32_t i, n;
    void *t;

    switch (gcw_head(gp).h.gc_obj_type) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        break;
    case JS_GC_OBJ_TYPE_VAR_REF:
        if (gcw_ok(w, (uintptr_t)gp, sizeof(JSVarRef)) && gcw_u8(&((JSVarRef *)gp)->is_detached))
            gcw_value_edge(w, &((JSVarRef *)gp)->value, f);
        return;
    case JS_GC_OBJ_TYPE_SHAPE:
        if (!gcw_ok(w, (uintptr_t)gp, sizeof(JSShape)))
            return;
        if ((t = (void *)(uintptr_t)gcw_u64(&((JSShape *)gp)->proto)) != NULL)
            f(w, t);
        if ((t = (void *)(uintptr_t)gcw_u64(&((JSShape *)gp)->parent)) != NULL)
            f(w, t);
        return;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE: {    /* its caches hold shapes as well: see gcw_suspects */
        JSFunctionBytecode *b = gp;
        JSValue *c;

        if (!gcw_ok(w, (uintptr_t)b, sizeof(*b)))
            return;
        c = (JSValue *)(uintptr_t)gcw_u64(&b->cpool);
        if ((t = (void *)(uintptr_t)gcw_u64(&b->realm)) != NULL)
            f(w, t);
        n = gcw_u32(&b->cpool_count);
        if (c != NULL && n < (1u << 24) && gcw_ok(w, (uintptr_t)c, (size_t)n * sizeof(*c)))
            for (i = 0; i < n; i++)
                gcw_value_edge(w, &c[i], f);
        return;
    }
    default:
        return;
    }
    if (!gcw_object(w, &o, gp))
        return;
    f(w, o.o.shape);
    e = gcw_shape(w, (uintptr_t)o.o.shape);
    n = e->n;
    if (n != 0 && gcw_ok(w, (uintptr_t)o.o.prop, n * sizeof(JSProperty))) {
        if (likely(e->plain)) {
            for (i = 0; i < n; i++)
                gcw_value_edge(w, &o.o.prop[i].u.value, f);
        } else {
            uint32_t *pr = (uint32_t *)o.o.shape->hash_table + (size_t)gcw_u32(&o.o.shape->prop_hash_mask) + 1;

            if (gcw_ok(w, (uintptr_t)pr & ~(uintptr_t)7, n * sizeof(JSShapeProperty) + 8))
                for (i = 0; i < n; i++, pr += 2) {
                    union { uint32_t w; struct { uint32_t next : 26, flags : 6; } b; } u;

                    u.w = gcw_u32(pr);
                    if (gcw_u32(pr + 1) == JS_ATOM_NULL)
                        continue;
                    if (!(u.b.flags & JS_PROP_TMASK))
                        gcw_value_edge(w, &o.o.prop[i].u.value, f);
                    else if ((u.b.flags & JS_PROP_TMASK) == JS_PROP_VARREF)
                        f(w, (void *)(uintptr_t)gcw_u64(&o.o.prop[i].u.var_ref));
                }
        }
    }
    if (o.o.class_id == JS_CLASS_BYTECODE_FUNCTION) {
        JSFunctionBytecode *b = o.o.u.func.function_bytecode;

        f(w, b);
        if (o.o.u.func.home_object)
            f(w, o.o.u.func.home_object);
        if (o.o.u.func.var_refs != NULL && gcw_ok(w, (uintptr_t)b, sizeof(*b))) {
            n = gcw_u16(&b->closure_var_count);
            if (gcw_ok(w, (uintptr_t)o.o.u.func.var_refs, (size_t)n * sizeof(void *)))
                for (i = 0; i < n; i++)
                    if ((t = (void *)(uintptr_t)gcw_u64(&o.o.u.func.var_refs[i])) != NULL)
                        f(w, t);
        }
    } else if (o.o.class_id == JS_CLASS_ARRAY && JS_ARR_GENERIC(&o.o)) {
        JSValue *v = o.o.u.array.u.values;

        n = js_array_held(&o.o);
        if (n != 0 && gcw_ok(w, (uintptr_t)v, (size_t)n * sizeof(*v)))
            for (i = 0; i < n; i++)
                gcw_value_edge(w, &v[i], f);
    } else if ((o.o.class_id == JS_CLASS_MAP || o.o.class_id == JS_CLASS_SET) && gcw_ok(w, (uintptr_t)o.o.u.map_state, sizeof(JSMapState))) {
        const struct list_head *head = &o.o.u.map_state->records, *el = (const struct list_head *)(uintptr_t)gcw_u64(&head->next);

        /* deleted records are in the list for as long as an iterator stands on one */
        for (i = 0, n = gcw_u32(&o.o.u.map_state->record_count); el != head && i / 2 < n + 1000; i++) {
            const JSMapRecord *mr = (const JSMapRecord *)((uintptr_t)el - offsetof(JSMapRecord, link));     /* any number, until gcw_ok has seen it */

            if (!gcw_ok(w, (uintptr_t)mr, sizeof(*mr)))
                break;
            gcw_value_edge(w, &mr->key, f);
            gcw_value_edge(w, &mr->value, f);
            el = (const struct list_head *)(uintptr_t)gcw_u64(&el->next);
        }
    } else if (o.o.class_id == JS_CLASS_C_FUNCTION && o.o.u.cfunc.realm != NULL) {
        f(w, o.o.u.cfunc.realm);
    }
}

/* The lines behind those of the object, which are there by now. */
static inline void gcw_ahead(JSGCReader *w, uintptr_t p)
{
    if (gcw_head((void *)p).h.gc_obj_type == JS_GC_OBJ_TYPE_JS_OBJECT) {
        const JSObject *o = (const JSObject *)p;
        uintptr_t prop;

        if (!gcw_ok(w, p, offsetof(JSObject, u)))
            return;
        prop = gcw_u64(&o->prop);
        if (prop - p >= 128)
            __builtin_prefetch((void *)prop);
        if (gcw_u16(&o->class_id) != JS_CLASS_OBJECT && gcw_ok(w, p, sizeof(JSObject)))
            __builtin_prefetch((void *)(uintptr_t)gcw_u64(&o->u.array.u.values));   /* and a function's variables */
    }
}

/* What the JS thread copied of the object with the bit `b` in `r`. */
static inline __attribute__((always_inline)) void gcw_copied(JSGCReader *w, GCWRec *r, uint64_t b, GCWRef *f)
{
    uint32_t at = w->at[r->nspec + __builtin_popcountll(r->spec & (b - 1))], i, n;

    if (at == 0)
        return;
    n = (uint32_t)(uintptr_t)w->held[at - 1];
    for (i = 0; i < n; i++)
        f(w, w->held[at + i]);
}

/* One more reference to a learned root. */
static no_inline GCWRoot *gcw_met(JSGCReader *w, uintptr_t p, int32_t n)
{
    size_t i = gcw_hash(p >> 4) & (w->lt_cap - 1);

    while (w->lt[i].p != p) {
        if (w->lt[i].p == 0)
            return NULL;
        i = (i + 1) & (w->lt_cap - 1);
    }
    w->lt[i].met = n < 0 ? n : w->lt[i].met + n;    /* more than one register may hold it */
    return &w->lt[i];
}

static inline __attribute__((always_inline)) void gcw_live(JSGCReader *w, void *gp)
{
    uintptr_t p = (uintptr_t)gp;
    GCWRec *r;
    uint64_t b;

    if (unlikely(p & 7) || unlikely((r = gcw_rec(w, p)) == NULL))
        return;
    b = GCW_BIT(p);
    if (r->mark & b) {
        if (unlikely(!(r->obj & b)) && !w->explained)
            gcw_met(w, p, 1);
    } else if (r->obj & b) {
        r->mark |= b;
        gcw_push(w, (void ***)&w->stk, &w->sp, &w->stk_cap, (void *)(p | ((r->spec & b) != 0)));
    }
}

/* All that the objects on the stack reach. */
static no_inline void gcw_trace(JSGCReader *w)
{
    uintptr_t ring[GCW_RING] = { 0 };
    uint32_t k = 0, idle = 0;

    while (idle <= GCW_RING) {
        uintptr_t in = 0, out = ring[k % GCW_RING], mid = ring[(k + GCW_RING / 2) % GCW_RING];

        if (w->sp != 0) {
            in = w->stk[--w->sp] ;
            __builtin_prefetch((void *)(in - 8));
            __builtin_prefetch((void *)(in + 56));
        }
        ring[k++ % GCW_RING] = in;
        if (mid != 0)
            gcw_ahead(w, mid & ~(uintptr_t)7);
        if (out == 0) {
            idle = in != 0 ? 0 : idle + 1;
            continue;
        }
        idle = 0;
        if ((++w->seen & 1023) == 0 && gcw_cancelled(w))
            return;
        if (unlikely(out & 1))
            gcw_push(w, (void ***)&w->wait, &w->wait_n, &w->wait_cap, (void *)(out & ~(uintptr_t)7));
        gcw_edges(w, (void *)(out & ~(uintptr_t)7), gcw_live);
    }
}

/* The block at `p` with the header `h` is an object, if it is one. */
static inline void gcw_enter(JSGCReader *w, JSMallocBlockHeader h, void *p)
{
    GCWRec *r = gcw_rec(w, (uintptr_t)p);
    bool spec = false;

    switch (h.gc_obj_type) {
    case JS_GC_OBJ_TYPE_JS_OBJECT: {
        union { JSObject o; uint64_t w[sizeof(JSObject) / 8]; } o;

        if (!gcw_ok(w, (uintptr_t)p, offsetof(JSObject, u)))
            return;
        gcw_words(&o, p, offsetof(JSObject, shape) + 8);
        spec = o.o.has_weak_ref || o.o.class_id >= w->special_n || w->special[o.o.class_id] || gcw_shape(w, (uintptr_t)o.o.shape)->odd;
        break;
    }
    case JS_GC_OBJ_TYPE_VAR_REF:
        if (!gcw_ok(w, (uintptr_t)p, sizeof(JSVarRef)))
            return;
        if (!gcw_u8(&((JSVarRef *)p)->is_detached)) {
            if (!gcw_u8(&((JSVarRef *)p)->is_coro))
                return;                         /* no object: its frame has it */
            spec = true;
        }
        break;
    case JS_GC_OBJ_TYPE_SHAPE:
        break;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
    case JS_GC_OBJ_TYPE_WASM:
        if (h.gc_notrace)
            return;                             /* it is in no cycle */
        spec = true;
        break;
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
    case JS_GC_OBJ_TYPE_JS_CONTEXT:
        spec = true;
        break;
    default:
        return;
    }
    if (unlikely(r == NULL))
        return;
    r->obj |= GCW_BIT(p);
    if ((uintptr_t)p & 8)
        r->at[0] |= GCW_BIT(p);
    if ((uintptr_t)p & 16)
        r->at[1] |= GCW_BIT(p);
    if (spec)
        r->spec |= GCW_BIT(p);
}

static void gcw_enter_arena(JSGCReader *w, JSArena *ar)
{
    uint32_t bsi = gcw_u8(&ar->block_size_idx), size, m, k;

    if (bsi >= JS_ARENA_BLOCK_SIZE_COUNT)
        return;
    size = arena_block_sizes[bsi];
    m = size < 32 ? 0 : (JS_ARENA_SIZE - sizeof(JSArena)) / size;
    for (k = 0; k < m; k++) {
        uint8_t *p = ar->blocks + (size_t)k * size + offsetof(JSMallocBlockHeader, user_data);
        union GCWHead h = gcw_head(p);

        if (h.h.gc_obj_type != JS_GC_OBJ_NONE)
            gcw_enter(w, h.h, p);
    }
}

static int gcw_huge_cmp(const void *a, const void *b)
{
    uintptr_t x = ((const GCWHuge *)a)->p, y = ((const GCWHuge *)b)->p;

    return x < y ? -1 : x > y;
}

/* A window with bits for its objects. */
static GCWWin *gcw_win_objects(JSGCReader *w, uintptr_t a)
{
    GCWWin *x = gcw_win_new(w, a);

    if (x != NULL && x->rec == NULL && (x->rec = gcw_map_take(w, GCW_RECS * sizeof(GCWRec))) != NULL) {
        w->rec_of[w->rec_n] = a & ~(uintptr_t)(JS_REGION_SIZE - 1);
        w->recs[w->rec_n++] = x->rec;
    }
    return x;
}

/* The tables, and what there is. */
static bool gcw_begin_walk(JSGCReader *w)
{
    size_t i, n = w->reg_n + w->chunks / 32 + 2 + w->large_n, k;
    GCWWin *x;

    for (i = 0; i < w->huge_n; i++)
        n += w->huge[i].size / JS_REGION_SIZE + 2;
    w->map_size = GCW_TOP * sizeof(GCWWin *) + GCW_SHAPES * sizeof(GCWShape) + n * (GCW_LEAF * sizeof(GCWWin) + GCW_RECS * sizeof(GCWRec) + 16);
    w->map_at = 0;
    w->rec_n = 0;
    w->map = gcw_pages(w->map_size);
    if (w->map == NULL)
        return false;
    w->top = gcw_map_take(w, GCW_TOP * sizeof(GCWWin *));
    w->shapes = gcw_map_take(w, GCW_SHAPES * sizeof(GCWShape));
    w->recs = gcw_map_take(w, n * 8);
    w->rec_of = gcw_map_take(w, n * 8);
    if (w->huge_n != 0)
        qsort(w->huge, w->huge_n, sizeof(*w->huge), gcw_huge_cmp);
    /* first all that can be read, then the objects, of which that is asked */
    for (i = 0; i < w->reg_n; i++)
        if ((x = (w->reg[i] & 1) ? gcw_win_objects(w, w->reg[i]) : gcw_win_new(w, w->reg[i])) != NULL)
            x->whole = true;
    for (i = 0; i < w->chunks; i += 32)
        if ((x = gcw_win_objects(w, (uintptr_t)Y_BASE + i * (size_t)y_chunk_sz)) != NULL)
            x->whole = true;
    for (i = 0; i < w->huge_n; i++) {
        uintptr_t a = w->huge[i].p & ~(uintptr_t)1, e = a + w->huge[i].size - 1;

        for (a &= ~(uintptr_t)(JS_REGION_SIZE - 1); a <= e; a += JS_REGION_SIZE)
            if ((x = (w->huge[i].p & 1) ? gcw_win_objects(w, a) : gcw_win_new(w, a)) != NULL)
                x->part = true;
    }
    for (i = 0; i < w->large_n; i++)
        gcw_win_objects(w, w->large[i]);
    if (w->failed)
        return false;
    for (i = 0; i < w->reg_n; i++) {
        uintptr_t base = w->reg[i] & ~(uintptr_t)1;

        if (!(w->reg[i] & 1))
            continue;
        n = min_uint32(gcw_u32(&((JSArenaRegion *)base)->n_fresh), JS_REGION_ARENAS);
        for (k = 0; k < n; k++)
            gcw_enter_arena(w, (JSArena *)(base + 64 + k * JS_REGION_STRIDE));
        if (gcw_cancelled(w))
            return false;
    }
    for (i = 0; i < w->huge_n; i++)
        if (w->huge[i].p & 1)
            gcw_enter_arena(w, (JSArena *)(w->huge[i].p & ~(uintptr_t)1));
    for (i = 0; i < w->large_n; i++)
        gcw_enter(w, gcw_head((void *)w->large[i]).h, (void *)w->large[i]);
    for (i = 0; i < w->chunks; i++) {
        YChunk *c = (YChunk *)(uintptr_t)(Y_BASE + (uint64_t)i * y_chunk_sz);
        uint32_t stride;

        if ((void *)(uintptr_t)gcw_u64(&c->nur) != w->nursery || (stride = gcw_u32(&c->stride)) < Y_CELL_MIN)
            continue;
        for (k = 0; k < Y_OCC_WORDS; k++) {
            uint64_t bits = gcw_u64(&Y_OCC_OF(c)[k]);

            for (; bits != 0; bits &= bits - 1) {
                size_t at = 64 + (k * 64 + ctz64(bits)) * stride;
                uint8_t *p = (uint8_t *)c + at + offsetof(JSMallocBlockHeader, user_data);

                if (at + stride > y_chunk_sz)
                    break;
                gcw_enter(w, gcw_head(p).h, p);
            }
        }
    }
    return !gcw_cancelled(w);
}

/* `p` as the JS thread wants it, with how to find out whether it is an object. */
static inline uintptr_t gcw_tagged(JSGCReader *w, uintptr_t p)
{
    if (gcw_head((void *)p).h.block_size_idx >= JS_ARENA_BLOCK_SIZE_COUNT)
        return p | GCW_TAG_LARGE;
    return p | (gcw_win(w, p)->whole ? GCW_TAG_REGION : GCW_TAG_PLAIN);
}

#define GCW_FOR_BITS(w, word, p, r, k, m) \
    for (k = 0; k < (size_t)(w)->rec_n * GCW_RECS; k++) \
        for (r = &(w)->recs[k / GCW_RECS][k % GCW_RECS], m = r->word; m != 0 && (p = GCW_ADDR(w, r, k, ctz64(m)), true); m &= m - 1)

static bool gcw_ask(JSGCReader *w, uintptr_t p, GCWRec *r)
{
    if (w->spec_n == w->spec_cap && !gcw_grow(w, &w->spec, &w->spec_cap, w->spec_n + 1, sizeof(*w->spec))) {
        w->failed = true;
        return false;
    }
    w->spec[w->spec_n].p = gcw_tagged(w, p);
    w->spec[w->spec_n++].i = r->nspec + __builtin_popcountll(r->spec & (GCW_BIT(p) - 1));
    return true;
}

/* The JS thread is to copy what those in `spec` hold. */
static void gcw_ask_send(JSGCReader *w)
{
    if (w->spec_n == 0 || gcw_cancelled(w))
        return;
    w->t_done = js_cycles();
    __atomic_store_n(&w->state, GCW_COPY, __ATOMIC_RELEASE);
}
static bool gcw_ask_done(JSGCReader *w)
{
    while (!gcw_cancelled(w)) {
        if (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE) != GCW_COPY)
            return true;
        while (sem_wait(&w->wake) != 0);
    }
    return false;
}

static int gcw_ptr_cmp(const void *a, const void *b)
{
    uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;

    return x < y ? -1 : x > y;
}

static void gcw_root(JSGCReader *w, uintptr_t p)
{
    GCWRec *r = gcw_rec(w, p);

    gcw_push(w, (void ***)&w->stk, &w->sp, &w->stk_cap, (void *)(p | (r->spec & GCW_BIT(p) ? 1 : 0)));
}

static void gcw_wait_done(JSGCReader *w)
{
    while (w->wait_n != 0 && !gcw_cancelled(w)) {
        uintptr_t p = w->wait[--w->wait_n];

        gcw_copied(w, gcw_rec(w, p), GCW_BIT(p), gcw_live);
        if (w->sp >= 64 || w->wait_n == 0)
            gcw_trace(w);
    }
}

/* First what lives, from the roots that are known. */
static bool gcw_reach(JSGCReader *w)
{
    size_t i, k, n = 0;
    uint64_t m;
    uintptr_t p;
    GCWRec *r;

    for (k = 0; k < (size_t)w->rec_n * GCW_RECS; k++) {
        r = &w->recs[k / GCW_RECS][k % GCW_RECS];
        r->nspec = (uint32_t)n;
        n += __builtin_popcountll(r->spec);
    }
    w->at = gcw_tab(w, NULL, (n + 1) * sizeof(*w->at));
    w->at_n = (uint32_t)n + 1;
    if (w->at == NULL)
        return false;
    /* what bytecode holds is read here, but for its caches, which only matter if it is a suspect */
    GCW_FOR_BITS(w, spec, p, r, k, m)
        if (gcw_head((void *)p).h.gc_obj_type != JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && !gcw_ask(w, p, r))
            return false;
    gcw_ask_send(w);

    /* the learned ones and the contexts */
    for (i = 0; i < w->large_n; i++)
        if (gcw_head((void *)w->large[i]).h.gc_obj_type == JS_GC_OBJ_TYPE_JS_CONTEXT &&
            (w->loose_n == 0 || bsearch(&w->large[i], w->loose, w->loose_n, sizeof(p), gcw_ptr_cmp) == NULL))
            gcw_push(w, (void ***)&w->learned, &w->learned_n, &w->learned_cap, (void *)w->large[i]);
    for (w->lt_cap = 64; w->lt_cap < w->learned_n * 2; w->lt_cap *= 2);
    w->lt = gcw_tab(w, NULL, w->lt_cap * sizeof(*w->lt));
    if (w->lt == NULL || w->failed)
        return false;
    for (i = n = 0; i < w->learned_n; i++) {
        p = w->learned[i];
        r = gcw_rec(w, p);
        if (r == NULL || !(r->obj & GCW_BIT(p)))
            continue;                           /* it is gone, or it is listed twice */
        r->obj &= ~GCW_BIT(p);
        r->mark |= GCW_BIT(p);
        for (k = gcw_hash(p >> 4) & (w->lt_cap - 1); w->lt[k].p != 0; k = (k + 1) & (w->lt_cap - 1));
        w->lt[k].p = p;
        w->learned[n++] = p;
    }
    w->learned_n = n;
    for (i = 0; i < w->root_n; i++) {
        p = (uintptr_t)w->root[i];
        r = gcw_rec(w, p);
        if (r != NULL && !(r->obj & GCW_BIT(p)) && (r->mark & GCW_BIT(p)))
            gcw_met(w, p, -GCW_HELD);           /* a register is no counted reference */
        else
            gcw_live(w, (void *)p);
    }
    gcw_trace(w);
    for (i = 0; i < w->learned_n; i++) {
        size_t before = w->seen;

        gcw_root(w, w->learned[i]);
        if (w->learned_n < 256 || (i & 63) == 63 || i == w->learned_n - 1) {   /* one at a time only if they are few */
            gcw_trace(w);
            if (w->seen - before > 10000)
                gcw_met(w, w->learned[i], 0)->used = true;
        }
    }
    if (!gcw_ask_done(w))
        return false;
    gcw_wait_done(w);
    return !gcw_cancelled(w);
}

static inline uint32_t gcw_index(const GCWRec *r, uint64_t b) { return r->nsusp + __builtin_popcountll(r->susp & (b - 1)); }

/* A reference of the suspect `cur`. */
static inline __attribute__((always_inline)) void gcw_explain(JSGCReader *w, void *gp)
{
    uintptr_t p = (uintptr_t)gp;
    uint64_t b = GCW_BIT(p);
    GCWRec *r;

    if (unlikely(p & 7) || (r = gcw_rec(w, p)) == NULL)
        return;
    if (r->susp & b) {
        w->rest[gcw_index(r, b)]--;
    } else if (unlikely((r->mark & b) && !(r->obj & b))) {
        gcw_met(w, p, 1);
    }
}
/* The references of all suspects, with `f`. The objects come in time into the cache. */
static inline __attribute__((always_inline)) bool gcw_each(JSGCReader *w, GCWRef *f)
{
    struct { uintptr_t p; GCWRec *r; uint32_t i; } ring[GCW_RING];
    uint32_t in = 0, out = 0, i = 0;
    uint64_t m = 0;
    size_t k = 0;
    GCWRec *r = NULL;

    for (;;) {
        while (in - out < GCW_RING) {
            while (m == 0 && k < (size_t)w->rec_n * GCW_RECS) {
                r = &w->recs[k / GCW_RECS][k % GCW_RECS];
                m = r->susp;
                k++;
            }
            if (m == 0)
                break;
            {
                uintptr_t p = GCW_ADDR(w, r, k - 1, ctz64(m));

                ring[in % GCW_RING].p = p;
                ring[in % GCW_RING].r = r;
                ring[in++ % GCW_RING].i = i;
                __builtin_prefetch((void *)(p - 8));
                __builtin_prefetch((void *)(p + 56));
            }
            m &= m - 1;
            i++;
        }
        if (in == out)
            return true;
        if (in - out > GCW_RING / 2)
            gcw_ahead(w, ring[(out + GCW_RING / 2) % GCW_RING].p);
        if ((out & 1023) == 0 && gcw_cancelled(w))
            return false;
        {
            uintptr_t p = ring[out % GCW_RING].p;

            r = ring[out % GCW_RING].r;
            w->cur = ring[out++ % GCW_RING].i;
            if (gcw_head((void *)p).h.gc_obj_type == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE)
                gcw_copied(w, r, GCW_BIT(p), f);    /* that is all of it */
            else {
                gcw_edges(w, (void *)p, f);
                if (unlikely(r->spec & GCW_BIT(p)))
                    gcw_copied(w, r, GCW_BIT(p), f);
            }
            /* the walk over the bits goes on where it was */
            r = k != 0 ? &w->recs[(k - 1) / GCW_RECS][(k - 1) % GCW_RECS] : NULL;
        }
    }
}

/* Then the others: their counts are compared with the references that they have to each other. */
static bool gcw_suspects(JSGCReader *w)
{
    uint32_t n = 0, i;
    bool some = false;
    size_t old, old0, before, tried = 0;
    uintptr_t p;
    uint64_t m;
    GCWRec *r;
    size_t k;

    for (k = 0; k < (size_t)w->rec_n * GCW_RECS; k++) {
        r = &w->recs[k / GCW_RECS][k % GCW_RECS];
        r->susp = r->obj & ~r->mark;
        r->nsusp = n;
        n += __builtin_popcountll(r->susp);
    }
    w->tell.suspects += n;
    w->walk_all = w->seen + n;
    if (n == 0)
        return true;
    /* The caches of bytecode are copied for the suspects alone: they are few. */
    w->spec_n = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m)
        if ((r->spec & GCW_BIT(p)) && gcw_head((void *)p).h.gc_obj_type == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && !gcw_ask(w, p, r))
            return false;
    gcw_ask_send(w);
    if (!gcw_ask_done(w))
        return false;

    w->rest = gcw_tab(w, NULL, ((size_t)n + 1) * 4);
    if (w->rest == NULL)
        return false;
    i = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m) {
        union GCWHead h = gcw_head((void *)p);

        /* what is parked or in the table of a search has no count of its own: it counts as held */
        w->rest[i] = h.h.gc_obj_type == JS_GC_OBJ_NONE || h.h.ref_count <= 0 || h.h.ref_count >= GCW_HELD / 2 || h.h.in_zct || h.h.enrolled || h.h.mark ? GCW_HELD : h.h.ref_count;
        i++;
    }
    if (!gcw_each(w, gcw_explain))
        return false;
    w->explained = true;
    old = old0 = w->learned_n;
    before = w->seen;
    i = 0;
    GCW_FOR_BITS(w, susp, p, r, k, m) {
        if (w->rest[i] != 0) {
            some = true;
            if (w->rest[i] > 0 && w->rest[i] < GCW_HELD / 2)
                gcw_push(w, (void ***)&w->learned, &w->learned_n, &w->learned_cap, (void *)p);
            gcw_live(w, (void *)p);
            /* Worth to be learned are those that much hangs on. The others are mostly held by what is newer than this walk, and cost little as suspects. */
            if (++tried % 64 == 0) {
                gcw_trace(w);
                if (w->seen - before < 64 * 50)
                    w->learned_n = old;
                old = w->learned_n;
                before = w->seen;
            }
        }
        i++;
    }
    if (some) {
        gcw_trace(w);
        gcw_wait_done(w);
        if (tried > 64 && w->seen - before < 64 * 50)
            w->learned_n = old;
        w->tell.learned_new += w->learned_n - old0;
        if (gcw_cancelled(w))
            return false;
    }
    return true;
}

/* Which roots stay: those with references that were not met. */
static void gcw_learn(JSGCReader *w)
{
    size_t i, n = 0, l = 0;
    bool much = false;

    for (i = 0; i < w->loose_n; i++) {          /* still a suspect, and not held */
        GCWRec *r = gcw_rec(w, w->loose[i]);

        if (r != NULL && (r->obj & GCW_BIT(w->loose[i])) && !(r->mark & GCW_BIT(w->loose[i])))
            w->loose[l++] = w->loose[i];
    }
    w->loose_n = l;
    for (i = 0; i < w->learned_n; i++) {
        uintptr_t p = w->learned[i];
        union GCWHead h = gcw_head((void *)p);
        GCWRoot *t = gcw_met(w, p, 0);

        if (h.h.gc_obj_type == JS_GC_OBJ_NONE)
            continue;
        if (t != NULL && h.h.ref_count > 0 && h.h.ref_count <= t->met) {
            much |= t->used;
            w->tell.forgotten++;
            if (h.h.gc_obj_type == JS_GC_OBJ_TYPE_JS_CONTEXT)
                gcw_push(w, (void ***)&w->loose, &w->loose_n, &w->loose_cap, (void *)p);
            continue;
        }
        if (h.h.gc_obj_type != JS_GC_OBJ_TYPE_JS_CONTEXT)
            w->learned[n++] = p;
    }
    w->learned_n = n;
    if (w->loose_n != 0)
        qsort(w->loose, w->loose_n, sizeof(*w->loose), gcw_ptr_cmp);
    w->again = much && !w->was_again;           /* what hung on it is found by the next walk, which begins at once */
    w->was_again = w->again;
}

/* What nothing was found to hold are the members: `susp` and `nsusp` are theirs from here on. */
static bool gcw_members(JSGCReader *w)
{
    uint32_t n = 0, i = 0;
    uintptr_t p;
    uint64_t m;
    GCWRec *r;
    size_t k;

    for (k = 0; k < (size_t)w->rec_n * GCW_RECS; k++) {
        r = &w->recs[k / GCW_RECS][k % GCW_RECS];
        r->susp = r->obj & ~r->mark;
        if (unlikely(w->read_all == 1 || (w->read_all == 2 && (k & 4))))
            r->susp = r->obj;
        r->nsusp = n;
        n += __builtin_popcountll(r->susp);
    }
    w->mem_n = n;
    if (n == 0)
        return true;
    w->mem = gcw_tab(w, NULL, (size_t)n * sizeof(*w->mem));
    w->rc = gcw_tab(w, NULL, (size_t)n * 4);
    w->dead = gcw_tab(w, NULL, n);
    w->note = gcw_tab(w, NULL, (size_t)n * sizeof(*w->note));
    w->lg_at = gcw_tab(w, NULL, ((size_t)n + 1) * 4);
    w->hit = gcw_tab(w, NULL, (size_t)n * 4);
    w->off = gcw_tab(w, NULL, n);
    if (!w->off || !w->mem || !w->rc || !w->dead || !w->note || !w->lg_at || !w->hit)
        return false;
    GCW_FOR_BITS(w, susp, p, r, k, m)
        w->mem[i++] = gcw_tagged(w, p);
    return true;
}

#define GCW_FENCE() __atomic_thread_fence(__ATOMIC_ACQUIRE)

static inline bool gcw_has_map(const GCWObject *o) { return o->o.class_id == JS_CLASS_MAP || o->o.class_id == JS_CLASS_SET; }

/* Two notes that differ in one part have two words, and others the same once in 2^64. 0: nothing was noted. */
static inline uint64_t gcw_note_word(const GCWNote *t)
{
    const uint64_t part[4] = { t->sh, t->prop, t->vals, (uint64_t)t->n << 32 | t->m };
    uint64_t h = 0;
    int i;

    for (i = 0; i < 4; i++) {
        h = (h ^ part[i]) * 0x9E3779B97F4A7C15;
        h ^= h >> 32;
    }
    return h;
}

/* How many slots the ordinary object at `p` has, and its words. The address of a shape can come back with another shape in it: so address, number, and the address
   again. */
static bool gcw_note_one(JSGCReader *w, uintptr_t p, GCWNote *t, GCWObject *obj)
{
    const JSObject *q = (const JSObject *)p;
    GCWObject o;
    int k;

    t->vals = t->m = 0;
    if (!gcw_ok(w, p, offsetof(JSObject, u)))
        return false;
    for (k = 0; ; k++) {
        t->sh = gcw_u64(&q->shape);
        if (k == 8 || !gcw_ok(w, t->sh, sizeof(JSShape)))
            return false;
        GCW_FENCE();
        t->n = gcw_u32(&((JSShape *)t->sh)->prop_count);
        GCW_FENCE();
        if (gcw_u64(&q->shape) == t->sh)
            break;
    }
    if (!gcw_object(w, &o, q))
        return false;
    *obj = o;
    t->prop = (uintptr_t)o.o.prop;
    if (o.o.class_id == JS_CLASS_ARRAY && JS_ARR_GENERIC(&o.o)) {
        t->vals = (uintptr_t)o.o.u.array.u.values;
        t->m = js_array_held(&o.o);
    } else if (gcw_has_map(&o)) {
        t->vals = (uintptr_t)o.o.u.map_state;
        if (!gcw_ok(w, t->vals, sizeof(JSMapState)))
            return false;
        t->m = gcw_u32(&o.o.u.map_state->record_count);
    }
    return true;
}

/* A reference for the log. */
static inline __attribute__((always_inline)) void gcw_log(JSGCReader *w, void *gp)
{
    uintptr_t p = (uintptr_t)gp;
    uint64_t b = GCW_BIT(p);
    GCWRec *r;

    if ((p & 7) || (r = gcw_rec(w, p)) == NULL || !(r->susp & b))
        return;
    if (unlikely(w->lg_n == w->lg_cap) && !gcw_grow(w, &w->lg, &w->lg_cap, w->lg_n + 1, sizeof(*w->lg))) {
        w->failed = true;
        return;
    }
    w->lg[w->lg_n++] = gcw_index(r, b);
}

#ifdef QJS_GC_TRACE
/* For tests: the reader stops before it reads the slot `at` of `obj` (an element, or how many records of a map it has read; -1 - k for the property k), and goes on
   when the program says so, or when the walk is cancelled. */
static struct { uintptr_t obj; int at; int stopped, go; uintptr_t apart[4]; int apart_n; } gcw_pause;
static no_inline void gcw_pause_here(JSGCReader *w)
{
    __atomic_store_n(&gcw_pause.stopped, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&gcw_pause.go, __ATOMIC_ACQUIRE) && !gcw_cancelled(w))
        usleep(20);
    __atomic_store_n(&gcw_pause.obj, 0, __ATOMIC_RELAXED);
}
static bool gcw_apart(uintptr_t p)
{
    int i;

    for (i = 0; i < gcw_pause.apart_n; i++)
        if (gcw_pause.apart[i] == p)
            return true;
    return false;
}
#define GCW_PAUSE(w, p, k) do { if (unlikely(__atomic_load_n(&gcw_pause.obj, __ATOMIC_ACQUIRE) == (p)) && gcw_pause.at == (int)(k)) gcw_pause_here(w); } while (0)
/* 0: stop at the slot `at` of `obj`; 1: does it stand there? 2: it goes on; 3: how many commits there were; 4: how many walks have ended;
   5: `obj` is never a member, like an object that the walk found alive, and got a reference to a suspect later; 6: whose turn it is (GCW_IDLE ...), -1 without a
   reader; 7: what the search in pieces is at (GCP_IDLE ...);
   8: how many collections in one stop the last resort was, 9: searches of the whole heap in pieces, 10: the most memory that was kept for the reader */
int64_t js_gc_reader_pause(JSRuntime *rt, int op, JSValueConst obj, int at)
{
    JSGCReader *w = rt->gcw;

    switch (op) {
    case 0:
        gcw_pause.at = at;
        gcw_pause.stopped = gcw_pause.go = 0;
        __atomic_store_n(&gcw_pause.obj, (uintptr_t)JS_VALUE_GET_PTR(obj), __ATOMIC_RELEASE);
        return 0;
    case 1:
        return __atomic_load_n(&gcw_pause.stopped, __ATOMIC_ACQUIRE);
    case 2:
        __atomic_store_n(&gcw_pause.go, 1, __ATOMIC_RELEASE);
        return 0;
    case 3:
        return w != NULL ? (int64_t)w->commits : -1;
    case 5:
        if (gcw_pause.apart_n < 4)
            gcw_pause.apart[gcw_pause.apart_n++] = (uintptr_t)JS_VALUE_GET_PTR(obj);
        return gcw_pause.apart_n;
    case 6:
        return w == NULL ? -1 : w->carrying ? GCW_CARRY : __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);
    case 7:
        return rt->gcp.phase;
    case 8:
        return rt->gcp.in_one;
    case 9:
        return rt->gcl.st_full;
    case 10:
        return w == NULL ? -1 : (int64_t)w->kept_most;
    default:
        return w != NULL ? (int64_t)w->walks - (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE) != GCW_IDLE) - w->carrying : -1;
    }
}
#else
#define GCW_PAUSE(w, p, k) ((void)0)
#define gcw_apart(p) false
#endif

/* What the member holds, from exactly the slots that were noted. False if it has others by now: then it lives. That is asked again after the slots were read, for a
   shape that is another one can be at the same address, with an accessor where there was a value. */
static uint8_t gcw_read_one(JSGCReader *w, uintptr_t p, uint64_t note)
{
    const JSObject *q = (const JSObject *)p;
    const GCWShape *e;
    GCWNote t[1];
    GCWObject o;
    uint32_t i;

    if (gcw_head(q).h.gc_obj_type != JS_GC_OBJ_TYPE_JS_OBJECT) {
        gcw_edges(w, (void *)p, gcw_log);
        return gcw_head(q).h.gc_obj_type == JS_GC_OBJ_TYPE_VAR_REF && gcw_ok(w, p, sizeof(JSVarRef)) && gcw_u8(&((JSVarRef *)p)->is_detached) ? GCW_PLAIN : GCW_DEAD;
    }
    /* nothing was noted: the block was no object then, and is a new one now */
    if (note == 0 || !gcw_note_one(w, p, t, &o) || gcw_note_word(t) != note)
        return 0;
    gcw_log(w, (void *)t->sh);
    if (t->n != 0) {
        uint32_t *pr;

        e = gcw_shape(w, t->sh);
        if (e->n != t->n || !gcw_ok(w, t->prop, (size_t)t->n * sizeof(JSProperty)))
            return 0;
        if (likely(e->plain)) {
            for (i = 0; i < t->n; i++) {
                GCW_PAUSE(w, p, -1 - (int)i);
                gcw_value_edge(w, &o.o.prop[i].u.value, gcw_log);
            }
        } else {
            pr = (uint32_t *)((JSShape *)t->sh)->hash_table + (size_t)gcw_u32(&((JSShape *)t->sh)->prop_hash_mask) + 1;
            if (!gcw_ok(w, (uintptr_t)pr & ~(uintptr_t)7, (size_t)t->n * sizeof(JSShapeProperty) + 8))
                return 0;
            for (i = 0; i < t->n; i++, pr += 2) {
                union { uint32_t w; struct { uint32_t next : 26, flags : 6; } b; } u;

                GCW_PAUSE(w, p, -1 - (int)i);
                u.w = gcw_u32(pr);
                if (gcw_u32(pr + 1) == JS_ATOM_NULL)
                    continue;
                if (!(u.b.flags & JS_PROP_TMASK))
                    gcw_value_edge(w, &o.o.prop[i].u.value, gcw_log);
                else if ((u.b.flags & JS_PROP_TMASK) == JS_PROP_VARREF)
                    gcw_log(w, (void *)(uintptr_t)gcw_u64(&o.o.prop[i].u.var_ref));
            }
        }
    }
    if (o.o.class_id == JS_CLASS_BYTECODE_FUNCTION) {
        JSFunctionBytecode *b = o.o.u.func.function_bytecode;
        uint32_t n;

        gcw_log(w, b);
        gcw_log(w, o.o.u.func.home_object);
        if (o.o.u.func.var_refs != NULL) {
            if (!gcw_ok(w, (uintptr_t)b, sizeof(*b)))
                return 0;
            n = gcw_u16(&b->closure_var_count);
            if (!gcw_ok(w, (uintptr_t)o.o.u.func.var_refs, (size_t)n * sizeof(void *)))
                return 0;
            for (i = 0; i < n; i++)
                gcw_log(w, (void *)(uintptr_t)gcw_u64(&o.o.u.func.var_refs[i]));
        }
    } else if (o.o.class_id == JS_CLASS_ARRAY && JS_ARR_GENERIC(&o.o)) {
        const JSValue *v = (const JSValue *)t->vals;

        if (t->m != 0 && !gcw_ok(w, t->vals, (size_t)t->m * sizeof(*v)))
            return 0;
        for (i = 0; i < t->m; i++) {
            GCW_PAUSE(w, p, i);
            gcw_value_edge(w, &v[i], gcw_log);
        }
    } else if (gcw_has_map(&o)) {
        const JSMapState *ms = (const JSMapState *)t->vals;
        const struct list_head *head = &ms->records, *el;

        el = (const struct list_head *)(uintptr_t)gcw_u64(&head->next);
        for (i = 0; i < t->m; ) {               /* new ones come at the end */
            const JSMapRecord *mr = (const JSMapRecord *)((uintptr_t)el - offsetof(JSMapRecord, link));     /* any number, until gcw_ok has seen it */

            GCW_PAUSE(w, p, i);
            if (el == head || !gcw_ok(w, (uintptr_t)mr, sizeof(*mr)))
                return 0;
            if (!gcw_u8((const uint8_t *)&mr->empty)) {     /* deleted ones stay while an iterator stands on them */
                gcw_value_edge(w, &mr->key, gcw_log);
                gcw_value_edge(w, &mr->value, gcw_log);
                i++;
            }
            el = (const struct list_head *)(uintptr_t)gcw_u64(&el->next);
        }
    } else if (o.o.class_id == JS_CLASS_C_FUNCTION) {
        gcw_log(w, o.o.u.cfunc.realm);
    }
    GCW_FENCE();
    if (gcw_u64(&q->shape) != t->sh || gcw_u32(&((JSShape *)t->sh)->prop_count) != t->n)
        return 0;
    return !o.o.has_weak_ref && (o.o.class_id == JS_CLASS_OBJECT || o.o.class_id == JS_CLASS_ARRAY || o.o.class_id == JS_CLASS_BYTECODE_FUNCTION) ? GCW_PLAIN : GCW_DEAD;
}

/* Every address of a shape is read anew. */
static bool gcw_shapes_forget(JSGCReader *w)
{
    memset(w->shapes, 0, GCW_SHAPES * sizeof(*w->shapes));
    return !gcw_cancelled(w);
}

static void gcw_note_all(JSGCReader *w)
{
    uint32_t i;

    if (!gcw_shapes_forget(w))
        return;
    w->spec_n = 0;
    for (i = 0; i < w->mem_n; i++) {
        uintptr_t p = w->mem[i] & ~(uintptr_t)7;
        GCWObject o;
        GCWNote t;
        GCWRec *r;

        if (i + 8 < w->mem_n)
            __builtin_prefetch((void *)((w->mem[i + 8] & ~(uintptr_t)7) - 8));
        if ((i & 1023) == 0 && gcw_cancelled(w))
            return;
        if (p != 0 && gcw_head((void *)p).h.gc_obj_type == JS_GC_OBJ_TYPE_JS_OBJECT) {
            w->dead[i] = gcw_note_one(w, p, &t, &o);
            w->note[i] = w->dead[i] ? gcw_note_word(&t) : 0;
        } else {
            w->dead[i] = p != 0;
        }
        if (p != 0 && (r = gcw_rec(w, p))->spec & GCW_BIT(p))
            if (!gcw_ask(w, p, r))
                return;
    }
    memset(w->at, 0, (size_t)w->at_n * sizeof(*w->at));     /* what was copied for the walk */
}

static void gcw_read_all(JSGCReader *w)
{
    uint32_t i;

    if (!gcw_shapes_forget(w))
        return;
    w->lg_n = 0;
    for (i = 0; i < w->mem_n; i++) {
        uintptr_t p = w->mem[i] & ~(uintptr_t)7;
        GCWRec *r;

        w->lg_at[i] = (uint32_t)w->lg_n;
        if (i + 12 < w->mem_n) {
            __builtin_prefetch((void *)((w->mem[i + 12] & ~(uintptr_t)7) - 8));
            if (w->dead[i + 6])
                gcw_ahead(w, w->mem[i + 6] & ~(uintptr_t)7);
        }
        if ((i & 1023) == 0 && gcw_cancelled(w))
            return;
        if (!w->dead[i])
            continue;
        r = gcw_rec(w, p);
        if (gcw_head((void *)p).h.gc_obj_type != JS_GC_OBJ_TYPE_FUNCTION_BYTECODE)      /* all that bytecode holds was copied */
            w->dead[i] = gcw_read_one(w, p, w->note[i]);
        if (r->spec & GCW_BIT(p))
            gcw_copied(w, r, GCW_BIT(p), gcw_log);
        if (unlikely(w->lg_n > UINT32_MAX / 2))
            w->failed = true;
        if (!w->dead[i])
            w->lg_n = w->lg_at[i];
    }
    w->lg_at[i] = (uint32_t)w->lg_n;
    gcw_tab_free(w, w->note);
    w->note = NULL;
}

static inline void gcw_push32(JSGCReader *w, uint32_t i)
{
    if (unlikely(w->todo_n == w->todo_cap) && !gcw_grow(w, &w->todo, &w->todo_cap, w->todo_n + 1, sizeof(*w->todo)))
        w->failed = true;
    else
        w->todo[w->todo_n++] = i;
}

/* What those in `todo` reach among the dead is dead no more. False if there is more to do than `budget`. */
static bool gcw_leave_out(JSGCReader *w, size_t budget)
{
    while (w->todo_n != 0 && !w->failed) {
        uint32_t i = w->todo[--w->todo_n], k;

        for (k = w->lg_at[i]; k < w->lg_at[i + 1]; k++) {
            uint32_t x = w->lg[k];

            if (budget-- == 0) {
                gcw_push32(w, i);
                return false;
            }
            if (w->dead[x]) {
                w->dead[x] = 0;
                gcw_push32(w, x);
            }
        }
    }
    return true;
}

static inline void gcw_refuse(JSGCReader *w, uint32_t i)
{
    if (w->dead[i]) {
        w->dead[i] = 0;
        gcw_push32(w, i);
    }
}

/* After T2; or the JS thread had too much to leave out. */
static void gcw_prove(JSGCReader *w)
{
    uint32_t i, k;

    if (w->asks != 0) {
        gcw_leave_out(w, SIZE_MAX);
        return;
    }
    w->sum = gcw_tab(w, NULL, (size_t)w->mem_n * 4);
    if (w->sum == NULL) {
        w->failed = true;
        return;
    }
    for (k = 0; k < w->lg_n; k++) {
        if (k + 16 < w->lg_n)
            __builtin_prefetch(&w->sum[w->lg[k + 16]], 1);
        w->sum[w->lg[k]]++;
    }
    for (i = 0; i < w->mem_n; i++) {
        uintptr_t p = w->mem[i] & ~(uintptr_t)7;

        if (i + 16 < w->mem_n)
            __builtin_prefetch((void *)((w->mem[i + 16] & ~(uintptr_t)7) - 8));
        if ((i & 1023) == 0 && gcw_cancelled(w))
            return;
        if (w->dead[i] && (w->sum[i] != w->rc[i] || gcw_head((void *)p).h.ref_count != 0))
            gcw_refuse(w, i);
    }
    for (i = 0; i < w->hit_t2; i++)
        gcw_refuse(w, w->hit[i]);
    while (w->todo_n != 0 && !w->failed) {
        i = w->todo[--w->todo_n];
        for (k = w->lg_at[i]; k < w->lg_at[i + 1]; k++) {
            uint32_t x = w->lg[k];

            w->sum[x]--;
            if (w->dead[x] && w->sum[x] != w->rc[x])
                gcw_refuse(w, x);
        }
    }
    gcw_tab_free(w, w->sum);
    w->sum = NULL;
}

static void gcw_walk(JSGCReader *w)
{
    bool ok;

    w->failed = false;
    w->spec_n = w->sp = w->wait_n = w->seen = 0;
    w->mem_n = 0;
    w->again = false;
    w->explained = false;
    ok = gcw_begin_walk(w) && gcw_reach(w) && gcw_suspects(w);
    if (ok)
        gcw_learn(w);
    gcw_tab_free(w, w->rest);
    gcw_tab_free(w, w->lt);
    gcw_tab_free(w, w->stk);
    gcw_tab_free(w, w->wait);
    w->rest = NULL;
    w->lt = NULL;
    w->stk = w->wait = NULL;
    w->stk_cap = w->wait_cap = 0;
    if (!ok || !gcw_members(w))
        w->mem_n = 0;
    if (w->map_at > w->tell.table_most)
        w->tell.table_most = w->map_at;
}

static void js_mem_free_kept(void *p)
{
    while (p != NULL) {
        void *next = ((void **)p)[1];

        __builtin_free(p);
        p = next;
    }
}

/* What a walk needed and what was kept for it. */
static void gcw_old_tables(JSGCReader *w);
static void gcw_drop(JSGCReader *w)
{
    if (__atomic_exchange_n(&w->old_tables, 0, __ATOMIC_ACQUIRE))
        gcw_old_tables(w);
    js_mem_free_kept(w->kept);
    if (w->map != NULL)
        munmap(w->map, w->map_size);
    w->map = NULL;
    {
        void *t[] = { w->mem, w->rc, w->sum, w->dead, w->note, w->lg_at, w->lg, w->todo, w->hit, w->off };
        size_t i;

        for (i = 0; i < countof(t); i++)
            gcw_tab_free(w, t[i]);
    }
    w->mem = NULL;
    w->rc = w->sum = NULL;
    w->dead = w->off = NULL;
    w->note = NULL;
    w->lg_at = w->lg = w->todo = w->hit = NULL;
    w->lg_n = w->lg_cap = w->todo_n = w->todo_cap = 0;
    gcw_tab_free(w, w->at);
    gcw_tab_free(w, w->held);
    gcw_tab_free(w, w->spec);
    w->kept = NULL;
    w->at = NULL;
    w->held = NULL;
    w->spec = NULL;
    w->held_cap = w->spec_cap = 0;
}

/* The last of the two threads takes it away. */
static void gcw_unref(JSGCReader *w)
{
    size_t i;

    if (__atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    gcw_drop(w);
    gcw_old_tables(w);
    __builtin_free(w->cr);
    sem_destroy(&w->wake);
    {
        void *t[] = { w->reg, w->huge, w->large, w->root, w->learned, w->loose };

        for (i = 0; i < countof(t); i++)
            gcw_tab_free(w, t[i]);
    }
    __builtin_free(w->special);
    __builtin_free(w);
}

#include <linux/perf_event.h>
#include <sys/syscall.h>
/* Cycles of this thread in user mode, as perf stat counts them; only for QJS_GC_STATS. */
static uint64_t gcw_clock(JSGCReader *w)
{
    uint64_t v = 0;

    if (likely(!w->timed))
        return 0;
    if (w->perf_fd == 0) {
        struct perf_event_attr a = { .type = PERF_TYPE_HARDWARE, .size = sizeof(a), .config = PERF_COUNT_HW_CPU_CYCLES, .exclude_kernel = 1, .exclude_hv = 1 };

        w->perf_fd = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
    }
    return w->perf_fd > 0 && read(w->perf_fd, &v, sizeof(v)) == sizeof(v) ? v : js_cycles();
}

static void gcw_thread(void *opaque)
{
    JSGCReader *w = opaque;

    for (;;) {
        uint64_t t;
        int s;

        /* a walk that waited for copies may have taken the last call already: so it is looked at before each wait */
        while (!__atomic_load_n(&w->quit, __ATOMIC_ACQUIRE) && sem_wait(&w->wake) != 0);
        if (__atomic_load_n(&w->quit, __ATOMIC_ACQUIRE))
            break;
        s = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);
        if (s != GCW_WALK && s != GCW_DROP && s != GCW_NOTE && s != GCW_READ && s != GCW_PROVE)
            continue;
        t = gcw_clock(w);
        if (unlikely(w->stall != 0) && s != GCW_DROP)
            usleep((useconds_t)w->stall * 1000);
        switch (s) {
        case GCW_WALK:
            gcw_walk(w);
            s = w->mem_n != 0 ? GCW_ARM : GCW_READY;
            break;
        case GCW_NOTE:
            gcw_note_all(w);
            s = GCW_NOTED;
            break;
        case GCW_READ:
            gcw_read_all(w);
            s = GCW_ASK;
            break;
        case GCW_PROVE:
            gcw_prove(w);
            s = GCW_PROVEN;
            break;
        default:
            gcw_drop(w);
            s = GCW_IDLE;
        }
        __atomic_fetch_add(&w->cycles, gcw_clock(w) - t, __ATOMIC_RELAXED);
        w->tell.learned = w->learned_n;
        w->t_done = js_cycles();
        __atomic_store_n(&w->state, s, __ATOMIC_RELEASE);
    }
    if (w->perf_fd > 0)
        close(w->perf_fd);
    gcw_unref(w);
}

/* ---- the JS thread ---- */

#ifdef QJS_GC_TRACE
/* For tests: the region `r` that the reader named is one, or was when the walk began and is kept. */
static void gcw_check_region(JSRuntime *rt, uintptr_t r)
{
    void *k;
    uint32_t i;

    for (i = 0; i < rt->arena_state.reg_n; i++)
        if (JS_PLACE(rt->arena_state.reg[i]) == r)
            return;
    for (k = rt->gcw->kept; k != NULL; k = ((void **)k)[1])
        if ((uintptr_t)k == r)
            return;
    fprintf(stderr, "gc thread: %p is no region\n", (void *)r);
    abort();
}
#endif
/* `t`, which the reader named: is it an object now? Exact: its memory is kept, so the arena that it was in is one still, or its memory is that of a region,
   which may be cut in another way by now. */
static bool gcw_is_object(JSRuntime *rt, uintptr_t t)
{
    JSGCObjectHeader *h = (JSGCObjectHeader *)(t & ~(uintptr_t)7);
    uintptr_t a = (uintptr_t)container_of(h, JSMallocBlockHeader, user_data);

    if (a - (uintptr_t)Y_BASE < Y_REGION_SZ) {
        YChunk *c = Y_CHUNK_OF(h);
        uint32_t i;

        if (c->nur != rt->nursery || c->stride < Y_CELL_MIN || (a & (y_chunk_sz - 1)) < 64)
            return false;
        i = (uint32_t)((a & (y_chunk_sz - 1)) - 64) / c->stride;
        if ((uintptr_t)c + 64 + (size_t)i * c->stride != a || !(Y_OCC_OF(c)[i / 64] >> (i % 64) & 1))
            return false;
    } else if ((t & 7) == GCW_TAG_LARGE) {
        if (!js_large_has(&rt->arena_state, (uintptr_t)h))
            return false;
    } else if ((t & 7) == GCW_TAG_REGION) {
        uintptr_t r = a & ~(uintptr_t)(JS_REGION_SIZE - 1);
        JSArena *ar = (JSArena *)(r + 64 + (a - r - 64) / JS_REGION_STRIDE * JS_REGION_STRIDE);
        uint32_t i, size;

#ifdef QJS_GC_TRACE
        gcw_check_region(rt, r);
#endif
        if (a < (uintptr_t)ar->blocks || ar->block_size_idx >= JS_ARENA_BLOCK_SIZE_COUNT)
            return false;
        size = arena_block_sizes[ar->block_size_idx];
        i = (uint32_t)(a - (uintptr_t)ar->blocks) / size;
        if (i >= (JS_ARENA_SIZE - sizeof(JSArena)) / size || (uintptr_t)ar->blocks + (size_t)i * size != a)
            return false;
    }
    if (JS_REF_COUNT(h) <= 0 || JS_REF_COUNT(h) >= GCL_MEMBER || JS_GC_IN_ZCT(h) || JS_GC_MARK(h) || JS_GC_ENROLLED(h))
        return false;
    switch (JS_GC_TYPE(h)) {
    case JS_GC_OBJ_TYPE_JS_OBJECT:
        return ((JSObject *)h)->shape != NULL;
    case JS_GC_OBJ_TYPE_VAR_REF:
        return ((JSVarRef *)h)->is_detached || ((JSVarRef *)h)->is_coro;
    case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
    case JS_GC_OBJ_TYPE_WASM:
        return !JS_GC_NOTRACE(h);
    case JS_GC_OBJ_TYPE_SHAPE:
    case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
    case JS_GC_OBJ_TYPE_JS_CONTEXT:
        return true;
    default:
        return false;
    }
}

static void gcw_copy_one(JSRuntime *rt, JSGCObjectHeader *p)
{
    JSGCReader *w = rt->gcw;

    if (unlikely(w->held_n == w->held_cap) && !gcw_grow(w, &w->held, &w->held_cap, w->held_n + 1, sizeof(void *))) {
        __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
        return;
    }
    w->held[w->held_n++] = p;
}

/* What the reader could not read of `gp`: what its class or a weak reference to it holds, and properties that are no values. */
static void gcw_copy_object(JSRuntime *rt, JSGCReader *w, const GCWSpec *s)
{
    JSObject *p = (JSObject *)(s->p & ~(uintptr_t)7);
    size_t at = w->held_n;

    w->by_class[JS_GC_TYPE(&p->header) != JS_GC_OBJ_TYPE_JS_OBJECT || p->class_id > 254 ? 255 : p->class_id]++;
    gcw_copy_one(rt, NULL);
    if (JS_GC_TYPE(&p->header) == JS_GC_OBJ_TYPE_JS_OBJECT) {
        JSShapeProperty *pr = get_shape_prop(p->shape);
        int i;

        for (i = 0; i < p->shape->prop_count; i++, pr++)
            if (pr->atom != JS_ATOM_NULL && ((pr->flags & JS_PROP_TMASK) == JS_PROP_GETSET || (pr->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT))
                mark_prop_special(rt, &p->prop[i], pr, gcw_copy_one);
        if (p->has_weak_ref)
            mark_weak_map_value(rt, weak_head(rt, p), gcw_copy_one);
        if (p->class_id >= w->special_n || w->special[p->class_id])
            if (rt->class_array[p->class_id].gc_mark != NULL)
                rt->class_array[p->class_id].gc_mark(rt, JS_MKPTR(JS_TAG_OBJECT, p), gcw_copy_one);
    } else {
        mark_children(rt, &p->header, gcw_copy_one);
    }
    if (w->held_n > at) {
        w->held[at] = (void *)(w->held_n - at - 1);
        w->at[s->i] = (uint32_t)at + 1;
    }
}

/* A member is used, or what it holds changes without being counted: it has its count again. */
static inline uint32_t gcw_number(JSGCReader *w, const void *p)
{
    GCWRec *r = gcw_rec(w, (uintptr_t)p);
    uint32_t i;

    assert(r != NULL && (r->susp & GCW_BIT(p)));
    i = gcw_index(r, GCW_BIT(p));
    assert((w->mem[i] & ~(uintptr_t)7) == (uintptr_t)p);
    return i;
}

static void gcw_count_back(JSRuntime *rt, JSGCReader *w, uint32_t i)
{
    JSGCObjectHeader *p = (JSGCObjectHeader *)(w->mem[i] & ~(uintptr_t)7);

    JS_GC_ENROLLED(p) = 0;
    JS_REF_COUNT(p) += w->rc[i];
    if (unlikely(JS_REF_COUNT(p) <= 0))         /* that was the last reference */
        gcp_later(rt, p);
}
static no_inline void gcw_touch(JSRuntime *rt, JSGCObjectHeader *p)
{
    JSGCReader *w = gcw_holder(rt);
    uint32_t i = gcw_number(w, p);

    if (w->committed && w->dead[i] && (JS_REF_COUNT(p) < 0 || rt->gcw_carry)) {
        /* It is given up: by other garbage, or by a weak map that goes before the key does to which the value belongs. A plain one is freed without its count. No
           count stays below zero: that is what a cell of the nursery has. */
        if (w->dead[i] != GCW_PLAIN)
            w->rc[i] += JS_REF_COUNT(p);
        JS_REF_COUNT(p) = 0;
        return;
    }
#ifdef QJS_GC_TRACE
    if (w->off[i] || (w->committed && w->dead[i])) {
        fprintf(stderr, "gc thread: %p (type %d class %d) is used, and was %s\n", (void *)p, (int)JS_GC_TYPE(p),
                JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT ? ((JSObject *)p)->class_id : -1, w->off[i] ? "let go before" : "proven dead");
        abort();
    }
#endif
    w->hit[w->hit_n++] = i;
    w->off[i] = 1;
    gcw_count_back(rt, w, i);
}

/* See gcp_gone. */
static no_inline bool gcw_gone(JSRuntime *rt, const void *p)
{
    JSGCReader *w = gcw_holder(rt);

    if (!JS_GC_ENROLLED(p))
        return w->committed && JS_GC_MARK(p);
    if (w->committed && w->dead[gcw_number(w, p)])
        return true;
    gcw_touch(rt, (JSGCObjectHeader *)p);
    return false;
}

static inline void gcw_say(JSGCReader *w, int state)
{
    __atomic_store_n(&w->state, state, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}

static void gcw_end(JSRuntime *rt, JSGCReader *w);

/* The caches that name shapes by address, and count nothing, forget them. In T0: after it, who takes a member shape from a cache would not be noticed.
   At the commit: before the memory of one is used again. */
static void gcw_caches_forget(JSRuntime *rt, const JSGCReader *w)
{
    rt->shape_free_epoch += w->has_shapes;
    rt->shape_obs_epoch += w->has_observed;
}

/* The counts are taken out, a few at a time. */
static void gcw_arm(JSRuntime *rt, JSGCReader *w)
{
    w->armed = rt->gcw_set = true;
    for (; w->arm_at < w->mem_n; w->arm_at++) {
        uintptr_t t = w->mem[w->arm_at];
        JSGCObjectHeader *p = (JSGCObjectHeader *)(t & ~(uintptr_t)7);

        if ((w->arm_at & 31) == 31 && gcp_over(rt))
            return;
        if (w->arm_at + 12 < w->mem_n)
            __builtin_prefetch((void *)((w->mem[w->arm_at + 12] & ~(uintptr_t)7) - 8), 1);
        if (!gcw_is_object(rt, t) || gcw_apart((uintptr_t)p) || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_CONTEXT || JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_WASM) {      /* those give counts back their own way */
            w->mem[w->arm_at] = 0;
            w->off[w->arm_at] = 1;
            continue;
        }
        if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_SHAPE) {
            w->has_shapes = true;
            w->has_observed |= ((JSShape *)p)->aot_observed;
        }
        w->rc[w->arm_at] = JS_REF_COUNT(p);
        JS_REF_COUNT(p) = 0;
        JS_GC_ENROLLED(p) = 1;
    }
    w->arm_size = js_old_size(rt);
    w->arm_t = js_cycles();
    __atomic_store_n(&w->state, GCW_ARMED, __ATOMIC_RELEASE);
}

/* Whether the member `t` was not used since it was armed. One that was may be gone, and its header be anything: only the table knows. */
static inline bool gcw_untouched(JSGCReader *w, uintptr_t t)
{
    GCWRec *r = gcw_rec(w, t & ~(uintptr_t)7);

    return !w->off[gcw_index(r, GCW_BIT(t & ~(uintptr_t)7))];
}

/* Whether a class has a mark function of the host. It may move a reference from one of its objects to another without telling anybody: all are copied in one stop. */
static inline bool gcw_of_host(JSRuntime *rt, const GCWSpec *s)
{
    const JSObject *p = (const JSObject *)(s->p & ~(uintptr_t)7);

    return JS_GC_TYPE(&p->header) == JS_GC_OBJ_TYPE_JS_OBJECT && p->class_id >= JS_CLASS_INIT_COUNT && rt->class_array[p->class_id].gc_mark != NULL;
}
/* T0', and what only this thread can read of the members. Those that were touched are refused in any case. */
static void gcw_copy_members(JSRuntime *rt, JSGCReader *w)
{
    size_t i;

    if (w->spec_at == 0) {
        w->held_n = 0;
        for (i = 0; i < w->spec_n; i++)
            if (gcw_untouched(w, w->spec[i].p) && gcw_of_host(rt, &w->spec[i])) {
                gcw_copy_object(rt, w, &w->spec[i]);
                w->spec[i].p = 0;
            }
    }
    for (; w->spec_at < w->spec_n; w->spec_at++) {
        if ((w->spec_at & 15) == 15 && gcp_over(rt))
            return;
        if (w->spec[w->spec_at].p != 0 && gcw_untouched(w, w->spec[w->spec_at].p))
            gcw_copy_object(rt, w, &w->spec[w->spec_at]);
    }
    w->copied += w->spec_n;
    w->spec_at = 0;
    gcw_say(w, GCW_READ);
}

/* For tests: the references that the dead have to each other are counted anew. */
static int32_t *gcw_left_over;
static void gcw_check_edge(JSRuntime *rt, JSGCObjectHeader *c)
{
    if (JS_GC_ENROLLED(c)) {
        uint32_t i = gcw_number(rt->gcw, c);

        if (rt->gcw->dead[i])
            gcw_left_over[i]--;
    }
}
static no_inline void gcw_check(JSRuntime *rt, JSGCReader *w)
{
    uint32_t i, bad = 0;

    gcw_left_over = __builtin_malloc((size_t)w->mem_n * 4);
    memcpy(gcw_left_over, w->rc, (size_t)w->mem_n * 4);
    for (i = 0; i < w->mem_n; i++)
        if (w->dead[i])
            mark_children(rt, (JSGCObjectHeader *)(w->mem[i] & ~(uintptr_t)7), gcw_check_edge);
    for (i = 0; i < w->mem_n; i++) {
        JSGCObjectHeader *p = (JSGCObjectHeader *)(w->mem[i] & ~(uintptr_t)7);

        if (w->dead[i] && (gcw_left_over[i] != 0 || JS_REF_COUNT(p) != 0) && bad++ < 10)
            fprintf(stderr, "gc thread: %p (type %d class %d) was proven dead, had %d counts, %d are not explained, %d are new\n", (void *)p, (int)JS_GC_TYPE(p),
                    JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT ? ((JSObject *)p)->class_id : -1, w->rc[i], gcw_left_over[i], JS_REF_COUNT(p));
    }
    if (bad != 0)
        abort();
    __builtin_free(gcw_left_over);
}

/* What a table needed that is done with. By the reader, or when it runs no more. */
static void gcw_old_tables(JSGCReader *w)
{
    JSGCReader *c = w->cr;
    void *t[] = { c->mem, c->rc, c->dead, c->off, c->hit };
    size_t i;

    if (c->map != NULL)
        munmap(c->map, c->map_size);
    for (i = 0; i < countof(t); i++)
        gcw_tab_free(w, t[i]);
    c->map = NULL;
    c->mem = NULL;
    c->rc = NULL;
    c->dead = c->off = NULL;
    c->hit = NULL;
}

/* The freeing takes the tables that it needs, and the walk ends. */
static void gcw_hand_over(JSRuntime *rt, JSGCReader *w)
{
    JSGCReader *c = w->cr;
    size_t dead = 0;
    uint32_t i;

    if (__atomic_exchange_n(&w->old_tables, 0, __ATOMIC_ACQUIRE))
        gcw_old_tables(w);
    for (i = 0; i < w->mem_n; i++)
        dead += w->dead[i] != 0;
    c->map = w->map; c->map_size = w->map_size; c->top = w->top;
    c->mem = w->mem; c->mem_n = w->mem_n; c->rc = w->rc; c->dead = w->dead; c->off = w->off;
    c->hit = w->hit; c->hit_n = w->hit_n;
    w->map = NULL; w->mem = NULL; w->rc = NULL; w->dead = w->off = NULL; w->hit = NULL;
    w->before = w->began;
    c->arm_at = c->plain_at = 0;
    c->freed = 0;
    c->armed = c->committed = true;
    w->armed = w->committed = false;
    w->carrying = true;
    w->dead_size = w->freed = w->walk_all != 0 ? min_int64(w->size0, (int64_t)((double)w->size0 * (double)dead / (double)w->walk_all)) : 0;
    gcw_end(rt, w);
}

/* The dead are known, if what was touched since the reader was told is left out, with all that it reaches among them: what stays is named by the dead alone. If
   that is much, the reader does it and is asked again. */
static void gcw_commit(JSRuntime *rt, JSGCReader *w)
{
    uint64_t t = js_cycles();
    uint32_t i, n = 0;

    for (; w->hit_t2 < w->hit_n; w->hit_t2++)
        if (w->dead[w->hit[w->hit_t2]]) {
            w->dead[w->hit[w->hit_t2]] = 0;
            gcw_push32(w, w->hit[w->hit_t2]);
        }
    if (!gcw_leave_out(w, w->asks < 3 ? GCW_LEAVE : SIZE_MAX)) {
        w->asks++;
        w->asked++;
        gcw_say(w, GCW_PROVE);
        return;
    }
    if (w->failed)
        return;                                 /* no memory: the next step lets the members go */
    if (unlikely(w->check)) {
        gcw_check(rt, w);
        for (i = 0; i < w->mem_n; i++)
            n += w->dead[i] != 0;
        w->checked += n;
    }
    gcw_caches_forget(rt, w);
    w->carry_size = js_old_size(rt);
    w->commits++;
    gcw_hand_over(rt, w);
    if (js_cycles() - t > w->commit_most)
        w->commit_most = js_cycles() - t;
}

/* Whether `p`, named by garbage that is being freed, is a plain member, whose memory may be gone. */
static inline bool gcw_reaped(JSRuntime *rt, const void *p)
{
    JSGCReader *w = gcw_holder(rt);
    GCWRec *r = gcw_rec(w, (uintptr_t)p);

    return r != NULL && (r->susp & GCW_BIT(p)) && w->dead[gcw_index(r, GCW_BIT(p))] == GCW_PLAIN;
}

/* Whether `p`, which has lost its last reference, is on the lists of the garbage already: it is freed from there. A weak map that goes meanwhile gives up a value whose
   key is dead. */
static no_inline bool gcw_waits(JSRuntime *rt, const void *p)
{
    JSGCReader *w = gcw_holder(rt);
    GCWRec *r;

    return w->committed && JS_GC_MARK(p) && (r = gcw_rec(w, (uintptr_t)p)) != NULL && (r->susp & GCW_BIT(p)) && w->dead[gcw_index(r, GCW_BIT(p))] == GCW_DEAD;
}

/* A value that garbage held. */
static inline void gcw_give_up(JSRuntime *rt, JSValue v)
{
    if (JS_VALUE_HAS_REF_COUNT(v)) {
        if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && gcw_reaped(rt, JS_VALUE_GET_PTR(v)))
            return;
        JS_FreeValueRT(rt, v);
    }
}

/* The plain members that are dead are freed. False if the time is over. */
static bool gcw_free_plain(JSRuntime *rt)
{
    JSGCReader *w = gcw_holder(rt);
    uint32_t n = 0, k, m;

    for (; w->plain_at < w->mem_n; w->plain_at++) {
        uint32_t i = w->plain_at;
        JSObject *p = (JSObject *)(w->mem[i] & ~(uintptr_t)7);
        JSShapeProperty *pr;
        JSShape *sh;

        if (i + 8 < w->mem_n && w->dead[i + 8] == GCW_PLAIN) {
            char *q = (char *)(w->mem[i + 8] & ~(uintptr_t)7);

            __builtin_prefetch(q - 8, 1);
            __builtin_prefetch(q + 56, 1);
        }
        if (w->dead[i] != GCW_PLAIN)
            continue;
        if ((++n & 15) == 0 && gcp_freed(rt, 0))
            return false;
        JS_GC_ENROLLED(p) = 0;
        if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_VAR_REF) {
            JSVarRef *vr = (JSVarRef *)p;

            gcw_give_up(rt, vr->value);
            remove_gc_object(&vr->header);
            js_free_rt(rt, vr);
            continue;
        }
        assert(JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT && !p->has_weak_ref);
        sh = p->shape;
        pr = get_shape_prop(sh);
        for (k = 0, m = sh->prop_count; k < m; k++, pr++) {
            if (likely(!(pr->flags & JS_PROP_TMASK)))
                gcw_give_up(rt, p->prop[k].u.value);
            else if ((pr->flags & JS_PROP_TMASK) != JS_PROP_VARREF || !gcw_reaped(rt, p->prop[k].u.var_ref))
                free_property(rt, &p->prop[k], pr->flags);
        }
        if (p->prop_inline_cap == 0)
            js_free_rt(rt, p->prop);
        js_free_shape(rt, sh);
        if (p->class_id == JS_CLASS_ARRAY) {
            if (JS_ARR_GENERIC(p))
                for (k = 0, m = js_array_held(p); k < m; k++)
                    gcw_give_up(rt, JS_ARR_VALS(p)[k]);
            if (!p->values_inline)
                js_free_rt(rt, JS_ARR_VALS(p));
        } else if (p->class_id == JS_CLASS_BYTECODE_FUNCTION) {
            JSFunctionBytecode *b = p->u.func.function_bytecode;

            if (p->u.func.home_object != NULL)
                gcw_give_up(rt, JS_MKPTR(JS_TAG_OBJECT, p->u.func.home_object));
            if (b != NULL) {
#if QJS_JIT
                if (b->jit_self == p)
                    b->jit_self = NULL;
#endif
                if (p->u.func.var_refs != NULL) {
                    for (k = 0, m = b->closure_var_count; k < m; k++)
                        if (p->u.func.var_refs[k] != NULL && !gcw_reaped(rt, p->u.func.var_refs[k]))
                            free_var_ref(rt, p->u.func.var_refs[k]);
                    if (!p->values_inline)
                        js_free_rt(rt, p->u.func.var_refs);
                }
                JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, b));
            }
        }
        remove_gc_object(&p->header);
        if (likely(!p->gc_young) || gcl_shell(rt, p))
            js_free_block_flat(rt, p);
    }
    return true;
}

/* The dead that are not plain go to the list of the garbage and the others get their counts back; then the garbage is freed. No register is pinned and the nursery is not empty: what
   loses its last reference and is no garbage waits for the next reconcile (js_free_value_rt_slow, free_var_ref, js_shape_wait). */
static void gcw_carry(JSRuntime *rt, JSGCReader *w)
{
    JSGCReader *c = w->cr;
    uint64_t t = js_cycles();
    size_t had = rt->malloc_state.malloc_size;

    if (rt->gcp.phase == GCP_IDLE) {
        for (; c->arm_at < c->mem_n; c->arm_at++) {
            uint32_t i = c->arm_at;
            JSGCObjectHeader *p = (JSGCObjectHeader *)(c->mem[i] & ~(uintptr_t)7);

            if ((i & 31) == 31 && gcp_over(rt)) {
                w->work[2] += js_cycles() - t;
                return;
            }
            if (i + 12 < c->mem_n && !c->off[i + 12] && c->dead[i + 12] != GCW_PLAIN)
                __builtin_prefetch((void *)((c->mem[i + 12] & ~(uintptr_t)7) - 8), 1);
            if (c->off[i])
                continue;                       /* it was used, and may be freed by now */
            if (c->dead[i] == GCW_PLAIN) {
                w->found++;
                continue;
            }
            if (!c->dead[i]) {
                c->off[i] = 1;
                gcw_count_back(rt, c, i);
                w->refused_n++;
                continue;
            }
            assert(JS_REF_COUNT(p) == 0);
            JS_REF_COUNT(p) = c->rc[i];
            JS_GC_ENROLLED(p) = 0;
            JS_GC_MARK(p) = 1;
            if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT)
                ((JSObject *)p)->gc_cut = 0;
            list_del(&p->link);
            list_add_tail(&p->link, &rt->gcp.garbage);
            w->found++;
        }
        rt->gcp.phase = GCP_FREE;
        c->plain_at = 0;
    }
    rt->gcp.more = true;                        /* js_free_shape0 asks */
    rt->gcw_carry = rt->gcp.at_poll = true;
    gcp_free(rt);
    rt->gcw_carry = rt->gcp.at_poll = false;
    if (had > rt->malloc_state.malloc_size)
        c->freed += had - rt->malloc_state.malloc_size;
    w->work[2] += js_cycles() - t;
    if (rt->gcp.phase == GCP_IDLE) {
        w->carrying = rt->gcw_set = false;
        js_arena_trim(rt);
        /* now it is known what the dead had */
        w->base = w->base + w->dead_size > c->freed ? w->base + w->dead_size - c->freed : 0;
        w->size0 = w->size0 + w->dead_size > c->freed ? w->size0 + w->dead_size - c->freed : 0;
        rt->gc_full_after = js_old_size(rt);
        js_gc_limit_alive(rt, w->base);
        gcp_keeps_up(rt, w->before, js_old_size(rt), w->base);
        __atomic_store_n(&w->old_tables, 1, __ATOMIC_RELEASE);
        if (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE) == GCW_IDLE)
            gcw_say(w, GCW_DROP);
    }
}

/* The members have their counts again and the walk ends; or, when the dead are known already, they are all freed now. For whoever reads counts or collects by
   itself: a full collection, the end of the runtime, a snapshot of the heap. */
void js_gc_let_go(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    uint32_t i;
    int s;

    if (w == NULL)
        return;
    s = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);
    if (w->carrying) {
        uint64_t end = rt->gcp.deadline;

        if (rt->gcp.at_poll)
            return;                             /* it is asked for by what is being freed */
        bool last = rt->gc_last;
        uint32_t in_one = rt->gcp.in_one;

        rt->gcp.deadline = UINT64_MAX;
        while (w->carrying)
            gcw_carry(rt, w);
        rt->gcp.deadline = end;
        rt->gcp.in_one = in_one;
        rt->gc_last = last;                     /* this round did not end by itself: it says nothing about whether the reader keeps up */
        rt->gcp.behind = 0;
        return;
    }
    if (!w->armed)
        return;
    for (i = 0; i < w->arm_at; i++)
        if (!w->off[i]) {
            w->off[i] = 1;
            gcw_count_back(rt, w, i);
        }
    w->armed = rt->gcw_set = false;
    w->let_go++;
    __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
    if (s != GCW_NOTE && s != GCW_READ && s != GCW_PROVE)
        gcw_end(rt, w);
}

/* A walk that began while the search could run beside the program is given up when it cannot any more (gcp_able). */
static inline void gcw_look_able(JSRuntime *rt, JSGCReader *w)
{
    if (unlikely(!gcp_able(rt)) && !w->carrying)
        __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
}

/* What the JS thread has to do for the reader at a poll. */
static void gcw_step(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int s = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);
    uint64_t t = js_cycles();

    gcw_look_able(rt, w);
    /* by turns: a walk that waits for this thread gets on while the dead are freed. No counts are taken out before that has ended. */
    if (w->carrying && (s != GCW_COPY || (w->turn = !w->turn))) {
        /* While what is dead waits, the heap does not grow: a piece gives back twice what came since the last one, but ends after four times its time. */
        size_t size = js_old_size(rt), grown = size > w->carry_size ? size - w->carry_size : 0;
        uint32_t k;

        gcw_carry(rt, w);
        for (k = 0; k < 3 && gcw_frees(rt) && size < js_old_size(rt) + 2 * grown; k++) {
            gcp_begin(rt, rt->gcp.slice);
            gcw_carry(rt, w);
        }
        w->carry_size = js_old_size(rt);
        return;
    }
    if (s == GCW_COPY) {
        gcw_copy_some(rt);
        return;
    }
    if (s != GCW_READY && s != GCW_ARM && s != GCW_NOTED && s != GCW_ASK && s != GCW_PROVEN)
        return;
    if (s == GCW_READY || w->failed || __atomic_load_n(&w->cancel, __ATOMIC_RELAXED)) {
        if (w->armed)
            js_gc_let_go(rt);
        else
            gcw_end(rt, w);
        return;
    }
    switch (s) {
    case GCW_ARM:
        if (!w->armed) {
            w->suggested += w->mem_n;
            if (t - w->t0 > w->walk_most)
                w->walk_most = t - w->t0;
        }
        gcw_arm(rt, w);
        w->work[1] += js_cycles() - t;
        break;
    case GCW_NOTED:
        gcw_copy_members(rt, w);
        w->work[0] += js_cycles() - t;
        break;
    case GCW_ASK:
        w->hit_t2 = w->hit_n;
        gcw_say(w, GCW_PROVE);
        break;
    default:
        gcw_commit(rt, w);
        w->work[1] += js_cycles() - t;
        break;
    }
}

static void gcw_root_range(void *opaque, JSValue *regs, uint32_t n)
{
    JSGCReader *w = opaque;
    uint32_t i;

    for (i = 0; i < n; i++)
        if (JS_VALUE_HAS_REF_COUNT(regs[i]) && JS_VALUE_GET_TAG(regs[i]) == JS_TAG_OBJECT)
            gcw_push(w, &w->root, &w->root_n, &w->root_cap, JS_VALUE_GET_PTR(regs[i]));
}

/* With the registers pinned and the nursery empty. */
static no_inline void gcw_begin(JSRuntime *rt, JSGCReader *w)
{
    JSArenaState *s = &rt->arena_state;
    js_thread_t t;
    uint32_t i;

    if (s->reg_lost)
        return;
    if (!w->started) {                          /* a program that stays small never has the thread */
        w->refs = 2;
        if (js_thread_create(&t, gcw_thread, w, JS_THREAD_CREATE_DETACHED) != 0) {
            w->refs = 1;
            w->late = true;                     /* then this thread looks for it alone */
            return;
        }
        w->started = true;
    }
    if ((s->reg_n > w->reg_cap && !gcw_grow(w, &w->reg, &w->reg_cap, s->reg_n, sizeof(*w->reg))) ||
        (s->huge_n > w->huge_cap && !gcw_grow(w, &w->huge, &w->huge_cap, s->huge_n, sizeof(*w->huge))) ||
        (s->large_n > w->large_cap && !gcw_grow(w, &w->large, &w->large_cap, s->large_n, sizeof(*w->large))))
        return;
    for (i = 0; i < s->reg_n; i++)
        s->reg[i] &= ~JS_SINCE;
    for (i = 0; i < s->huge_n; i++)
        s->huge[i].p &= ~JS_SINCE;
    if (s->reg_n != 0)
        memcpy(w->reg, s->reg, s->reg_n * sizeof(*w->reg));
    w->reg_n = s->reg_n;
    if (s->huge_n != 0)
        memcpy(w->huge, s->huge, s->huge_n * sizeof(*w->huge));
    w->huge_n = s->huge_n;
    w->large_n = 0;
    for (i = 0; i < s->large_cap; i++)
        if (s->large[i] != 0)
            w->large[w->large_n++] = s->large[i];
    if (w->special_n != (uint32_t)rt->class_count) {
        uint8_t *x = __builtin_realloc(w->special, rt->class_count);

        if (x == NULL)
            return;
        w->special = x;
        w->special_n = rt->class_count;
    }
    for (i = 0; i < w->special_n; i++)
        w->special[i] = rt->class_array[i].gc_mark != NULL && i != JS_CLASS_ARRAY && i != JS_CLASS_BYTECODE_FUNCTION && i != JS_CLASS_C_FUNCTION &&
            i != JS_CLASS_MAP && i != JS_CLASS_SET;
    w->root_n = 0;
    w->failed = false;
    regvm_for_each_root_range(rt, gcw_root_range, w);
    if (ss_n != 0)
        gcw_root_range(w, ss_vec, ss_n);
    if (w->failed)
        return;
    w->nursery = rt->nursery;
    w->chunks = rt->nursery != NULL ? JS_RELAXED_LOAD(y_region_next) : 0;
    w->held_n = w->spec_at = w->freed = 0;
    w->arm_at = w->hit_n = w->hit_t2 = 0;
    w->asks = 0;
    w->armed = w->committed = w->has_shapes = w->has_observed = false;
    gcp_began(rt);
    w->t0 = w->beat_t = w->beat_look = js_cycles();
    w->beat_seen = __atomic_load_n(&w->beat, __ATOMIC_RELAXED);
    w->size0 = gcw_size(rt);
    w->began = js_old_size(rt);
    w->walks++;
    s->walking = true;
    __atomic_store_n(&w->cancel, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&w->state, GCW_WALK, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}

/* The suggestions are done with: the reader gives the memory back. */
static void gcw_end(JSRuntime *rt, JSGCReader *w)
{
    rt->arena_state.walking = false;
    if (!w->kept_gone) {
        w->kept_row -= w->kept_row != 0 && w->kept_now < w->size0 / 32 << w->kept_row;   /* less than half of what one step less allows */
    } else if (w->kept_row < 3 && w->size0 / 8 << w->kept_row <= GCW_COSTLY) {
        w->kept_row++;
    } else if (!w->own) {
        w->late = w->own = true;
        w->own_at = rt->gcl.st_full;
        w->turns = w->kept_turns = w->kept_turns == 0 ? 2 : w->kept_turns < 8 ? w->kept_turns * 2 : 8;
    }
    w->kept_gone = false;
    w->kept_now = w->given_row = 0;
    w->looked += w->walk_all;
    w->told = w->tell;
    size_t now = gcw_size(rt), live = w->size0 > w->freed ? w->size0 - w->freed : 0;

    gcp_ended(rt);
    if (__atomic_load_n(&w->cancel, __ATOMIC_RELAXED)) {
        /* It was given up and says nothing about what is alive. All that is dead still waits: what comes next is due as soon as this walk was. */
        gcw_say(w, GCW_DROP);
        return;
    }
    w->kept_turns = 0;
    rt->gc_full_after = now;
    /* What is in use now has all that was thrown away since the walk began. Of what is new since then as large a part counts as turned out to live of the rest:
       all of it in a program that only grows. */
    w->base = now > live && w->size0 != 0 ? live + (size_t)((double)(now - live) * (double)live / (double)w->size0) : now;
    /* A walk that forgot a root on which much hung has taken garbage for alive: the next one finds it. */
    if (!w->failed && !w->again) {
        w->alive = w->base;
        gcp_found(rt, w->freed, w->size0);
    }
    js_gc_limit_alive(rt, w->base);
    gcw_say(w, GCW_DROP);
}

/* Whether the JS thread has something to do for it at a poll. */
static bool gcw_polls(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (rt->gcp.ending)                         /* a full collection is about to begin: no counts are taken out now */
        return false;
    if (w != NULL && w->carrying)
        return true;
    switch (w != NULL ? __atomic_load_n(&w->state, __ATOMIC_ACQUIRE) : GCW_IDLE) {
    case GCW_COPY:
        return !__atomic_load_n(&w->cancel, __ATOMIC_RELAXED);
    case GCW_READY: case GCW_ARM: case GCW_NOTED: case GCW_ASK: case GCW_PROVEN:
        return true;
    default:
        return false;
    }
}
/* The same, or the members are armed and wait for a reconcile. One comes by itself when the nursery is full. It is not waited for longer than 10 ms, or than the
   heap has grown by a sixteenth: each one empties the nursery, and what is in it and dies a little later is garbage that only a walk finds. */
static bool gcw_open(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    return gcw_polls(rt) || (w != NULL && __atomic_load_n(&w->state, __ATOMIC_RELAXED) == GCW_ARMED &&
                             (js_cycles() - w->arm_t > 30000000 || js_old_size(rt) > w->arm_size + (w->arm_size >> 4)));
}

/* Whether a walk is under way or its garbage is being freed, and when the next look at it is worth it (gcp_when). */
static bool gcw_works(JSRuntime *rt)
{
    return rt->gcw != NULL && (rt->gcw->carrying || __atomic_load_n(&rt->gcw->state, __ATOMIC_RELAXED) != GCW_IDLE);
}
static uint64_t gcw_when(JSRuntime *rt, uint64_t t)
{
    if (!gcw_works(rt))
        return INT64_MAX;
    if (rt->gcw->carrying)
        return t;
    return __atomic_load_n(&rt->gcw->state, __ATOMIC_RELAXED) == GCW_ARMED ? rt->gcw->arm_t + 30000000 : t + 15000000;
}

/* What is in use when nothing has been made since the last search. */
static size_t gcw_base(JSRuntime *rt) { return rt->gcw != NULL && !rt->gcw->late ? rt->gcw->base : rt->gc_full_after; }

/* How much the heap grows before the next walk. A walk costs the other thread a look at every object, and this one about a hundredth of its work: with 10 percent
   a program at full speed that has 55 MB in use at the end of each walk needs 100 MB at the most, with 25 percent 111. */
#define GCW_GROW (gcp_small ? 1 : 10)   /* in percent */
#define GCW_FLOOR ((size_t)(gcp_small ? 0 : 1) << 20)
/* The size of the heap at which the next walk begins. */
static inline size_t gcw_next(const JSGCReader *w)
{
    return w->again ? 0 : w->base + w->base / 100 * GCW_GROW + GCW_FLOOR;
}

/* The heap has doubled and the reader is not done. If it has done nothing for a tenth of a second it gets no time of a processor: it is told to stop, which
   nobody waits for, and this thread looks for garbage by itself, a piece at a time. That is slower than a reader that works, so one that does is given up only
   when the heap is large (gcw_outgrown): what the program makes until the walk ends would be more than the pieces alone ever leave. When nobody looked for a while, the whole process may have stood still: the time counts from now on. */
static bool gcw_late(JSRuntime *rt) { return rt->gcw->late; }
static size_t gcw_alive(JSRuntime *rt) { return rt->gcw != NULL && rt->gcw->alive != 0 ? rt->gcw->alive : rt->gc_full_after; }
/* The search on this thread that a walk was given up for has not begun: it is due at once, whatever the size is by now. */
static bool gcw_own_due(JSRuntime *rt) { return rt->gcw->own && rt->gcl.st_full == rt->gcw->own_at; }
static bool gcw_outgrown(JSRuntime *rt, const JSGCReader *w)
{
    size_t size = gcw_size(rt);

    return size > w->size0 * 2 && size - w->size0 > GCW_COSTLY;
}
static bool gcw_overdue(JSRuntime *rt, JSGCReader *w)
{
    size_t size = gcw_size(rt);
    uint32_t beat;
    uint64_t t;

    if (w->late || w->carrying)
        return false;
    if (gcp_past_bound(rt) || gcw_outgrown(rt, w))
        return true;                            /* it began long before that */
    if (size <= w->size0 * 2 + 2 * GCW_FLOOR)
        return false;
    beat = __atomic_load_n(&w->beat, __ATOMIC_RELAXED);
    t = js_cycles();
    if (beat != w->beat_seen || t - w->beat_look > 150000000) {
        w->beat_seen = beat;
        w->beat_t = t;
    }
    w->beat_look = t;
    return t - w->beat_t > 300000000;
}

/* At a poll or when the program is idle: whether this thread has something to do now, for the reader has ended a part or the heap has grown enough for a walk. The
   reader does not tell; this looks at one word of its state. */
static inline bool gcw_wants(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int s;

    if (likely(w == NULL))
        return false;
    s = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);
    if (unlikely(w->ending) && s == GCW_IDLE)
        return true;
    if (s != GCW_IDLE)
        return gcw_open(rt) || (s != GCW_DROP && gcw_overdue(rt, w));
    return !w->late && (gcw_size(rt) > gcw_next(w) || (!w->carrying && gcp_rest_due(rt, w->base))) && (rt->gcp.phase == GCP_IDLE || w->carrying) &&
        gcw_free_enough(w) && gcp_able(rt) && !rt->arena_state.reg_lost;
}

/* A part of what the reader asked for. Every reference that an object holds is counted, so this can be done at any point where nothing else is under way. */
static void gcw_copy_some(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    uint64_t t = js_cycles();

    if (w->spec_at == 0) {
        w->t_seen = js_cycles();
        w->took[0] += w->t_done - w->t0;
        w->took[1] += w->t_seen - w->t_done;
    }
    for (; w->spec_at < w->spec_n; w->spec_at++) {
        if ((w->spec_at & 15) == 15 && gcp_over(rt)) {
            w->work[0] += js_cycles() - t;
            return;
        }
        if (w->spec_at + 8 < w->spec_n)
            __builtin_prefetch((uint8_t *)w->spec[w->spec_at + 8].p - 8);
        if (gcw_is_object(rt, w->spec[w->spec_at].p))
            gcw_copy_object(rt, w, &w->spec[w->spec_at]);
    }
    w->copied += w->spec_n;
    w->work[0] += js_cycles() - t;
    w->spec_at = 0;                             /* it may ask a second time */
    w->took[2] += js_cycles() - w->t_seen;
    w->t_seen = js_cycles();
    {
        int was = GCW_COPY;                     /* a reader that had to end its walk meanwhile has moved on */

        __atomic_compare_exchange_n(&w->state, &was, GCW_REST, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }
    sem_post(&w->wake);
}

static bool gcw_frees(JSRuntime *rt) { return rt->gcw != NULL && rt->gcw->carrying; }
/* The whole heap was collected in one stop: so much is alive. */
static void gcw_collected(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (w != NULL) {
        w->base = w->size0 = js_old_size(rt);
        w->freed = 0;
        if (rt->arena_state.walking) {          /* what was freed goes back when the walk has ended: that is to be soon */
            __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
            sem_post(&w->wake);
        }
    }
}
/* Whether the reader waits and there is work for it: then this thread does its part sooner. What is dead and waits counts here: it is to go soon. */
static bool gcw_hurry(JSRuntime *rt) { return gcw_open(rt) && js_old_size(rt) > rt->gcw->size0 + (rt->gcw->size0 >> 2); }

/* In a reconcile, the registers pinned and nothing parked. */
static void gcw_in_reconcile(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;
    int state;
    size_t size = gcw_size(rt);

    gcw_look_able(rt, w);
    state = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);       /* once: it changes at any time */
    switch (state) {
    case GCW_IDLE:
        if (!w->carrying && __atomic_load_n(&w->old_tables, __ATOMIC_RELAXED)) {        /* it was giving back others when these were done with */
            gcw_say(w, GCW_DROP);
            break;
        }
        /* A reader that was given up and has answered has a processor again: the search on this thread is left. Not when that happens again and again, or
           nothing would ever be found. */
        if (w->late && w->started && w->given_row == 1 && !w->carrying && !w->own)
            gcp_give_up(rt);
        if ((rt->gcp.phase != GCP_IDLE && !w->carrying) || !gcw_free_enough(w))
            break;
        if (w->ending)
            break;
        if (w->own && w->late && rt->gcl.st_full - w->own_at < w->turns) {
            if (w->turns > 1 && !w->carrying)
                rt->gcl.fixed = false;          /* near suspects as well, as without a reader; but not beside members without counts */
            break;                              /* gcp_due begins it, the first in this reconcile or the next unless no walk could begin either */
        }
        if (w->own)
            w->base = w->alive = rt->gc_full_after;
        w->own = false;
        if (!rt->gcl.fixed) {
            if (gcp_busy(rt))
                break;                          /* a search near suspects has members: it ends first */
            gcl_sleep(rt);
            rt->gcl.fixed = true;
        }
        w->late = !w->started && w->late;       /* the search on this thread has ended */
        if (size < w->base)
            w->base = size;
        if (gcp_able(rt) && !rt->gcp.ending && !w->late && (size > gcw_next(w) || (!w->carrying && gcp_rest_due(rt, w->base)) || gcp_check_on > 0))
            gcw_begin(rt, w);
        break;
    case GCW_ARMED:                             /* T0 */
        if (w->failed || __atomic_load_n(&w->cancel, __ATOMIC_RELAXED))
            js_gc_let_go(rt);
        else {
            gcw_caches_forget(rt, w);
            gcw_say(w, GCW_NOTE);
        }
        break;
    case GCW_READY: case GCW_ARM: case GCW_NOTED: case GCW_ASK: case GCW_PROVEN:
    case GCW_DROP:
        break;
    default:
#ifdef QJS_GC_READ_RACE
        usleep(300);
#endif
        if (gcw_overdue(rt, w)) {
            js_gc_let_go(rt);
            w->own = gcp_past_bound(rt) || gcw_outgrown(rt, w);        /* that search goes to its end */
            w->own_at = rt->gcl.st_full;
            w->turns = 1;
            w->late = true;
            w->given_up++;
            w->given_row++;
            __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
            sem_post(&w->wake);
        }
        break;
    }
}

static void gcw_stats(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    fprintf(stderr, "gc thread: walks %" PRIu64 " looked %" PRIu64 " garbage %" PRIu64 " suggested %" PRIu64 " given back %" PRIu64 " touched last %u copied %" PRIu64
            " longest walk %.1f ms kept %zu KB (given up for that %" PRIu64 "), reader Mcycles %.0f, learned %zu (+%" PRIu64 " -%" PRIu64 ") given up %" PRIu64 " tables %zu + %zu KB, suspects %" PRIu64 "\n",
            w->walks, w->looked, w->found, w->suggested, w->refused_n, w->hit_n, w->copied, (double)w->walk_most / 3e6, w->kept_most >> 10, w->kept_out, (double)__atomic_load_n(&w->cycles, __ATOMIC_RELAXED) / 1e6, (size_t)w->told.learned, w->told.learned_new, w->told.forgotten, w->given_up, (size_t)w->told.table_most >> 10, __atomic_load_n(&w->tabs_most, __ATOMIC_RELAXED) >> 10, w->told.suspects);
    fprintf(stderr, "gc thread: commits %" PRIu64 " (longest %.3f ms), asked again %" PRIu64 ", let go %" PRIu64 ", checked %" PRIu64 " dead, in one stop %u\n", w->commits, (double)w->commit_most / 3e6,
            w->asked, w->let_go, w->checked, rt->gcp.in_one);
    fprintf(stderr, "gc thread JS Mcycles: copy %.0f check %.0f free %.0f; copied by class", w->work[0] / 1e6, w->work[1] / 1e6, w->work[2] / 1e6);
    for (int i = 0; i < 256; i++)
        if (w->by_class[i] * 50ull > w->copied)
            fprintf(stderr, " %d:%u", i, w->by_class[i]);
    fprintf(stderr, "\n");
}

#ifdef QJS_GC_TRACE
/* A program that ends without freeing its runtime tells its numbers as well. */
static JSRuntime *gcw_last;
static void gcw_at_exit(void)
{
    if (gcw_last != NULL)
        gcw_stats(gcw_last);
}
#endif

/* There is a reader from now on. Large blocks and memory of the backing allocator are listed from here on, as far as they are not objects: garbage that hangs on
   an older one of a quarter of a megabyte to one is only found by a full collection. */
static int gcw_new(JSRuntime *rt)
{
#if QJS_PACKED_ARRAYS
    return -1;                                  /* elements that are packed or unpacked are replaced without telling the reader */
#else
    JSGCReader *w;
    struct list_head *el;
    int i;

    if (!rt->arena_state.regions_on)
        return -1;
    w = __builtin_calloc(1, sizeof(*w));
    if (w == NULL)
        return -1;
    w->cr = __builtin_calloc(1, sizeof(*w->cr));
    if (w->cr == NULL) {
        __builtin_free(w);
        return -1;
    }
    w->stall = js_env("QJS_GC_READ_STALL") ? atoi(js_env("QJS_GC_READ_STALL")) : 0;
    w->read_all = js_env("QJS_GC_READ_ALL") ? (uint8_t)atoi(js_env("QJS_GC_READ_ALL")) : 0;
    w->check = js_env("QJS_GC_READ_CHECK") != NULL;
    w->timed = js_env("QJS_GC_STATS") != NULL;
    w->refs = 1;
    if (sem_init(&w->wake, 0, 0) != 0) {
        __builtin_free(w->cr);
        __builtin_free(w);
        return -1;
    }
#ifdef QJS_GC_TRACE
    if (w->timed) {
        static int told;

        gc_stat_init();
        gcw_last = rt;
        if (__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED) == 0)
            atexit(gcw_at_exit);
    }
#endif
    rt->gcw = w;
    if (!rt->arena_state.listed) {              /* the lists stay when a reader goes, and are kept up to date */
        rt->arena_state.listed = true;
        for (i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++)
            list_for_each(el, &rt->arena_state.arena_list[i]) {
                JSArena *ar = list_entry(el, JSArena, link);

                if (!ar->in_region)
                    js_huge_add(&rt->arena_state, (uint8_t *)ar + 1, JS_ARENA_SIZE);
            }
        list_for_each(el, &rt->gc_obj_list)
            js_large_note(rt, list_entry(el, JSGCObjectHeader, link));
    }
    if (rt->gcl.notes)
        gcl_sleep(rt);                          /* whatever is due by the size of the heap is up to the reader */
    rt->gcl.fixed = true;
    return 0;
#endif
}

/* Makes it so that there is a reader if one is wanted (JS_SetGCThread) and memory work is done in pieces. One that is there and is not wanted any more is asked to
   end its walk, and nobody waits for that: the next pieces put its members back or free what is dead already, and when it has nothing left it goes (gcw_leave).
   When it is wanted again before that, it stays. */
static int gcw_follow(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (rt->gcw_wanted && rt->gcp.on && !rt->gcp.leaving) {
        if (w == NULL)
            return gcw_new(rt);
        w->ending = false;
        return 0;
    }
    if (w != NULL && !w->ending) {
        w->ending = true;
        __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
        if (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE) == GCW_COPY)
            sem_post(&w->wake);                 /* it waits for copies that nobody makes now */
    }
    return 0;
}

/* A reader that is to end and has nothing left goes: whether it did. */
static bool gcw_leave(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (likely(w == NULL || !w->ending) || w->carrying || __atomic_load_n(&w->state, __ATOMIC_ACQUIRE) != GCW_IDLE)
        return false;
    gcw_stop(rt);
    rt->gcw = NULL;
    rt->gc_full_after = w->base;
    gcw_unref(w);
    rt->gcl.fixed = false;
    rt->gcl.slept = rt->malloc_state.malloc_size;
    return true;
}

/* The runtime goes. It does not wait: whoever is last takes the shared part away. */
static void gcw_stop(JSRuntime *rt)
{
    JSGCReader *w = rt->gcw;

    if (w == NULL)
        return;
    __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE);
#ifdef QJS_GC_TRACE
    if (gcw_last == rt)
        gcw_last = NULL;
#endif
    __atomic_store_n(&w->quit, 1, __ATOMIC_RELEASE);
    sem_post(&w->wake);
}
