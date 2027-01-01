/*
 * Loops over numbers that lie side by side: search, reversal and sorting. Included by quickjs.c.
 *
 * Nothing here knows about values or can fail. Whoever calls gives room for as many numbers again where a sort needs it, and accounts for the time.
 */

#ifdef JS_SIMD
typedef int32_t js_i32x4 __attribute__((vector_size(16)));
typedef double js_f64x2 __attribute__((vector_size(16)));
typedef int64_t js_i64x2 __attribute__((vector_size(16)));
#if defined(__clang__) || __GNUC__ >= 12
#define JS_SHUFFLE4(a, b, ...) __builtin_shufflevector(a, b, __VA_ARGS__)
#define JS_SHUFFLE2(a, b, ...) __builtin_shufflevector(a, b, __VA_ARGS__)
#else
#define JS_SHUFFLE4(a, b, ...) __builtin_shuffle(a, b, (js_i32x4){ __VA_ARGS__ })
#define JS_SHUFFLE2(a, b, ...) __builtin_shuffle(a, b, (js_i64x2){ __VA_ARGS__ })
#endif
static inline js_i32x4 js_i32x4_load(const int32_t *p) { js_i32x4 v; memcpy(&v, p, sizeof(v)); return v; }
static inline void js_i32x4_store(int32_t *p, js_i32x4 v) { memcpy(p, &v, sizeof(v)); }
static inline js_f64x2 js_f64x2_load(const double *p) { js_f64x2 v; memcpy(&v, p, sizeof(v)); return v; }
static inline void js_f64x2_store(double *p, js_f64x2 v) { memcpy(p, &v, sizeof(v)); }
/* The index of the last byte set in the result of a compare, which has one. */
static inline int js_u8x16_last(js_u8x16 m)
{
    js_u64x2 w = (js_u64x2)m;

    return w[1] != 0 ? 15 - (__builtin_clzll(w[1]) >> 3) : 7 - (__builtin_clzll(w[0]) >> 3);
}
static inline bool js_u8x16_any(js_u8x16 m) { js_u64x2 w = (js_u64x2)m; return (w[0] | w[1]) != 0; }
#endif

/* ---- search ---- */

/* The first place from `i` on that has `x`, or -1. */
static int64_t js_i32_find(const int32_t *a, int64_t i, int64_t n, int32_t x)
{
#ifdef JS_SIMD
    const js_i32x4 v = (js_i32x4){ 0 } + x;

    for (; n - i >= 16; i += 16) {
        js_i32x4 e = js_i32x4_load(a + i) == v, f = js_i32x4_load(a + i + 4) == v;
        js_i32x4 g = js_i32x4_load(a + i + 8) == v, h = js_i32x4_load(a + i + 12) == v;

        if (unlikely(js_u8x16_any((js_u8x16)(e | f | g | h))))
            break;
    }
    for (; n - i >= 4; i += 4) {
        int k = js_u8x16_first((js_u8x16)(js_i32x4_load(a + i) == v));

        if (k < 16)
            return i + (k >> 2);
    }
#endif
    for (; i < n; i++)
        if (a[i] == x)
            return i;
    return -1;
}

/* The last place before `n` that has `x`, or -1. */
static int64_t js_i32_find_last(const int32_t *a, int64_t n, int32_t x)
{
#ifdef JS_SIMD
    const js_i32x4 v = (js_i32x4){ 0 } + x;

    for (; n >= 4; n -= 4) {
        js_u8x16 m = (js_u8x16)(js_i32x4_load(a + n - 4) == v);

        if (js_u8x16_any(m))
            return n - 4 + (js_u8x16_last(m) >> 2);
    }
#endif
    while (n-- > 0)
        if (a[n] == x)
            return n;
    return -1;
}

/* The same for doubles; NaN is looked for as itself. */
static int64_t js_f64_find(const double *a, int64_t i, int64_t n, double x)
{
    const bool nan = x != x;
#ifdef JS_SIMD
    const js_f64x2 v = (js_f64x2){ x, x };

    for (; n - i >= 8; i += 8) {
        js_f64x2 e = js_f64x2_load(a + i), f = js_f64x2_load(a + i + 2), g = js_f64x2_load(a + i + 4), h = js_f64x2_load(a + i + 6);
        js_i64x2 m = nan ? (e != e) | (f != f) | (g != g) | (h != h) : (e == v) | (f == v) | (g == v) | (h == v);

        if (unlikely(js_u8x16_any((js_u8x16)m)))
            break;
    }
#endif
    for (; i < n; i++)
        if (nan ? a[i] != a[i] : a[i] == x)
            return i;
    return -1;
}

static int64_t js_f64_find_last(const double *a, int64_t n, double x)
{
    const bool nan = x != x;
#ifdef JS_SIMD
    const js_f64x2 v = (js_f64x2){ x, x };

    for (; n >= 4; n -= 4) {
        js_f64x2 e = js_f64x2_load(a + n - 4), f = js_f64x2_load(a + n - 2);

        if (js_u8x16_any((js_u8x16)(nan ? (e != e) | (f != f) : (e == v) | (f == v))))
            break;
    }
#endif
    while (n-- > 0)
        if (nan ? a[n] != a[n] : a[n] == x)
            return n;
    return -1;
}

/* ---- reversal ---- */

static void js_i32_reverse(int32_t *a, size_t n)
{
    size_t l = 0, h = n;

#ifdef JS_SIMD
    for (; h - l >= 8; l += 4, h -= 4) {
        js_i32x4 x = js_i32x4_load(a + l), y = js_i32x4_load(a + h - 4);

        js_i32x4_store(a + l, JS_SHUFFLE4(y, y, 3, 2, 1, 0));
        js_i32x4_store(a + h - 4, JS_SHUFFLE4(x, x, 3, 2, 1, 0));
    }
#endif
    for (; h - l >= 2 && h > l; l++) {
        int32_t t = a[l];
        a[l] = a[--h];
        a[h] = t;
    }
}

static void js_f64_reverse(double *a, size_t n)
{
    size_t l = 0, h = n;

#ifdef JS_SIMD
    for (; h - l >= 4; l += 2, h -= 2) {
        js_f64x2 x = js_f64x2_load(a + l), y = js_f64x2_load(a + h - 2);

        js_f64x2_store(a + l, JS_SHUFFLE2(y, y, 1, 0));
        js_f64x2_store(a + h - 2, JS_SHUFFLE2(x, x, 1, 0));
    }
#endif
    for (; h - l >= 2 && h > l; l++) {
        double t = a[l];
        a[l] = a[--h];
        a[h] = t;
    }
}

/* ---- sorting ---- */

#define JS_SORT_RUN 8               /* runs made by insertion, which are merged then */
#define JS_SORT_RADIX 512           /* from this many on they are dealt out by their digits */
#define JS_SORT_WIDE 16384          /* and from this many on by digits of 11 bits: fewer turns, but tables that a short array does not pay for */

/* Deals `n` keys of `bytes` bytes out by digits of `bits` bits, lowest first, between `a` and `t`. A digit that all keys share takes no turn.
   Returns the one of the two that has the result. */
#define JS_DEF_RADIX(name, T, KEY) \
static __attribute__((noinline)) T *name(T *a, T *t, size_t n, int bits) \
{ \
    enum { MOST = 8 * 256 > 6 * 2048 ? 8 * 256 : 6 * 2048 }; \
    uint32_t count[MOST]; \
    const int size = 1 << bits, turns = ((int)sizeof(T) * 8 + bits - 1) / bits; \
    size_t i; \
    int k, d; \
 \
    memset(count, 0, sizeof(count[0]) * (size_t)(size * turns)); \
    for (i = 0; i < n; i++) { \
        uint64_t x = KEY(a[i]); \
        for (k = 0; k < turns; k++, x >>= bits) \
            count[k * size + (int)(x & (uint64_t)(size - 1))]++; \
    } \
    for (k = 0; k < turns; k++) { \
        uint32_t *c = count + k * size, at = 0; \
        T *s; \
 \
        if (c[(KEY(a[0]) >> (k * bits)) & (uint64_t)(size - 1)] == n) \
            continue; \
        for (d = 0; d < size; d++) { \
            uint32_t m = c[d]; \
            c[d] = at; \
            at += m; \
        } \
        for (i = 0; i < n; i++) \
            t[c[(KEY(a[i]) >> (k * bits)) & (uint64_t)(size - 1)]++] = a[i]; \
        s = a; \
        a = t; \
        t = s; \
    } \
    return a; \
}
#define JS_KEY_I32(x) ((uint64_t)((uint32_t)(x) ^ 0x80000000u))
#define JS_KEY_U64(x) (x)
JS_DEF_RADIX(js_i32_deal, int32_t, JS_KEY_I32)
JS_DEF_RADIX(js_u64_deal, uint64_t, JS_KEY_U64)

/* Runs of JS_SORT_RUN by insertion, then merged by a loop that does not branch on what it compares. Returns the one of the two that has the result. */
#define JS_DEF_MERGE(name, T) \
static T *name(T *a, T *t, size_t n) \
{ \
    size_t i, j, l, w; \
 \
    for (l = 0; l < n; l += JS_SORT_RUN) \
        for (i = l + 1; i < n && i < l + JS_SORT_RUN; i++) { \
            T x = a[i]; \
            for (j = i; j > l && a[j - 1] > x; j--) \
                a[j] = a[j - 1]; \
            a[j] = x; \
        } \
    for (w = JS_SORT_RUN; w < n; w *= 2) { \
        T *s; \
 \
        for (l = 0; l < n; l += 2 * w) { \
            size_t m = l + w < n ? l + w : n, e = m + w < n ? m + w : n, p = l, q = m, o = l; \
 \
            while (p < m && q < e) { \
                T x = a[p], y = a[q]; \
                bool first = x <= y; \
 \
                t[o++] = first ? x : y; \
                p += first; \
                q += !first; \
            } \
            memcpy(t + o, a + p, (m - p) * sizeof(T)); \
            memcpy(t + o + (m - p), a + q, (e - q) * sizeof(T)); \
        } \
        s = a; \
        a = t; \
        t = s; \
    } \
    return a; \
}
JS_DEF_MERGE(js_u64_merge, uint64_t)

#ifdef JS_SIMD
#define JS_MIN_MAX(a, b) do { js_i32x4 m_ = a < b, lo_ = (a & m_) | (b & ~m_); b = (b & m_) | (a & ~m_); a = lo_; } while (0)

/* Two runs of four, each in order, become one of eight. */
#define JS_MERGE44(a, b) do { \
    js_i32x4 l_, h_; \
    b = JS_SHUFFLE4(b, b, 3, 2, 1, 0); \
    JS_MIN_MAX(a, b); \
    l_ = JS_SHUFFLE4(a, b, 0, 1, 4, 5); h_ = JS_SHUFFLE4(a, b, 2, 3, 6, 7); \
    JS_MIN_MAX(l_, h_); \
    a = JS_SHUFFLE4(l_, h_, 0, 4, 2, 6); b = JS_SHUFFLE4(l_, h_, 1, 5, 3, 7); \
    JS_MIN_MAX(a, b); \
    l_ = JS_SHUFFLE4(a, b, 0, 4, 1, 5); h_ = JS_SHUFFLE4(a, b, 2, 6, 3, 7); \
    a = l_; b = h_; \
} while (0)

/* n ints, at most JS_SORT_RADIX, four at a time. What is missing to full vectors is filled up with the largest int, which ends up behind the others. */
static void js_i32_sort_small(int32_t *v, size_t n)
{
    int32_t x[JS_SORT_RADIX + 16], y[JS_SORT_RADIX + 16], *a = x, *t = y, *s;
    size_t i, l, w, full = (n + 15) & ~(size_t)15;

    memcpy(a, v, n * sizeof(*a));
    for (i = n; i < full; i++)
        a[i] = INT32_MAX;
    for (l = 0; l < full; l += 16) {
        js_i32x4 p = js_i32x4_load(a + l), q = js_i32x4_load(a + l + 4), r = js_i32x4_load(a + l + 8), u = js_i32x4_load(a + l + 12), e, f, g, h;

        /* each of the four columns is sorted, and then they are turned into rows */
        JS_MIN_MAX(p, q); JS_MIN_MAX(r, u); JS_MIN_MAX(p, r); JS_MIN_MAX(q, u); JS_MIN_MAX(q, r);
        e = JS_SHUFFLE4(p, q, 0, 4, 1, 5); f = JS_SHUFFLE4(p, q, 2, 6, 3, 7);
        g = JS_SHUFFLE4(r, u, 0, 4, 1, 5); h = JS_SHUFFLE4(r, u, 2, 6, 3, 7);
        p = JS_SHUFFLE4(e, g, 0, 1, 4, 5); q = JS_SHUFFLE4(e, g, 2, 3, 6, 7);
        r = JS_SHUFFLE4(f, h, 0, 1, 4, 5); u = JS_SHUFFLE4(f, h, 2, 3, 6, 7);
        JS_MERGE44(p, q);
        JS_MERGE44(r, u);
        js_i32x4_store(a + l, p); js_i32x4_store(a + l + 4, q);
        js_i32x4_store(a + l + 8, r); js_i32x4_store(a + l + 12, u);
    }
    for (w = 8; w < full; w *= 2) {
        for (l = 0; l < full; l += 2 * w) {
            size_t m = l + w < full ? l + w : full, e = m + w < full ? m + w : full, p = l, q = m, o = l;
            js_i32x4 lo, hi;

            if (m == e) {
                memcpy(t + l, a + l, (e - l) * sizeof(*a));
                continue;
            }
            lo = js_i32x4_load(a + p);
            hi = js_i32x4_load(a + q);
            p += 4;
            q += 4;
            for (;;) {
                JS_MERGE44(lo, hi);
                js_i32x4_store(t + o, lo);
                o += 4;
                if (p < m && (q >= e || a[p] <= a[q])) {
                    lo = js_i32x4_load(a + p);
                    p += 4;
                } else if (q < e) {
                    lo = js_i32x4_load(a + q);
                    q += 4;
                } else {
                    break;
                }
            }
            js_i32x4_store(t + o, hi);
        }
        s = a;
        a = t;
        t = s;
    }
    memcpy(v, a, n * sizeof(*a));
}
#else
JS_DEF_MERGE(js_i32_merge, int32_t)
static void js_i32_sort_small(int32_t *v, size_t n)
{
    int32_t t[JS_SORT_RADIX], *r = js_i32_merge(v, t, n);

    if (r != v)
        memcpy(v, r, n * sizeof(*v));
}
#endif

/* Smallest first. `t`: room for as many, only needed from JS_SORT_RADIX on. */
static void js_i32_sort(int32_t *a, int32_t *t, size_t n)
{
    size_t i;
    int32_t *r;

    for (i = 1; i < n && a[i - 1] <= a[i]; i++)
        ;
    if (i >= n)
        return;
    if (n < JS_SORT_RADIX) {
        js_i32_sort_small(a, n);
        return;
    }
    r = js_i32_deal(a, t, n, n < JS_SORT_WIDE ? 8 : 11);
    if (r != a)
        memcpy(a, r, n * sizeof(*a));
}

/* The same for keys of 64 bits; `t` is needed always. */
static void js_u64_sort(uint64_t *a, uint64_t *t, size_t n)
{
    size_t i;
    uint64_t *r;

    for (i = 1; i < n && a[i - 1] <= a[i]; i++)
        ;
    if (i >= n)
        return;
    r = n < JS_SORT_RADIX ? js_u64_merge(a, t, n) : js_u64_deal(a, t, n, n < JS_SORT_WIDE ? 8 : 11);
    if (r != a)
        memcpy(a, r, n * sizeof(*a));
}

/* Doubles by way of their bits, which are in order as integers once those of the negative ones are turned over. There is no NaN among them and no -0:
   that one is equal to 0, and two that are equal stay in their order. */
static void js_f64_sort(double *a, double *t, size_t n)
{
    uint64_t *k = (uint64_t *)(void *)a, x;
    size_t i;

    for (i = 0; i < n; i++) {
        memcpy(&x, &a[i], 8);
        x ^= (uint64_t)((int64_t)x >> 63) | (uint64_t)1 << 63;
        memcpy(&k[i], &x, 8);
    }
    js_u64_sort(k, (uint64_t *)(void *)t, n);
    for (i = 0; i < n; i++) {
        memcpy(&x, &k[i], 8);
        x ^= (uint64_t)((int64_t)~x >> 63) | (uint64_t)1 << 63;
        memcpy(&a[i], &x, 8);
    }
}

/* 0: numbers that js_f64_sort can take, 1: there is a -0, 2: there is a NaN. */
static int js_f64_odd(const double *a, size_t n)
{
    size_t i;
    int zero = 0, nan = 0;

    for (i = 0; i < n; i++) {
        uint64_t x;

        memcpy(&x, &a[i], 8);
        zero |= x == (uint64_t)1 << 63;
        nan |= a[i] != a[i];
    }
    return nan ? 2 : zero;
}

/* ---- ints in the order of their texts ---- */

/* The text of an int as a number: four bits for each character from the top, those of '-' below those of the digits, and 0 behind the last. So the
   order of these numbers is the order of the texts. */
static uint64_t js_i32_text_key(int32_t v)
{
    uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    uint64_t k = 0;
    int at = 0;

    do {
        k |= (uint64_t)(u % 10 + 2) << at;
        u /= 10;
        at += 4;
    } while (u != 0);
    if (v < 0) {
        k |= (uint64_t)1 << at;
        at += 4;
    }
    return k << (44 - at);
}

static int32_t js_i32_of_text_key(uint64_t k)
{
    uint32_t u = 0, d;
    bool minus = (k >> 40) == 1;

    for (k = minus ? k << 24 : k << 20; (d = (uint32_t)(k >> 60)) != 0; k <<= 4)
        u = u * 10 + (d - 2);
    return minus ? (int32_t)(0u - u) : (int32_t)u;
}

static void js_i32_sort_texts(int32_t *a, uint64_t *k, uint64_t *t, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        k[i] = js_i32_text_key(a[i]);
    js_u64_sort(k, t, n);
    for (i = 0; i < n; i++)
        a[i] = js_i32_of_text_key(k[i]);
}
