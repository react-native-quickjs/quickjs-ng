/*
 * QuickJS Javascript Engine
 *
 * Copyright (c) 2017-2026 Fabrice Bellard
 * Copyright (c) 2017-2024 Charlie Gordon
 * Copyright (c) 2023-2026 Ben Noordhuis
 * Copyright (c) 2023-2026 Saúl Ibarra Corretgé
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
#ifndef QUICKJS_H
#define QUICKJS_H

#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

#define QUICKJS_NG 1

/* Helpers. */
#if defined(_WIN32) || defined(__CYGWIN__)
# define QUICKJS_NG_PLAT_WIN32 1
#endif /* defined(_WIN32) || defined(__CYGWIN__) */

#if defined(__GNUC__) || defined(__clang__)
# define QUICKJS_NG_CC_GNULIKE 1
#endif /* defined(__GNUC__) || defined(__clang__) */

/*
 * `JS_EXTERN` -- helper macro that must be used to mark the external
 * interfaces of libqjs.
 *
 * Define BUILDING_QJS_SHARED when building and USING_QJS_SHARED when using
 * shared libqjs.
 *
 * Windows note: The `__declspec` syntax is supported by both Clang and GCC.
 * If building qjs, the BUILDING_QJS_SHARED macro must be defined for libqjs
 * (and only for it) to properly export symbols.
 */
#ifdef QUICKJS_NG_PLAT_WIN32
# if defined(BUILDING_QJS_SHARED)
#  define JS_EXTERN __declspec(dllexport)
# elif defined(USING_QJS_SHARED)
#  define JS_EXTERN __declspec(dllimport)
# else
#  define JS_EXTERN /* nothing */
# endif
#else
# if defined(BUILDING_QJS_SHARED) && defined(QUICKJS_NG_CC_GNULIKE)
#  define JS_EXTERN __attribute__((visibility("default")))
# else
#  define JS_EXTERN /* nothing */
# endif
#endif /* QUICKJS_NG_PLAT_WIN32 */

/*
 * `JS_LIBC_EXTERN` -- helper macro that must be used to mark the extern
 * interfaces of quickjs-libc specifically.
 */
#if defined(QUICKJS_NG_BUILD) && !defined(QJS_BUILD_LIBC) && defined(QUICKJS_NG_PLAT_WIN32)
/*
 * We are building QuickJS-NG, quickjs-libc is a static library and we are on
 * Windows. Then, make sure to not export any interfaces.
 */
# define JS_LIBC_EXTERN /* nothing */
#else
/*
 * Otherwise, if we are either (1) not building QuickJS-NG, (2) libc is built as
 * a part of libqjs, or (3) we are not on Windows, define JS_LIBC_EXTERN to
 * JS_EXTERN.
 */
# define JS_LIBC_EXTERN JS_EXTERN
#endif

/*
 * `JS_MODULE_EXTERN` -- helper macro that must be used to mark `js_init_module`
 * and other public functions of the binary modules. See examples/ for examples
 * of the usage.
 *
 * Windows note: -DQUICKJS_NG_MODULE_BUILD must be set when building a binary
 * module to properly set __declspec.
 */
#ifdef QUICKJS_NG_PLAT_WIN32
# ifdef QUICKJS_NG_MODULE_BUILD
#  define JS_MODULE_EXTERN __declspec(dllexport)
# else
#  define JS_MODULE_EXTERN __declspec(dllimport)
# endif
#else
# if defined(QUICKJS_NG_MODULE_BUILD) && defined(QUICKJS_NG_CC_GNULIKE)
#  define JS_MODULE_EXTERN __attribute__((visibility("default")))
# else
#  define JS_MODULE_EXTERN /* nothing */
# endif
#endif /* QUICKJS_NG_PLAT_WIN32 */

/* Borrowed from Folly */
#ifndef JS_PRINTF_FORMAT
/* Clang on Windows doesn't seem to support _Printf_format_string_ */
#if defined(_MSC_VER) && !defined(__clang__)
#include <sal.h>
#define JS_PRINTF_FORMAT _Printf_format_string_
#define JS_PRINTF_FORMAT_ATTR(format_param, dots_param)
#else
#define JS_PRINTF_FORMAT
#if !defined(__clang__) && defined(__GNUC__)
#define JS_PRINTF_FORMAT_ATTR(format_param, dots_param) \
  __attribute__((format(gnu_printf, format_param, dots_param)))
#else
#define JS_PRINTF_FORMAT_ATTR(format_param, dots_param) \
  __attribute__((format(printf, format_param, dots_param)))
#endif
#endif
#endif

/*
 * `JS_CALL_X` -- macro tree for calling a function with a variable number of arguments.
 * This is used for bulk operations such as freeing values or atoms.
 */
#define JS_COUNT_ARGS_(_0, _8, _7, _6, _5, _4, _3, _2, _1, N, ...) N
#define JS_COUNT_ARGS(...) JS_COUNT_ARGS_(0, __VA_ARGS__, 8, 7, 6, 5, 4, 3, 2, 1, 0)

#define JS_CALLX1(F,X,a)               do { F(X,a); } while (0)
#define JS_CALLX2(F,X,a,b)             do { F(X,a); F(X,b); } while (0)
#define JS_CALLX3(F,X,a,b,c)           do { F(X,a); F(X,b); F(X,c); } while (0)
#define JS_CALLX4(F,X,a,b,c,d)         do { F(X,a); F(X,b); F(X,c); F(X,d); } while (0)
#define JS_CALLX5(F,X,a,b,c,d,e)       do { F(X,a); F(X,b); F(X,c); F(X,d); F(X,e); } while (0)
#define JS_CALLX6(F,X,a,b,c,d,e,f)     do { F(X,a); F(X,b); F(X,c); F(X,d); F(X,e); F(X,f); } while (0)
#define JS_CALLX7(F,X,a,b,c,d,e,f,g)   do { F(X,a); F(X,b); F(X,c); F(X,d); F(X,e); F(X,f); F(X,g); } while (0)
#define JS_CALLX8(F,X,a,b,c,d,e,f,g,h) do { F(X,a); F(X,b); F(X,c); F(X,d); F(X,e); F(X,f); F(X,g); F(X,h); } while (0)

#define JS_CALLX__(F, X, N, ...) JS_CALLX##N(F, X, __VA_ARGS__)
#define JS_CALLX_(F, X, N, ...) JS_CALLX__(F, X, N, __VA_ARGS__)

#undef QUICKJS_NG_CC_GNULIKE
#undef QUICKJS_NG_PLAT_WIN32

typedef struct JSRuntime JSRuntime;
typedef struct JSContext JSContext;
typedef struct JSObject JSObject;
typedef uint32_t JSClassID;
typedef uint32_t JSAtom;

/* Unless documented otherwise, C string pointers (`char *` or `const char *`)
   are assumed to verify these constraints:
   - unless a length is passed separately, the string has a null terminator
   - string contents is either pure ASCII or is UTF-8 encoded.
 */

/* Overridable purely for testing purposes; don't touch. */
#ifndef JS_NAN_BOXING
#if INTPTR_MAX < INT64_MAX
#define JS_NAN_BOXING 1 /* Use NAN boxing for 32bit builds. */
#endif
#endif

/* Eight-byte values on a 64-bit target: one word holds every value, a double
   included, instead of a 16-byte union and tag pair. Off by default, so the
   build is then the one without the feature.

   With it on, `JSValue` is a `uint64_t` and the `.u` / `.tag` struct fields do
   not exist: every user of a value goes through the JS_VALUE_* macros below.
   ABI-incompatible: code compiled with the flag and code compiled without it
   cannot be linked together, and a bytecode file, a profile or a compiled unit
   from one mode is refused by the other.

   Android: a build with this flag must pass
   `android:allowNativeHeapPointerTagging="false"` in the manifest, because
   Android 11 and later tag heap pointers in their top byte, which the encoding
   below does not expect. iOS on arm64 needs nothing: user addresses fit in the
   encoded range and pointer authentication applies to code pointers, not to the
   data pointers a value holds. */
#ifndef QJS_NAN_BOXING64
#define QJS_NAN_BOXING64 0
#endif

#if QJS_NAN_BOXING64 && JS_NAN_BOXING
#error "JS_NAN_BOXING and QJS_NAN_BOXING64 are mutually exclusive"
#endif

#if QJS_NAN_BOXING64 && UINTPTR_MAX != 0xffffffffffffffff
#error "QJS_NAN_BOXING64 needs a 64-bit target"
#endif

#if QJS_NAN_BOXING64
/* The tag is the top 16 bits of the value. JS_TAG_OBJECT is 0, so an object's value is its address; the tags with a reference count come
   first, and any tag from JS_TAG_FLOAT64 up is a double. */
enum {
    JS_TAG_FIRST       = 0,
    JS_TAG_OBJECT      = 0,
    JS_TAG_FUNCTION_BYTECODE = 1, /* used internally */
    JS_TAG_MODULE      = 2, /* used internally */
    JS_TAG_STRING_ROPE = 3,
    JS_TAG_STRING      = 4,
    JS_TAG_SYMBOL      = 5,
    JS_TAG_BIG_INT     = 6,

    JS_TAG_INT         = 7,
    JS_TAG_BOOL        = 8,
    JS_TAG_NULL        = 9,
    JS_TAG_UNDEFINED   = 10,
    JS_TAG_UNINITIALIZED = 11,
    JS_TAG_CATCH_OFFSET = 12,
    JS_TAG_EXCEPTION   = 13,
    JS_TAG_SHORT_BIG_INT = 14,
    JS_TAG_FLOAT64     = 15,
};
#else
enum {
    /* all tags with a reference count are negative */
    JS_TAG_FIRST       = -9, /* first negative tag */
    JS_TAG_BIG_INT     = -9,
    JS_TAG_SYMBOL      = -8,
    JS_TAG_STRING      = -7,
    JS_TAG_STRING_ROPE = -6,
    JS_TAG_MODULE      = -3, /* used internally */
    JS_TAG_FUNCTION_BYTECODE = -2, /* used internally */
    JS_TAG_OBJECT      = -1,

    JS_TAG_INT         = 0,
    JS_TAG_BOOL        = 1,
    JS_TAG_NULL        = 2,
    JS_TAG_UNDEFINED   = 3,
    JS_TAG_UNINITIALIZED = 4,
    JS_TAG_CATCH_OFFSET = 5,
    JS_TAG_EXCEPTION   = 6,
    JS_TAG_SHORT_BIG_INT = 7,
    JS_TAG_FLOAT64     = 8,
    /* any larger tag is FLOAT64 if JS_NAN_BOXING */
};
#endif

#if !defined(JS_CHECK_JSVALUE)
#define JSValueConst JSValue
#endif

// JS_CHECK_JSVALUE build mode does not produce working code but is here to
// help catch reference counting bugs at compile time, by making it harder
// to mix up JSValue and JSValueConst
//
// rules:
//
// - a function with a JSValue parameter takes ownership;
//   caller must *not* call JS_FreeValue
//
// - a function with a JSValueConst parameter does not take ownership;
//   caller *must* call JS_FreeValue
//
// - a function returning a JSValue transfers ownership to caller;
//   caller *must* call JS_FreeValue
//
// - a function returning a JSValueConst does *not* transfer ownership;
//   caller must *not* call JS_FreeValue
#if defined(JS_CHECK_JSVALUE)

typedef struct JSValueCheck *JSValue;
typedef const struct JSValueCheck *JSValueConst;

#define JS_MKVAL(tag, val)       ((JSValue)((tag) | (intptr_t)(val) << 4))
#define JS_MKPTR(tag, ptr)       ((JSValue)((tag) | (intptr_t)(ptr)))
#define JS_VALUE_GET_NORM_TAG(v) ((int)((intptr_t)(v) & 15))
#define JS_VALUE_GET_TAG(v)      ((int)((intptr_t)(v) & 15))
#define JS_VALUE_GET_SHORT_BIG_INT(v) JS_VALUE_GET_INT(v)
#define JS_VALUE_GET_PTR(v)      ((void *)((intptr_t)(v) & ~15))
#define JS_VALUE_GET_INT(v)      ((int)((intptr_t)(v) >> 4))
#define JS_VALUE_GET_BOOL(v)     ((int)((intptr_t)(v) >> 4))
#define JS_VALUE_GET_FLOAT64(v)  ((double)((intptr_t)(v) >> 4))
#define JS_TAG_IS_FLOAT64(tag)   ((int)(tag) == JS_TAG_FLOAT64)
#define JS_NAN                   JS_MKVAL(JS_TAG_FLOAT64, 0)

static inline JSValue __JS_NewFloat64(double d)
{
    return JS_MKVAL(JS_TAG_FLOAT64, (int)d);
}

static inline bool JS_VALUE_IS_NAN(JSValue v)
{
    (void)&v;
    return false;
}

#elif defined(JS_NAN_BOXING) && JS_NAN_BOXING

typedef uint64_t JSValue;

#define JS_VALUE_GET_TAG(v) (int)((v) >> 32)
#define JS_VALUE_GET_INT(v) (int)(v)
#define JS_VALUE_GET_BOOL(v) (int)(v)
#define JS_VALUE_GET_SHORT_BIG_INT(v) (int)(v)
#define JS_VALUE_GET_PTR(v) (void *)(intptr_t)(v)

#define JS_MKVAL(tag, val) (((uint64_t)(tag) << 32) | (uint32_t)(val))
#define JS_MKPTR(tag, ptr) (((uint64_t)(tag) << 32) | (uintptr_t)(ptr))

#define JS_FLOAT64_TAG_ADDEND (0x7ff80000 - JS_TAG_FIRST + 1) /* quiet NaN encoding */

static inline double JS_VALUE_GET_FLOAT64(JSValue v)
{
    union {
        JSValue v;
        double d;
    } u;
    u.v = v;
    u.v += (uint64_t)JS_FLOAT64_TAG_ADDEND << 32;
    return u.d;
}

#define JS_NAN (0x7ff8000000000000 - ((uint64_t)JS_FLOAT64_TAG_ADDEND << 32))

static inline JSValue __JS_NewFloat64(double d)
{
    union {
        double d;
        uint64_t u64;
    } u;
    JSValue v;
    u.d = d;
    /* normalize NaN */
    if ((u.u64 & 0x7fffffffffffffff) > 0x7ff0000000000000)
        v = JS_NAN;
    else
        v = u.u64 - ((uint64_t)JS_FLOAT64_TAG_ADDEND << 32);
    return v;
}

#define JS_TAG_IS_FLOAT64(tag) ((unsigned)((tag) - JS_TAG_FIRST) >= (JS_TAG_FLOAT64 - JS_TAG_FIRST))

/* same as JS_VALUE_GET_TAG, but return JS_TAG_FLOAT64 with NaN boxing */
static inline int JS_VALUE_GET_NORM_TAG(JSValue v)
{
    uint32_t tag;
    tag = JS_VALUE_GET_TAG(v);
    if (JS_TAG_IS_FLOAT64(tag))
        return JS_TAG_FLOAT64;
    else
        return tag;
}

static inline bool JS_VALUE_IS_NAN(JSValue v)
{
    uint32_t tag;
    tag = JS_VALUE_GET_TAG(v);
    return tag == (JS_NAN >> 32);
}

#else /* !JS_NAN_BOXING */

#if QJS_NAN_BOXING64

/* The debug-only pointer check below, and the bytecode and profile readers,
   need assert. */
#include <assert.h>

/*
 * One 64-bit word per value. The top 16 bits are the tag T, the rest is the payload.
 *
 * A pointer is stored as it is under its tag, so an object's value is the object's address. An immediate has its 32 bits at the bottom.
 *
 * A double is its own bit pattern when its top 16 bits are 15 or more, which leaves out only +0 and the smallest positive subnormals.
 * +0 is the int 0, the same number to a program. For the subnormals there are free patterns: arithmetic makes one NaN only, the
 * processor's default one, and a NaN from anywhere else is replaced by it (__JS_NewFloat64), so the 15 values that the top 16 bits have in a
 * NaN of the opposite sign are not used by any double. JS_NB64_SMALL moves the tops 0..14 there. Read as a double without decoding, such a
 * value is a NaN, so arithmetic may work on the stored words and decode them only when its result is a NaN.
 */
typedef uint64_t JSValue;

#define JS_NB64_TAG_BITS 48
#define JS_NB64_P_MASK   ((1ull << JS_NB64_TAG_BITS) - 1)
#if defined(__x86_64__) || defined(_M_X64)
#define JS_NB64_NAN      0xfff8000000000000ull
#define JS_NB64_SMALL    (0x7ff1ull << JS_NB64_TAG_BITS)
#else
#define JS_NB64_NAN      0x7ff8000000000000ull
#define JS_NB64_SMALL    (0xfff1ull << JS_NB64_TAG_BITS)
#endif

#define JS_VALUE_GET_TAG(v) ((int)((v) >> JS_NB64_TAG_BITS))
#define JS_VALUE_GET_INT(v) ((int32_t)(uint32_t)(v))
#define JS_VALUE_GET_BOOL(v) ((int)(v))
#ifdef __SIZEOF_INT128__
/* a short BigInt is the 48 bits below the tag */
#define JS_SHORT_BIG_INT_48 1
#define JS_VALUE_GET_SHORT_BIG_INT(v) ((int64_t)((v) << 16) >> 16)
#else
#define JS_VALUE_GET_SHORT_BIG_INT(v) ((int32_t)(uint32_t)(v))
#endif
#define JS_VALUE_GET_PTR(v) ((void *)(uintptr_t)((v) & JS_NB64_P_MASK))

#define JS_MKVAL(tag, val) \
    (((uint64_t)(tag) << JS_NB64_TAG_BITS) | (uint32_t)(val))

/* A pointer must fit the 48 bits below the tag. */
#ifdef NDEBUG
#define JS_NB64_CHECK_PTR(p) ((void)0)
#else
#define JS_NB64_CHECK_PTR(p) assert((uintptr_t)(p) < (1ull << 48))
#endif
#define JS_MKPTR(tag, p) \
    (JS_NB64_CHECK_PTR(p), \
     ((uint64_t)(tag) << JS_NB64_TAG_BITS) | (uintptr_t)(p))

/* Is `v` one of the subnormals that are stored moved? */
#define JS_NB64_IS_SMALL(v) (__builtin_expect((uint64_t)(v) - JS_NB64_SMALL < (15ull << JS_NB64_TAG_BITS), 0))

static inline double JS_VALUE_GET_FLOAT64(JSValue v)
{
    union {
        uint64_t u64;
        double d;
    } u;
    u.u64 = v;
    if (JS_NB64_IS_SMALL(v))
        u.u64 = v - JS_NB64_SMALL;
    return u.d;
}

#define JS_NAN JS_NB64_NAN

/* The value of the double with the bits `u`, whose top 16 bits are below 15. */
static inline JSValue __JS_NB64_NewSmall(uint64_t u)
{
    return u == 0 ? JS_MKVAL(JS_TAG_INT, 0) : u + JS_NB64_SMALL;
}

/* `d` is a number, the processor's default NaN, or the result of an addition, subtraction, multiplication or division of such values. */
static inline JSValue __JS_NewFloat64Arith(double d)
{
    union {
        uint64_t u64;
        double d;
    } u;

    u.d = d;
    if (__builtin_expect(u.u64 < (15ull << JS_NB64_TAG_BITS), 0))
        return __JS_NB64_NewSmall(u.u64);
    return u.u64;
}

static inline JSValue __JS_NewFloat64(double d)
{
    return d != d ? JS_NAN : __JS_NewFloat64Arith(d);
}

#define JS_TAG_IS_FLOAT64(tag) ((unsigned)(tag) >= JS_TAG_FLOAT64)

/* same as JS_VALUE_GET_TAG, but return JS_TAG_FLOAT64 with NaN boxing */
static inline int JS_VALUE_GET_NORM_TAG(JSValue v)
{
    int tag = JS_VALUE_GET_TAG(v);

    return JS_TAG_IS_FLOAT64(tag) ? JS_TAG_FLOAT64 : tag;
}

static inline bool JS_VALUE_IS_NAN(JSValue v)
{
    return v == JS_NAN;
}

#else /* !QJS_NAN_BOXING64 */

typedef union JSValueUnion {
    /* JS_MKVAL() writes all 64 bits even though only 32 are needed:
       leaving the upper half uninitialized makes GCC 14+ generate much
       slower code on x86-64. clang compiles the 32-bit store of int32 to
       faster code (integer-heavy compiled code runs about 3% slower with
       the 64-bit store), so under clang a value is written and read
       through int32; the two are the same value. uint64 is declared after
       float64 on purpose: clang lowers a union through its first member of
       the largest alignment, and with uint64 first JSValue was lowered
       differently, which cost about 15% instructions in hot compiled code. */
    int32_t int32;
    double float64;
    void *ptr;
#if defined(__SIZEOF_INT128__) && UINTPTR_MAX == 0xffffffffffffffff
/* a short BigInt fills the value's 64-bit word */
#define JS_SHORT_BIG_INT_64 1
    int64_t short_big_int;
#else
    int32_t short_big_int;
#endif
    uint64_t uint64;
} JSValueUnion;

typedef struct JSValue {
    JSValueUnion u;
    int64_t tag;
} JSValue;

#define JS_VALUE_GET_TAG(v) ((int32_t)(v).tag)
/* same as JS_VALUE_GET_TAG, but return JS_TAG_FLOAT64 with NaN boxing */
#define JS_VALUE_GET_NORM_TAG(v) JS_VALUE_GET_TAG(v)
#ifdef __clang__
#define JS_VALUE_GET_INT(v) ((v).u.int32)
#define JS_VALUE_GET_BOOL(v) ((v).u.int32)
#else
#define JS_VALUE_GET_INT(v) ((int)(v).u.uint64)
#define JS_VALUE_GET_BOOL(v) ((int)(v).u.uint64)
#endif
#define JS_VALUE_GET_SHORT_BIG_INT(v) ((v).u.short_big_int)
#define JS_VALUE_GET_FLOAT64(v) ((v).u.float64)
#define JS_VALUE_GET_PTR(v) ((v).u.ptr)

/* msvc doesn't understand designated initializers without /std:c++20 */
#ifdef __cplusplus
static inline JSValue JS_MKPTR(int64_t tag, void *ptr)
{
    JSValue v;
    v.u.ptr = ptr;
    v.tag = tag;
    return v;
}
static inline JSValue JS_MKVAL(int64_t tag, int32_t int32)
{
    JSValue v;
#ifdef __clang__
    v.u.int32 = int32;
#else
    v.u.uint64 = (uint32_t)int32;
#endif
    v.tag = tag;
    return v;
}
static inline JSValue JS_MKNAN(void)
{
    JSValue v;
    v.u.float64 = NAN;
    v.tag = JS_TAG_FLOAT64;
    return v;
}
/* provide as macros for consistency and backward compat reasons */
#define JS_MKPTR(tag, ptr) JS_MKPTR(tag, ptr)
#define JS_MKVAL(tag, val) JS_MKVAL(tag, val)
#define JS_NAN             JS_MKNAN() /* alas, not a constant expression */
#else
#define JS_MKPTR(tag, p)   (JSValue){ (JSValueUnion){ .ptr = p }, tag }
#ifdef __clang__
#define JS_MKVAL(tag, val) (JSValue){ (JSValueUnion){ .int32 = val }, tag }
#else
#define JS_MKVAL(tag, val) (JSValue){ (JSValueUnion){ .uint64 = (uint32_t)(val) }, tag }
#endif
#define JS_NAN             (JSValue){ (JSValueUnion){ .float64 = NAN }, JS_TAG_FLOAT64 }
#endif

#define JS_TAG_IS_FLOAT64(tag) ((unsigned)(tag) == JS_TAG_FLOAT64)

static inline JSValue __JS_NewFloat64(double d)
{
    JSValue v;
    v.tag = JS_TAG_FLOAT64;
    v.u.float64 = d;
    return v;
}

static inline bool JS_VALUE_IS_NAN(JSValue v)
{
    union {
        double d;
        uint64_t u64;
    } u;
    if (v.tag != JS_TAG_FLOAT64)
        return 0;
    u.d = v.u.float64;
    return (u.u64 & 0x7fffffffffffffff) > 0x7ff0000000000000;
}

#endif /* !QJS_NAN_BOXING64 */

#endif /* !JS_NAN_BOXING */

#if QJS_NAN_BOXING64
#define JS_VALUE_IS_BOTH_INT(v1, v2) \
    (JS_VALUE_GET_TAG(v1) == JS_TAG_INT && JS_VALUE_GET_TAG(v2) == JS_TAG_INT)
#define JS_VALUE_IS_BOTH_FLOAT(v1, v2) \
    (JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v1)) && \
     JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v2)))
#define JS_VALUE_HAS_REF_COUNT(v) (JS_VALUE_GET_TAG(v) < JS_TAG_INT)
#else
#define JS_VALUE_IS_BOTH_INT(v1, v2) ((JS_VALUE_GET_TAG(v1) | JS_VALUE_GET_TAG(v2)) == 0)
#define JS_VALUE_IS_BOTH_FLOAT(v1, v2) (JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v1)) && JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(v2)))

#define JS_VALUE_HAS_REF_COUNT(v) \
    ((unsigned)JS_VALUE_GET_TAG(v) >= (unsigned)JS_TAG_FIRST)
#endif

#if !QJS_NAN_BOXING64
#define __JS_NewFloat64Arith(d) __JS_NewFloat64(d)
#endif
/* int, bool, null and undefined: adjacent tags whose payload is a 32-bit integer */
#define JS_TAG_IS_INT_LIKE(tag) \
    ((unsigned)((int)(tag) - JS_TAG_INT) <= (unsigned)(JS_TAG_UNDEFINED - JS_TAG_INT))

/* special values */
#define JS_NULL      JS_MKVAL(JS_TAG_NULL, 0)
#define JS_UNDEFINED JS_MKVAL(JS_TAG_UNDEFINED, 0)
#define JS_FALSE     JS_MKVAL(JS_TAG_BOOL, 0)
#define JS_TRUE      JS_MKVAL(JS_TAG_BOOL, 1)
#define JS_EXCEPTION JS_MKVAL(JS_TAG_EXCEPTION, 0)
#define JS_UNINITIALIZED JS_MKVAL(JS_TAG_UNINITIALIZED, 0)

/* flags for object properties */
#define JS_PROP_CONFIGURABLE  (1 << 0)
#define JS_PROP_WRITABLE      (1 << 1)
#define JS_PROP_ENUMERABLE    (1 << 2)
#define JS_PROP_C_W_E         (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | JS_PROP_ENUMERABLE)
#define JS_PROP_LENGTH        (1 << 3) /* used internally in Arrays */
#define JS_PROP_TMASK         (3 << 4) /* mask for NORMAL, GETSET, VARREF, AUTOINIT */
#define JS_PROP_NORMAL         (0 << 4)
#define JS_PROP_GETSET         (1 << 4)
#define JS_PROP_VARREF         (2 << 4) /* used internally */
#define JS_PROP_AUTOINIT       (3 << 4) /* used internally */

/* flags for JS_DefineProperty */
#define JS_PROP_HAS_SHIFT        8
#define JS_PROP_HAS_CONFIGURABLE (1 << 8)
#define JS_PROP_HAS_WRITABLE     (1 << 9)
#define JS_PROP_HAS_ENUMERABLE   (1 << 10)
#define JS_PROP_HAS_GET          (1 << 11)
#define JS_PROP_HAS_SET          (1 << 12)
#define JS_PROP_HAS_VALUE        (1 << 13)

/* throw an exception if false would be returned
   (JS_DefineProperty/JS_SetProperty) */
#define JS_PROP_THROW            (1 << 14)
/* throw an exception if false would be returned in strict mode
   (JS_SetProperty) */
#define JS_PROP_THROW_STRICT     (1 << 15)

#define JS_PROP_NO_ADD           (1 << 16) /* internal use */
#define JS_PROP_NO_EXOTIC        (1 << 17) /* internal use */
#define JS_PROP_DEFINE_PROPERTY  (1 << 18) /* internal use */
#define JS_PROP_REFLECT_DEFINE_PROPERTY (1 << 19) /* internal use */

#ifndef JS_DEFAULT_STACK_SIZE
#define JS_DEFAULT_STACK_SIZE (1024 * 1024)
#endif

/* JS_Eval() flags */
#define JS_EVAL_TYPE_GLOBAL   (0 << 0) /* global code (default) */
#define JS_EVAL_TYPE_MODULE   (1 << 0) /* module code */
#define JS_EVAL_TYPE_DIRECT   (2 << 0) /* direct call (internal use) */
#define JS_EVAL_TYPE_INDIRECT (3 << 0) /* indirect call (internal use) */
#define JS_EVAL_TYPE_MASK     (3 << 0)

#define JS_EVAL_FLAG_STRICT   (1 << 3) /* force 'strict' mode */
#define JS_EVAL_FLAG_UNUSED   (1 << 4) /* unused */
/* compile but do not run. The result is an object with a
   JS_TAG_FUNCTION_BYTECODE or JS_TAG_MODULE tag. It can be executed
   with JS_EvalFunction(). */
#define JS_EVAL_FLAG_COMPILE_ONLY (1 << 5)
/* don't include the stack frames before this eval in the Error() backtraces */
#define JS_EVAL_FLAG_BACKTRACE_BARRIER (1 << 6)
/* allow top-level await in normal script. JS_Eval() returns a
   promise. Only allowed with JS_EVAL_TYPE_GLOBAL */
#define JS_EVAL_FLAG_ASYNC (1 << 7)
/* Register VM: how the source is lowered to register bytecode. Without either
   flag the runtime's compile mode decides (JS_SetCompileMode). OPTIMIZE runs
   the optimising lowering, for code that is written out (qjsc, a host that
   stores compiled bytecode) or runs long; FAST_COMPILE runs the baseline tier,
   which compiles several times faster and emits slower, valid code of the same
   format. The stack VM ignores both. */
#define JS_EVAL_FLAG_OPTIMIZE (1 << 8)
#define JS_EVAL_FLAG_FAST_COMPILE (1 << 9)
/* With JS_EVAL_FLAG_COMPILE_ONLY: the result is going to be written with JS_WriteObject. Every function is compiled at once, which takes less
   time than to compile the source now and what waited of it at the write. Without it the functions wait for their first call or for the
   write, for a result that is run in this process. */
#define JS_EVAL_FLAG_FOR_WRITE (1 << 10)
/* With JS_EVAL_TYPE_MODULE: a source that does not parse as a module is no error, JS_Eval returns undefined and leaves no exception. The
   source can then be compiled as a script. A module that parses but cannot be linked, as one that it imports is missing or has an error, still
   throws. For a file that can be either, in place of JS_DetectModule, which compiles the source only to find out. */
#define JS_EVAL_FLAG_TRY_MODULE (1 << 11)
/* For a console: `let`, `const` and `class` at the top level can declare a name again that an earlier script declared. */
#define JS_EVAL_FLAG_REPL (1 << 12)

typedef JSValue JSCFunction(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
typedef JSValue JSCFunctionMagic(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic);
typedef JSValue JSCFunctionData(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValueConst *func_data);
typedef JSValue JSCClosure(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, void *opaque);

typedef struct JSMallocFunctions {
    void *(*js_calloc)(void *opaque, size_t count, size_t size);
    void *(*js_malloc)(void *opaque, size_t size);
    void (*js_free)(void *opaque, void *ptr);
    void *(*js_realloc)(void *opaque, void *ptr, size_t size);
    size_t (*js_malloc_usable_size)(const void *ptr);
} JSMallocFunctions;

// Debug trace system: the debug output will be produced to the dump stream (currently
// stdout) if dumps are enabled and JS_SetDumpFlags is invoked with the corresponding
// bit set.
#define JS_DUMP_BYTECODE_FINAL   0x01  /* dump pass 3 final byte code */
#define JS_DUMP_BYTECODE_PASS2   0x02  /* dump pass 2 code */
#define JS_DUMP_BYTECODE_PASS1   0x04  /* dump pass 1 code */
#define JS_DUMP_BYTECODE_HEX     0x10  /* dump bytecode in hex */
#define JS_DUMP_BYTECODE_PC2LINE 0x20  /* dump line number table */
#define JS_DUMP_BYTECODE_STACK   0x40  /* dump compute_stack_size */
#define JS_DUMP_BYTECODE_STEP    0x80  /* dump executed bytecode */
#define JS_DUMP_READ_OBJECT     0x100  /* dump the marshalled objects at load time */
#define JS_DUMP_FREE            0x200  /* dump every object free */
#define JS_DUMP_GC              0x400  /* dump the occurrence of the automatic GC */
#define JS_DUMP_GC_FREE         0x800  /* dump objects freed by the GC */
#define JS_DUMP_MODULE_RESOLVE 0x1000  /* dump module resolution steps */
#define JS_DUMP_PROMISE        0x2000  /* dump promise steps */
#define JS_DUMP_LEAKS          0x4000  /* dump leaked objects and strings in JS_FreeRuntime */
#define JS_DUMP_ATOM_LEAKS     0x8000  /* dump leaked atoms in JS_FreeRuntime */
#define JS_DUMP_MEM           0x10000  /* dump memory usage in JS_FreeRuntime */
#define JS_DUMP_OBJECTS       0x20000  /* dump objects in JS_FreeRuntime */
#define JS_DUMP_ATOMS         0x40000  /* dump atoms in JS_FreeRuntime */
#define JS_DUMP_SHAPES        0x80000  /* dump shapes in JS_FreeRuntime */
#define JS_ABORT_ON_LEAKS    0x10C000  /* abort on atom/object/string leaks; for testing */

// Finalizers run in LIFO order at the very end of JS_FreeRuntime.
// Intended for cleanup of associated resources; the runtime itself
// is no longer usable.
typedef void JSRuntimeFinalizer(JSRuntime *rt, void *arg);

typedef struct JSGCObjectHeader JSGCObjectHeader;

/* Where the engine takes random bytes from: the keys of its hashes, once for the process when the first runtime is made, and the start of
   Math.random in each context. NULL, as it is at first: the system. For a host with a source of its own, and for tests and measurements that need
   the same bytes every time. The function is called on the thread that makes the runtime or context and has to fill the buffer. The keys keep a
   program safe from input made of names that share a hash, so bytes that others can guess are for tests only. Call it before the first runtime. */
JS_EXTERN void JS_SetRandomSource(void (*fill)(void *opaque, void *buf, size_t len), void *opaque);
JS_EXTERN JSRuntime *JS_NewRuntime(void);
/* info lifetime must exceed that of rt */
JS_EXTERN void JS_SetRuntimeInfo(JSRuntime *rt, const char *info);
/* No effect: JSON.parse is always eager. Kept for API compatibility. */
JS_EXTERN void JS_SetJSONLazyEnabled(JSRuntime *rt, bool enabled);
/* use 0 to disable memory limit */
JS_EXTERN void JS_SetMemoryLimit(JSRuntime *rt, size_t limit);
/* Memory use to stay under, in bytes; 0, the default: none. The nearer the
   memory in use comes to it, the less the engine keeps that it can do without,
   in stages: from 70% on garbage is bounded as with JS_SetGCBound and little
   free memory is kept, from 85% on no machine code is compiled and all is
   collected whenever half of what is left was used, from 95% on the same, and
   when what lives does not fit, the handler of JS_SetMemoryHandler is asked.
   Without one the script ends with an error that it cannot catch, as at the
   limit. A stage ends 5% below where it began. A single large request
   that does not fit (an ArrayBuffer) throws an error that can be caught.
   The target can be passed for a moment, for nothing is collected inside of an
   allocation; the limit holds above it. Collections that are put off
   (JS_SetGCDeferred) run all the same from 95% on. A small target also means smaller steps
   between collections, and below 4 MB no nursery.
   It counts what JS_GetMallocSize says, machine code, the memories of
   WebAssembly that no other thread shares, and what JS_AdjustExternalMemory was
   told. It does not count memory of the host's own. */
JS_EXTERN void JS_SetMemoryTarget(JSRuntime *rt, size_t bytes);
/* 0 to 3 */
JS_EXTERN int JS_GetMemoryStage(JSRuntime *rt);
typedef enum JSMemoryAction {
    JS_MEMORY_STOP,     /* the request fails: the script ends with an out of memory error */
    JS_MEMORY_RETRY,    /* the host has freed something; if it has not, this is JS_MEMORY_STOP */
    JS_MEMORY_RAISE,    /* *limit is higher now, or 0 for none */
} JSMemoryAction;
/* Asked when `used` bytes and what is requested do not fit under *limit, which is the limit or the target of the runtime. It may free memory with js_free_rt
   and memory of the host's own, but not run JavaScript or free values: the engine can be in the middle of anything. It is not asked from within itself.
   While there is a handler or a target the engine keeps 64 KB, which it gives back when the system has no more memory. */
typedef JSMemoryAction JSMemoryHandler(JSRuntime *rt, size_t used, size_t *limit, void *opaque);
JS_EXTERN void JS_SetMemoryHandler(JSRuntime *rt, JSMemoryHandler *handler, void *opaque);
/* Where the characters of large strings go when the memory in use comes near the target of JS_SetMemoryTarget, those that were not used for longest first.
   The script sees no difference, but reading such a string is slow. `min_size` is the size in bytes from which on a string may go, at least 4096. The
   characters are cut into blocks of 64 KB, or of 16 KB with a target below 4 MB, of which four are kept in memory; so set the target first.
   put: keeps a copy of `size` bytes and writes what it is to be found by to *id. It returns 0, or another value when it has no room: then they stay in memory.
   get: reads `size` bytes of it from `offset` on. It must not fail; if it does (another value than 0), the script ends as without memory.
   drop: the block is needed no more. Also called while the runtime is freed.
   They may not call the engine, and nothing encrypts what they get: a host that writes it to a disk should, a key that is only in memory is enough.
   The struct is copied. A `store` of NULL ends it. Returns -1 when there is no memory for the blocks, or a store has something in it. */
typedef struct JSLargeStore {
    int (*put)(void *opaque, const void *data, size_t size, uint64_t *id);
    int (*get)(void *opaque, uint64_t id, size_t offset, void *data, size_t size);
    void (*drop)(void *opaque, uint64_t id);
    void *opaque;
} JSLargeStore;
JS_EXTERN int JS_SetLargeStore(JSRuntime *rt, const JSLargeStore *store, size_t min_size);
JS_EXTERN void JS_SetDumpFlags(JSRuntime *rt, uint64_t flags);
JS_EXTERN uint64_t JS_GetDumpFlags(JSRuntime *rt);
JS_EXTERN size_t JS_GetGCThreshold(JSRuntime *rt);
JS_EXTERN void JS_SetGCThreshold(JSRuntime *rt, size_t gc_threshold);
/* Yield-aware collection pacing. `cap` is how many consecutive unproductive
   collections may widen the trigger: each doubles the growth step, bounded to
   a fraction of the live heap, and one productive collection resets it. 0
   keeps the unmodified rule. */
JS_EXTERN int JS_GetGCPacingCap(JSRuntime *rt);
JS_EXTERN void JS_SetGCPacingCap(JSRuntime *rt, int cap);
/* use 0 to disable maximum stack size check */
/* Without a call to this, the limit is derived from the thread's real stack (up to
   64 MB, less a margin) each time the stack top is recorded. */
JS_EXTERN void JS_SetMaxStackSize(JSRuntime *rt, size_t stack_size);
#if defined(QJS_JIT) && QJS_JIT
/* The JIT of the register VM. Off, templates only, or the optimizer too, which is what a new runtime starts with. A change applies to code
   compiled later; optimized code is thrown away when the optimizer is switched off. */
enum { JS_JIT_OFF = 0, JS_JIT_BASELINE = 1, JS_JIT_FULL = 2, JS_JIT_AHEAD = 3 /* only code compiled ahead of time, see JSJITUnit */ };
JS_EXTERN void JS_SetJITMode(JSRuntime *rt, int mode);
/* The mode a runtime is in, or why it has no JIT: JS_NewRuntime found too little memory, the system gives no memory for code, or the engine was
   built wrongly (a build with the JIT's checks aborts then). */
enum { JS_JIT_NO_MEMORY = -1, JS_JIT_NO_EXEC = -2, JS_JIT_NO_LAYOUT = -3 };
JS_EXTERN int JS_GetJITMode(JSRuntime *rt);
#if defined(QJS_JIT_DEBUG) && QJS_JIT_DEBUG
JS_EXTERN int JS_JITTestFunction(JSContext *ctx, JSValueConst func, int what); /* see quickjs-jit-api.inc */
JS_EXTERN int JS_AtomicsTestWaiters(const void *ptr); /* how many threads wait at an address */
#endif
/* Code that was compiled ahead of time and is part of the program: jit/unit.mjs makes an assembler file of this from what a run with
   QJS_JIT_KEEP and QJS_JIT_UNIT set left behind. A program linked with one uses it in every runtime, without the compiler: JS_SetJITMode asks for
   that as well. One that does not fit the engine or the processor is not used, and the compiler runs as without it. */
typedef struct JSJITUnit {
    const uint8_t *head;
    uint64_t nhead;
    uint8_t *code;
    uint64_t *tables;
} JSJITUnit;
/* Making such code in an app that goes on running. The first two are for a runtime right after JS_NewRuntime, before it has a context.
   JS_StartJITTraining: learn all that code compiled ahead of time needs. `lessons` names a file of JS_WriteJITLessons, or is NULL.
   JS_LoadJITCode: run with the code in the file `path` and without the compiler, as a program linked with it would, and note what it lacks.
   JS_WriteJITCode: write the code to `path` and what a unit needs beside it to `path`.links. The runtime goes on as before, and may be asked again.
   JS_WriteJITLessons: write what was noted since JS_LoadJITCode. A file is complete, or it is not there under its name.
   All return 0, or -1 when it cannot be done: the file is of another engine or processor, the runtime was not prepared, the disk is full. */
JS_EXTERN int JS_StartJITTraining(JSRuntime *rt, const char *lessons);
JS_EXTERN int JS_LoadJITCode(JSRuntime *rt, const char *path);
JS_EXTERN int JS_WriteJITCode(JSRuntime *rt, const char *path);
JS_EXTERN int JS_WriteJITLessons(JSRuntime *rt, const char *path);
/* What the engine was told it is with QJS_JIT_BUILD_ID, or "". */
JS_EXTERN const char *JS_GetJITBuildID(void);
/* The unit linked into the program: 1 this runtime uses it, 0 there is none, -1 it was made for another engine or processor. The last is known
   for certain only after the first function of the program was loaded. */
JS_EXTERN int JS_GetJITUnitState(JSRuntime *rt);
/* Upper bound of the machine code of this runtime, in bytes. */
JS_EXTERN void JS_SetJITMemoryLimit(JSRuntime *rt, size_t bytes);
/* What a run learned about its hot functions, to give to a later run of the same program before it is evaluated: its hot functions are then
   compiled at their first call. The profile holds no machine code and fits every CPU; a wrong or old one costs time, never correctness.
   JS_WriteJITProfile returns NULL without a JIT; free the result with js_free_rt. JS_SetJITProfile copies the buffer (NULL: none any more) and
   returns -1 when it is not a profile. */
JS_EXTERN uint8_t *JS_WriteJITProfile(JSRuntime *rt, size_t *psize);
JS_EXTERN int JS_SetJITProfile(JSRuntime *rt, const uint8_t *buf, size_t size);
#endif
#if defined(QJS_WASM) && QJS_WASM
/* The code of WebAssembly modules that was compiled ahead of time (jit/wasmc.c) and linked into the program: there is none, the program uses it, or
   it was made for another version of the engine or another processor. */
enum { JS_WASM_UNIT_NONE = 0, JS_WASM_UNIT_USED = 1, JS_WASM_UNIT_OTHER = -1 };
JS_EXTERN int JS_GetWasmUnitState(JSRuntime *rt);

/* On 64-bit Linux, Android and macOS an access outside a WebAssembly memory is found by SIGSEGV or SIGBUS (docs: Signals and WebAssembly). The engine
   puts its handler in front of the others with every new memory and now and then between calls. JS_InstallWasmSignalHandler does that right away:
   call it after something else, like a crash reporter, has installed a handler. It does nothing before the first memory, and on other systems.
   JS_HandleWasmSignal is for a handler of the program's own, with the arguments of a SA_SIGINFO handler: 1 means that this was such an access and
   the handler has to return at once, 0 that it was something else.
   On Windows it is an access violation, and the engine's is a vectored exception handler. A program's own one gives the code of the exception, the
   EXCEPTION_RECORD and the CONTEXT; after 1 it returns EXCEPTION_CONTINUE_EXECUTION. */
JS_EXTERN void JS_InstallWasmSignalHandler(void);
JS_EXTERN int JS_HandleWasmSignal(int sig, void *info, void *context);

/* Keep the machine code of WebAssembly modules from one run of the program to the next. Both functions return -1 when that is not possible: in an
   engine that makes no code (QJS_JIT_AHEAD), and before the runtime has a context.

   With a folder, the engine writes and maps the files itself. It is made if it is missing. It has to belong to the user, and nobody else may be
   able to write to it, because what is in it is executed. The engine deletes nothing there: files of an older engine or of modules that are gone
   stay until the host empties the folder, which it may do at any time. NULL: no folder any more. */
JS_EXTERN int JS_SetWasmCacheDir(JSRuntime *rt, const char *dir);

/* Or the host keeps the bytes. The same holds for the place it puts them. `name` has only characters that are good in a file name. */
typedef struct JSWasmCache {
    void *opaque;
    uint8_t *(*load)(void *opaque, const char *name, size_t *len);     /* a block from malloc, which the engine frees; or NULL */
    void (*store)(void *opaque, const char *name, const uint8_t *data, size_t len);    /* called on any thread */
} JSWasmCache;
JS_EXTERN int JS_SetWasmCache(JSRuntime *rt, const JSWasmCache *cache);
#endif
/* The compile mode of source evaluated without JS_EVAL_FLAG_OPTIMIZE or
   JS_EVAL_FLAG_FAST_COMPILE, including eval() and new Function. The default is
   JS_COMPILE_FAST in every build: optimised bytecode is written offline (qjsc)
   and loaded, and an AOT unit binds to the program loaded from it. */
#define JS_COMPILE_FAST 0
#define JS_COMPILE_OPTIMIZE 1
JS_EXTERN void JS_SetCompileMode(JSRuntime *rt, int mode);
JS_EXTERN int JS_GetCompileMode(JSRuntime *rt);
/* should be called when changing thread to update the stack top value
   used to check stack overflow. */
JS_EXTERN void JS_UpdateStackTop(JSRuntime *rt);
JS_EXTERN JSRuntime *JS_NewRuntime2(const JSMallocFunctions *mf, void *opaque);
JS_EXTERN void JS_FreeRuntime(JSRuntime *rt);
/* In place of JS_FreeRuntime when the process ends right after it: the system takes the memory back at once, freeing it object by object takes longer the
   more there is. The engine's threads are gone when it returns, no other thread wakes the runtime any more, and what JS_AddRuntimeFinalizer has been
   given was called. The finalizers of objects and of buffers are not called: a host that needs them uses JS_FreeRuntime. Neither the contexts nor
   any value have to be freed before, and nothing may be used after it, `rt` included. */
JS_EXTERN void JS_LeaveRuntime(JSRuntime *rt);
JS_EXTERN void *JS_GetRuntimeOpaque(JSRuntime *rt);
JS_EXTERN void JS_SetRuntimeOpaque(JSRuntime *rt, void *opaque);
JS_EXTERN int JS_AddRuntimeFinalizer(JSRuntime *rt,
                                     JSRuntimeFinalizer *finalizer, void *arg);
typedef void JS_MarkFunc(JSRuntime *rt, JSGCObjectHeader *gp);
JS_EXTERN void JS_MarkValue(JSRuntime *rt, JSValueConst val,
                            JS_MarkFunc *mark_func);
JS_EXTERN void JS_RunGC(JSRuntime *rt);
JS_EXTERN size_t JS_GetMallocSize(JSRuntime *rt);
/* Each runtime makes small new objects in a nursery of its own, where those that
   die young cost next to nothing. A runtime that should use as little memory as
   possible can do without; its objects are then counted from the start. To be
   called before the first context is made: returns -1 and changes nothing
   after that, 0 otherwise. */
JS_EXTERN int JS_SetNursery(JSRuntime *rt, bool on);
/* Bound the garbage in cycles that waits for a collection: a full collection
   runs when the memory in use passes twice what the last one left, and 16 MB
   more. Off by default: the engine then lets garbage wait while collections
   have found little, which is faster, but a small program can come to use
   hundreds of megabytes and stops for as long as it takes to free them.

   Measured on a desktop processor, off -> on:
   - a program that keeps replacing the objects of a doubly linked list of
     40,000: at most 899 -> 45 MB, longest stop 105 -> 10 ms, 46% more time;
     with 1,200,000: 995 -> 244 MB, 146 -> 94 ms, 96% more time
   - a library for reactive data (MobX): 199 -> 58 MB, 10% more time
   - parsers of JavaScript: espree 263 -> 179 MB, 12% more time; TypeScript
     306 -> 265 MB, 4% more time
   - programs that make few cycles: 0 to 3% more time

   With JS_SetGCPieces the bound is what the collector steers to: the program
   goes on while garbage is looked for, and can pass the bound for a while when
   it makes garbage faster than that is found. Measured with a program that does
   nothing else, live / bound / most in use: 2 / 20 / 32 MB, 8 / 32 / 55 MB,
   31 / 79 / 124 MB.
   It can be switched at any time, also from a function that JS called. A
   collection that is deferred (JS_SetGCDeferred) is not started by this. */
JS_EXTERN void JS_SetGCBound(JSRuntime *rt, bool bounded);
/* Memory work in pieces of about `us` microseconds between pieces of the
   program, instead of long stops; 0, the default: off. Garbage in cycles is
   then looked for among the objects that became old together, and in the whole
   heap when it grows all the same. Register VM only: -1 otherwise.
   In a runtime with a bound (JS_SetGCBound) the pieces follow each other
   without a pause when the memory in use comes near it, and PAST IT EACH TAKES
   AT LEAST A MILLISECOND, also if `us` is less: a host that has only so much
   time for a frame has to count with that.
   A host that defers collections (JS_SetGCDeferred) gets no pieces while it does.
   It can be called at any time and returns at once: what is under way is ended
   by the next pieces. */
JS_EXTERN int JS_SetGCPieces(JSRuntime *rt, int us);
/* The host has time, `us` microseconds of it: do what is open now, and what
   would otherwise be a stop in the middle of what the program does next. To
   be called whenever the program waits: after a frame, for one. Returns in how
   many milliseconds there is more to do, if the program still waits then;
   0: now; -1: nothing is left. A host whose program waits for the user calls it
   again after that time. Then the garbage of a program that has stopped is gone
   within a second, and its spare memory is given back. */
JS_EXTERN int JS_RunGCPieces(JSRuntime *rt, int us);
/* A collection of cycles stops the program, the longer the more objects there
   are. An embedder that knows when its program is idle (between two frames,
   after a request, while it waits for events) can have collections run then:

       JS_SetGCDeferred(rt, true, 0);
       for (;;) {
           run_a_task(ctx);             // JS_Call, JS_ExecutePendingJob, ...
           if (nothing_to_do_now() && JS_HasPendingGC(rt))
               JS_RunPendingGC(rt);
       }

   While deferred, a collection that falls due while JS is running is only
   noted. `limit` bytes in use is a hard ceiling past which the engine collects
   anyway; 0 derives one, four times the threshold that each collection sets
   anew, so that it follows the memory in use. Turning
   deferral off runs a pending collection at once, so do that with an empty JS
   stack too. Reference counting is not affected: what is in no cycle is freed
   as before. */
JS_EXTERN void JS_SetGCDeferred(JSRuntime *rt, bool deferred, size_t limit);
JS_EXTERN bool JS_HasPendingGC(JSRuntime *rt);
/* Runs the collection that was noted, if there is one. Must be called with an
   empty JS stack: not from a function that JS called. */
JS_EXTERN void JS_RunPendingGC(JSRuntime *rt);
/* For a host that keeps an object without a reference until its finalizer has
   run. In a finalizer: whether the other object still has its data. Anywhere
   else: whether the object can be used; one that waits to be freed cannot
   (JS_SetGCPieces), although its finalizer has not run yet. */
JS_EXTERN bool JS_IsLiveObject(JSRuntime *rt, JSValueConst obj);

JS_EXTERN JSContext *JS_NewContext(JSRuntime *rt);
JS_EXTERN void JS_FreeContext(JSContext *s);
JS_EXTERN JSContext *JS_DupContext(JSContext *ctx);
JS_EXTERN void *JS_GetContextOpaque(JSContext *ctx);
JS_EXTERN void JS_SetContextOpaque(JSContext *ctx, void *opaque);
JS_EXTERN JSRuntime *JS_GetRuntime(JSContext *ctx);
JS_EXTERN void JS_SetClassProto(JSContext *ctx, JSClassID class_id, JSValue obj);
JS_EXTERN JSValue JS_GetClassProto(JSContext *ctx, JSClassID class_id);
JS_EXTERN JSValue JS_GetFunctionProto(JSContext *ctx);

/* Debug callback - invoked when the interpreter hits an OP_debug opcode.
   Return 0 to continue execution. Return non-zero to abort execution at
   this point: the engine will jump to the exception handler.  The
   callback may itself call JS_Throw* to provide a specific exception;
   if the callback returns non-zero without having raised one, the engine
   will synthesize a default InternalError("aborted by debugger").  If
   the callback raises an exception via JS_Throw* but returns 0, the
   engine still treats it as a request to abort.

   OP_debug opcodes are only emitted at statement boundaries when a debug
   trace handler is registered at parse time.  Therefore only code that
   is parsed (e.g. by JS_Eval / JS_Compile) AFTER JS_SetDebugTraceHandler
   has been called will be instrumented; previously compiled bytecode
   will not invoke the callback.  In practice, install the handler before
   evaluating any application code.

   The JIT and code compiled ahead of time leave functions parsed with a
   handler installed to the interpreter, which stops in them; all others run
   as fast as without a debugger.  A `debugger` statement stops in every
   function, whenever that was parsed or compiled.

   'filename' and 'funcname' are JSAtom values identifying the source file
   and enclosing function name.  They are valid only for the duration of
   the callback; call JS_DupAtom() if you need to retain them.  Either
   may be JS_ATOM_NULL (0) for anonymous functions or eval code.  Use
   JS_AtomToCString() / JS_AtomToString() to convert to a C string or
   JSValue when needed.  Accepting JSAtom avoids a heap allocation on
   every instrumented statement when the embedder only needs to compare
   against a known set of breakpoint locations. */
/* Flags passed to JSDebugTraceFunc.  Use bitwise-AND to test specific bits. */
#define JS_DEBUG_TRACE_DEBUGGER_STMT (1 << 0) /* triggered by `debugger;` statement */
#define JS_DEBUG_TRACE_SUSPEND (1 << 4) /* an `await` or `yield` comes next, whose value is there */
#define JS_DEBUG_TRACE_RETURN (1 << 2) /* the function is about to return */
#define JS_DEBUG_TRACE_CALL (1 << 3) /* a call comes next, whose arguments are evaluated */

typedef int JSDebugTraceFunc(JSContext *ctx,
                             JSAtom filename,
                             JSAtom funcname,
                             int line,
                             int col,
                             int flags,
                             void *opaque);

/* Set (or clear) the debug trace handler on a context.  Pass NULL to
   disable.  Works with any context, including those created with
   JS_NewContextRaw.  See JSDebugTraceFunc above for the parse-time
   instrumentation contract. */
/* Arm or disarm the statement trace hook. Installing a handler is what causes
   traps to be emitted at parse time and cannot be undone; this is the cheap
   switch for whether they do anything when executed. A freshly installed
   handler is armed. Disarmed, OP_debug falls through, except for a trap
   carrying JS_DEBUG_TRACE_DEBUGGER_STMT, which always reaches the handler.

   Arming may be called from any thread; disarming is JS thread only. Only
   this flag is thread-safe, not ctx as a whole. */
JS_EXTERN void JS_SetDebugTraceArmed(JSContext *ctx, bool armed);

JS_EXTERN void JS_SetDebugTraceHandler(JSContext *ctx,
                                       JSDebugTraceFunc *cb,
                                       void *opaque);

/* Called where a program throws, before anything is unwound: the functions below show the stack as it is there. `uncaught` says that no `catch` on
   the stack takes the exception; one that ends in a promise counts as uncaught, and what native code does with it is not known. The value is
   borrowed. The handler can run code; an exception it leaves behind is dropped, and the program goes on with its own.

   An exception is reported once on its way out, where it is first seen in JavaScript, and again when the program throws the same value again.
   Errors that no `catch` can take (interrupts, lack of memory) are not reported. It works for all code, whenever that was parsed or compiled, and
   costs nothing but where an exception is thrown. One handler for each context; NULL removes it. */
typedef void JSDebugExceptionFunc(JSContext *ctx, JSValueConst exception,
                                  int how, void *opaque);
#define JS_DEBUG_UNCAUGHT  1
#define JS_DEBUG_REJECTION 2
#define JS_DEBUG_TO_PROMISE 4 /* what is thrown rejects a promise: no `catch` of the callers takes it before */
JS_EXTERN void JS_SetDebugExceptionHandler(JSContext *ctx,
                                           JSDebugExceptionFunc *cb,
                                           void *opaque);
/* Called when an Error gets its stack, while the frames are still there. `line` and `col` are those of a mistake in a source that was not compiled,
   else 0. One handler for each context; NULL removes it. */
typedef void JSDebugErrorFunc(JSContext *ctx, JSValueConst error, int line, int col, void *opaque);
JS_EXTERN void JS_SetDebugErrorHandler(JSContext *ctx, JSDebugErrorFunc *cb, void *opaque);
/* Called when an exception is taken (JS_GetException) and nothing runs any more: what threw it is over as a whole. NULL removes the handler.
   A host that never takes the exception of a call that was ended keeps the ending alive: the next function that it calls itself ends too. */
typedef void JSDebugRunEndFunc(JSContext *ctx, void *opaque);
JS_EXTERN void JS_SetDebugRunEndHandler(JSRuntime *rt, JSDebugRunEndFunc *cb, void *opaque);

/* Debug API: Get local variables in stack frames */
typedef struct JSDebugLocalVar {
    const char *name;
    JSValue value;
    bool is_arg;
    bool is_closure;       /* true if captured from an enclosing scope */
    int scope_level;
} JSDebugLocalVar;

/* Between a call with `on` and one without, reading the frames of a deep stack one after the other costs the same for each: the engine
   goes on from the frame it gave last. The function that runs at the first call must not return before the last one; code that runs in
   between, as for an evaluation, is no problem. Calls can be nested. */
JS_EXTERN void JS_HoldDebugStack(JSContext *ctx, bool on);

/* Get the call stack depth (0 when no frames are active). */
JS_EXTERN int JS_GetStackDepth(JSContext *ctx);

/* Get local variables at a specific stack level (0 = current frame, 1 = caller, etc.).
   On success, *pvars receives an allocated array of JSDebugLocalVar entries
   that must be freed with JS_FreeLocalVariables(), and *pcount receives the
   entry count.  If no variables are available, *pvars is set to NULL and
   *pcount is set to 0.  Returns -1 on exception.

   The returned array contains arguments first, then locals, then any closure
   variables captured from enclosing scopes (with `is_closure = true`).
   A variable that has no value any more, or is kept in a register only, is
   `undefined`. The latter happens in functions that were parsed before a trace
   handler was installed. */
JS_EXTERN int JS_GetLocalVariablesAtLevel(JSContext *ctx, int level,
                                          JSDebugLocalVar **pvars,
                                          int *pcount);

/* Free local variables array returned by JS_GetLocalVariablesAtLevel */
JS_EXTERN void JS_FreeLocalVariables(JSContext *ctx, JSDebugLocalVar *vars, int count);

/* Set a local or closure variable in a stack frame by name.
   Returns 0 on success, -1 if the variable is not found, -2 if it is a const
   binding (read-only), or -3 on type/argument errors. A function that runs in
   compiled code goes on in the interpreter with the new value. What reads as
   `undefined` because it is not kept (see above) cannot be set (-1). */
JS_EXTERN int JS_SetVariableAtLevel(JSContext *ctx, int level,
                                    const char *name, JSValue value);

/* Evaluate an expression in the context of the given stack frame.
   The expression has access to the frame's local and closure variables.
   On success, returns the resulting JSValue.  On error, returns
   JS_EXCEPTION (the exception is set on `ctx`).

   This is a best-effort implementation: simple identifiers are resolved
   against the frame's bindings, and otherwise the expression is evaluated
   in a synthetic scope that surfaces the frame variables as globals on a
   transient object.  Modifications to those bindings are NOT propagated
   back to the underlying stack frame -- use JS_SetVariableAtLevel for
   that. */
JS_EXTERN JSValue JS_EvalInStackFrame(JSContext *ctx, int level,
                                      const char *input, size_t input_len,
                                      const char *filename);

/* Source location and function identity of one live stack frame. `filename`
   and `func_name` are borrowed atoms, valid only while the frame is alive;
   JS_DupAtom() to retain. `line`/`col` are -1 when unavailable. */
typedef struct JSDebugFrameInfo {
    JSAtom filename;   /* borrowed; JS_ATOM_NULL if unknown */
    JSAtom func_name;  /* borrowed; JS_ATOM_NULL for anonymous functions */
    int line;          /* 1-based, or -1 */
    int col;           /* 1-based, or -1 */
    bool is_native;    /* true for a C function frame */
    bool is_strict;    /* the function is in strict mode */
    JSContext *realm;  /* borrowed: the context of the function, which is the
                          one to evaluate in this frame with; NULL if native */
    uint32_t script_id; /* the script the function is part of (JSDebugScript), or 0 */
    int func_line, func_col; /* where the function starts, 1-based */
    int func_end_line, func_end_col; /* and its last `}`; 0 if not known */
    const void *activation; /* stands for this run of the function as long as it lasts, also while an async function or a generator waits; or NULL */
    bool is_awaited;   /* it was asked for with one of the two functions below: a later one at the same address was not */
} JSDebugFrameInfo;

/* Fill *info for the frame at `level` (0 = the innermost frame, 1 = its
   caller).  Returns 0 on success and -1 if `level` is out of range, in which
   case *info is zero-filled.  Never throws. */
JS_EXTERN int JS_GetFrameInfoAtLevel(JSContext *ctx, int level,
                                     JSDebugFrameInfo *info);
/* The async function or generator at `level`, to be known when it goes on: its `activation`, or NULL if it is neither. */
JS_EXTERN const void *JS_AwaitDebugActivation(JSContext *ctx, int level);
/* The async function that awaits what the one at `level` returns, as the `activation` of its frames; NULL: none does. */
JS_EXTERN const void *JS_GetDebugAwaiter(JSContext *ctx, int level);
/* Only while a JSDebugExceptionFunc runs, and before it runs code: the functions that the exception passes up to the one that takes it, that one
   too, or all. First those that run, from the innermost on, then those that wait for a promise that is rejected by it, without a line. -1 ends. */
JS_EXTERN int JS_GetDebugCatchPath(JSContext *ctx, int i, JSDebugFrameInfo *info);

/* Everything that is compiled has a number: a script, a module, the text given to eval() or to `new Function`, and a file of bytecode, from 1
   and never used again in the runtime. The handler hears of each, after it was compiled and before it runs, or that it cannot be compiled: the
   error is not thrown yet then. The pointers are borrowed. A line `//# sourceURL=NAME` in the text gives a script its name while a handler is
   set. One handler for the runtime; NULL removes it. */
typedef struct JSDebugScript {
    uint32_t id;
    JSContext *ctx;
    const char *source;     /* as it was given, in UTF-8; NULL for bytecode */
    size_t source_len;
    const char *filename;   /* the name errors show */
    bool named_by_source;   /* by a sourceURL */
    int line, col;          /* where the text starts in its file, 1-based */
    bool is_module, is_eval, failed;
    const char *given_name; /* `filename` as it was before a sourceURL */
    const uint8_t *wasm;    /* the bytes of a WebAssembly module, which has no source and no name; else NULL */
    size_t wasm_len;
    bool wasm_stops;        /* the program can stop in it: see JS_SetDebugWasm */
    uint32_t *known_as;     /* of a module: where the handler can put the id of an earlier one with the same bytes */
    bool older;             /* than the trace handler: the program cannot stop in it before JS_AddDebugStops() */
} JSDebugScript;
typedef void JSDebugScriptFunc(const JSDebugScript *script, void *opaque);
JS_EXTERN void JS_SetDebugScriptHandler(JSRuntime *rt, JSDebugScriptFunc *cb, void *opaque);
/* Called when a context is about to be freed, perhaps by a collection: it may not be used any more, and nothing of the engine may be called. */
typedef void JSDebugContextFunc(const JSContext *ctx, void *opaque);
JS_EXTERN void JS_SetDebugContextHandler(JSRuntime *rt, JSDebugContextFunc *cb, void *opaque);
/* For a debugger that can come at any time: from then on the runtime remembers its scripts, each with its whole text, which it shares with
   Function.prototype.toString. To be set before the first script; off by default. Scripts that no function is left of are forgotten when there are
   many, or when they are large. */
JS_EXTERN void JS_KeepScripts(JSRuntime *rt, bool on);
JS_EXTERN bool JS_KeepsScripts(JSRuntime *rt);
/* Tells of the scripts of the context that are remembered, in their order, and of its WebAssembly modules that no handler was told of. What was read
   from bytecode has no source. The handler must not compile anything. */
JS_EXTERN void JS_ListKeptScripts(JSContext *ctx, JSDebugScriptFunc *cb, void *opaque);
/* WebAssembly modules call the trace handler in front of each instruction from then on, and their functions are among the frames: line 1, and the
   offset of the instruction in the module plus one as the column. They are interpreted, as long as they are used. Those that are there already, if
   a JSDebugScriptFunc was told of them, change as soon as no function of any module runs. */
JS_EXTERN void JS_SetDebugWasm(JSRuntime *rt, bool on);
/* The column that the next text to be compiled starts at, 1-based. */
JS_EXTERN void JS_SetNextScriptColumn(JSRuntime *rt, int col);
/* A place in a script as stacks name it: where a sourceURL names the text, its lines count from its own start. */
JS_EXTERN void JS_GetDebugStackPlace(JSRuntime *rt, uint32_t script_id, int *line, int *col);

/* ---- profiles ----
   They work for all code: interpreted, compiled by the JIT, or compiled ahead of time. While none runs they cost nothing. Without
   JS_ENABLE_DEBUGGER they are not there, and the functions fail. Texts they return go with JS_FreeInspectText(). */
JS_EXTERN void JS_FreeInspectText(char *text);

/* Records where the program spends its time, with a sample of the stack about every `interval_us` microseconds (0: 1000). Returns the
   profile's number, or 0. More than one can run. */
JS_EXTERN uint32_t JS_StartCPUProfile(JSContext *ctx, uint32_t interval_us);
/* Ends it. The text is the JSON of a `.cpuprofile` file, the type Profile of the DevTools protocol; NULL: no such profile, or no memory. */
/* The oldest context that is left, for a caller that has none of its own to pass; NULL: there is none. */
JS_EXTERN JSContext *JS_GetFirstContext(JSRuntime *rt);
JS_EXTERN char *JS_StopCPUProfile(JSContext *ctx, uint32_t id, size_t *plen);

/* Records where the program allocates memory: a sample every `interval` bytes (0: 32768) with at most `depth` frames (0: 128). What is
   freed meanwhile is left out, unless the flags ask for it. The text is a SamplingHeapProfile of the DevTools protocol. */
#define JS_ALLOC_PROFILE_FREED     (1 << 0) /* also what was freed when nothing referred to it any more */
#define JS_ALLOC_PROFILE_COLLECTED (1 << 1) /* also what the collection of cycles freed */
JS_EXTERN bool JS_StartAllocationProfile(JSContext *ctx, size_t interval, int depth, int flags);
JS_EXTERN char *JS_GetAllocationProfile(JSContext *ctx, size_t *plen);
JS_EXTERN void JS_StopAllocationProfile(JSContext *ctx);

/* Writes everything the runtime keeps alive, and what keeps it, as the text of a `.heapsnapshot` file. It comes in pieces; `write` returns
   false to end it. Returns -1 if it was ended, without memory, or inside of another snapshot. */
typedef bool JSInspectWriteFunc(void *opaque, const char *text, size_t len);
typedef struct JSHeapSnapshotSink JSHeapSnapshotSink;
typedef struct JSHeapSnapshotOptions {
    void *opaque;
    bool numbers;           /* show the values of numbers */
    bool no_gc;             /* do not collect first */
    const char *(*context_name)(void *opaque, JSContext *ctx);  /* or NULL */
    void (*holds)(void *opaque, JSHeapSnapshotSink *sink);      /* or NULL: calls JS_HeapSnapshotHold() for what the embedder holds */
    /* Told of each object of a host class when its edges are written: it can describe the node and add edges to it. */
    void (*host_object)(void *opaque, JSHeapSnapshotSink *sink, JSValueConst object, uint32_t node);
} JSHeapSnapshotOptions;
JS_EXTERN int JS_WriteHeapSnapshot(JSRuntime *rt, const JSHeapSnapshotOptions *opt, JSInspectWriteFunc *write, void *opaque);
JS_EXTERN void JS_HeapSnapshotHold(JSHeapSnapshotSink *sink, JSValueConst v, const char *name);
/* The embedder's own objects, while `holds` or `host_object` runs. The first makes a node for one, the second gives that of an object of the program; 0: there is
   none. An edge from 0 comes from the embedder itself, and one without a name has a number. The last one changes a node: its name, unless that is
   NULL, `size` more bytes, and 1: it is attached, 2: detached. */
JS_EXTERN uint32_t JS_HeapSnapshotNode(JSHeapSnapshotSink *sink, const char *name, size_t size);
JS_EXTERN uint32_t JS_HeapSnapshotValue(JSHeapSnapshotSink *sink, JSValueConst v);
JS_EXTERN void JS_HeapSnapshotEdge(JSHeapSnapshotSink *sink, uint32_t from, uint32_t to, const char *name);
JS_EXTERN void JS_HeapSnapshotDescribe(JSHeapSnapshotSink *sink, uint32_t node, const char *name, size_t size, int detached);
/* The node of the script that a function or compiled code is from; 0: none. Its text is the edge "source". */
JS_EXTERN uint32_t JS_HeapSnapshotScript(JSHeapSnapshotSink *sink, JSValueConst code);
/* The number an object has in snapshots (0: it has none), and the object with a number: undefined if there is none. */
JS_EXTERN uint64_t JS_GetHeapObjectId(JSValueConst v);
JS_EXTERN JSValue JS_GetHeapObjectById(JSContext *ctx, uint64_t id);
/* An array of all objects with `proto` among their prototypes. */
JS_EXTERN JSValue JS_QueryObjects(JSContext *ctx, JSValueConst proto);

/* While the trace handler is called with JS_DEBUG_TRACE_RETURN: what the function returns, or JS_UNINITIALIZED if that is not known; and another
   value for it. The second is false where it cannot be changed; it takes the value. */
JS_EXTERN JSValue JS_GetDebugReturnValue(JSContext *ctx);
JS_EXTERN bool JS_SetDebugReturnValue(JSContext *ctx, JSValue value);

/* The places in a script where the program can stop, in the order of the text. There are some only in what was compiled while a trace handler was
   installed. Free the array with js_free(). Returns how many, or -1 for an exception. */
typedef struct JSDebugStop {
    int line, col;           /* from 1 */
    int kind;                /* JS_DEBUG_TRACE_*, 0 for a statement */
    int func_line, func_col; /* of the function it is in, as in JSDebugFrameInfo */
    bool first;              /* the first of those at this place to be reached */
    int func_end_line, func_end_col; /* the last `}` of the function; 0 if not known, as of a script */
    bool turn;               /* at the variable of a for-of or for-in loop: reached in each turn */
} JSDebugStop;
JS_EXTERN int JS_GetDebugStops(JSContext *ctx, uint32_t script, JSDebugStop **stops);
/* The functions of a script that is remembered (JS_KeepScripts), and that was compiled without a trace handler, get code with stops: it is
   compiled once more. One that runs gets it after its last frame is gone, one that waits goes on with the old code: both stop when they are called
   again. Gives what JS_GetDebugStops() gives, or -1 if there is no such script or it cannot be compiled. Nothing is thrown. With a trace handler
   set, and between two instructions of the program only. */
JS_EXTERN int JS_AddDebugStops(JSContext *ctx, uint32_t script, JSDebugStop **stops);
/* The other way: the functions of all remembered scripts of the context get code without stops, which the JIT can compile. Without a trace handler. */
JS_EXTERN void JS_DropDebugStops(JSContext *ctx);
/* Calls `cb` with the script of each function that is there, a script's own code included: often more than once with the same one. */
JS_EXTERN void JS_GetDebugLiveScripts(JSRuntime *rt, void (*cb)(uint32_t script, void *opaque), void *opaque);

/* What was run, of the functions compiled while a trace handler was there. Calls of functions are always counted. In mode 1 all counts start at
   zero, and those of functions that are freed are kept; in mode 2 the functions compiled from now on count their parts too: branches, loop
   bodies, and the code behind something that can leave. Mode 0 ends it. */
JS_EXTERN void JS_SetDebugCoverage(JSContext *ctx, int mode);
typedef struct JSDebugCoverage {
    uint32_t script;        /* JSDebugScript.id */
    JSAtom name;
    int start, end;         /* in UTF-16 units from the start of the script */
    uint32_t count;
    int nranges;            /* 0: the parts were not counted. The first is the function itself; those in it differ from what is around them */
    struct JSDebugCoverageRange { int start, end; uint32_t count; } *ranges;
} JSDebugCoverage;
#define JS_DEBUG_COVERAGE_RESET  (1 << 0) /* counts start again at zero */
#define JS_DEBUG_COVERAGE_BINARY (1 << 1) /* only 0 and 1 */
#define JS_DEBUG_COVERAGE_PARTS  (1 << 2) /* with the ranges */
/* The functions that ran and those directly in them, by script and position. Returns how many, or -1 without memory. */
JS_EXTERN int JS_GetDebugCoverage(JSContext *ctx, JSDebugCoverage **functions, int flags);
JS_EXTERN void JS_FreeDebugCoverage(JSContext *ctx, JSDebugCoverage *functions, int count);

/* What a name can mean at a frame, or in a function (level -1), from the inside out. `kind` is the protocol's word for it: "local", "closure",
   "block", "catch", "with", "eval", "module", "script" or "global". `object` has the variables as properties; that of "with" and "global" is
   the program's own object, the others are made for the answer. A closure has only the variables that it uses. */
typedef struct JSDebugScope {
    const char *kind;
    JSAtom name;             /* of the function that the scope is part of */
    JSValue object;
    int line, col, end_line, end_col; /* of its text; 0 if not known */
    uint32_t script;         /* that the text is part of: evaluated code is in the scopes of another one */
    enum { JS_DEBUG_SCOPE_EMPTY, JS_DEBUG_SCOPE_UNAVAILABLE, JS_DEBUG_SCOPE_AVAILABLE } variables; /* can any of its variables be read now? */
} JSDebugScope;
/* The `name` of the function at `level` if it has one that is a string, else what it was called in its text: a string, or undefined. */
JS_EXTERN JSValue JS_GetDebugFrameName(JSContext *ctx, int level);
/* Leaves the frame at `level` and those it called, and calls its function again with the arguments as they are now. For a debugger that has
   stopped the program: nothing happens before the handler returns, which has to throw something uncatchable. -1 if that is not possible: for a
   constructor, or if a generator or an async function is left. */
JS_EXTERN bool JS_CanRestartFrame(JSContext *ctx, int level);
JS_EXTERN int JS_RestartFrame(JSContext *ctx, int level);
/* A variable that has no value yet is an accessor of the scope's object, with a getter that this knows. */
JS_EXTERN bool JS_IsDebugUnavailable(JSValueConst getter);
JS_EXTERN int JS_GetDebugScopes(JSContext *ctx, int level, JSValueConst func, JSDebugScope **scopes);
JS_EXTERN void JS_FreeDebugScopes(JSContext *ctx, JSDebugScope *scopes, int count);
/* Sets the variable in scope number `scope` of them. 0, or as JS_SetVariableAtLevel(). */
JS_EXTERN int JS_SetDebugScopeVariable(JSContext *ctx, int level, JSValueConst func, int scope, const char *name, JSValue value);
/* JS_EvalInStackFrame() with only the scopes from number `scope` on. */
JS_EXTERN JSValue JS_EvalInDebugScope(JSContext *ctx, int level, int scope, const char *input, size_t input_len, const char *filename);
/* The number of the script that is compiled next. Returns the one that it would have had. For a debugger that compiles something of its own: such
   scripts have numbers from JS_DEBUG_OWN_SCRIPTS on, and JS_GetDebugStackPlace() knows nothing of them. */
#define JS_DEBUG_OWN_SCRIPTS 0x80000000u
JS_EXTERN uint32_t JS_SetNextScriptId(JSRuntime *rt, uint32_t id);
/* `this` of the frame; no script gets a number for it. */
JS_EXTERN JSValue JS_GetDebugThis(JSContext *ctx, int level);
/* The names that `let`, `const` and `class` declared at the top level: an array. */
JS_EXTERN JSValue JS_GetGlobalLexicalNames(JSContext *ctx);

/* The running program calls the handler soon after JS_RequestDebugInterrupt(), which any thread may call. If the handler returns true, the
   program ends with an error that it cannot catch. A program that does not run calls it when it runs next. */
typedef bool JSDebugInterruptFunc(JSContext *ctx, void *opaque);
JS_EXTERN void JS_SetDebugInterruptHandler(JSRuntime *rt, JSDebugInterruptFunc *cb, void *opaque);
JS_EXTERN void JS_RequestDebugInterrupt(JSRuntime *rt);
/* The same from the thread of the program, which looks at its next call or turn of a loop and not only now and then. Compiled loops of
   WebAssembly still count their turns. */
JS_EXTERN void JS_HurryDebugInterrupt(JSRuntime *rt);

/* ---- what an inspector shows of a value ----
   These read the engine's state and run no code of the program: no getter, no trap of a proxy. */
/* While `allowed` is false, code may change only the objects that it made itself, and call only the built-in functions that are known to change
   nothing. At anything else it ends with an error that it cannot catch. The call that allows it again returns true if that happened, the one that
   forbids it returns false if it could not begin. JS_ThrowSideEffect() throws the error that a debugger shows for it. The filter says which other
   native functions may be called: `native` is the address of the C function, if `func` was made from one, and `magic` its number. */
typedef bool JSDebugQuietFunc(JSContext *ctx, JSValueConst func, void *native, int magic, void *opaque);
JS_EXTERN bool JS_SetDebugSideEffects(JSRuntime *rt, bool allowed);
JS_EXTERN void JS_SetDebugQuietFilter(JSRuntime *rt, JSDebugQuietFunc *cb, void *opaque);
JS_EXTERN JSValue JS_ThrowSideEffect(JSContext *ctx);
/* What a module of the host adds to the language may be called then, too:
   - JS_QUIET_CODE: `func` is a program, or a function of it. All functions in there may change what they like, but only functions that belong to
     such a program may call them, and what is called through a native function or a conversion is checked as ever: a program that has to call
     what it was given does that with Reflect.apply.
   - JS_QUIET_CALL: the program may call this one too, which is one of those or a native function that changes nothing.
   - JS_QUIET_RECEIVER: the same, and it changes the object it is called on: that has to be a new one.
   - JS_QUIET_MAKE: a native function that makes something late, which stays. */
typedef enum JSQuietKind { JS_QUIET_CODE = 1, JS_QUIET_CALL, JS_QUIET_RECEIVER, JS_QUIET_MAKE } JSQuietKind;
JS_EXTERN void JS_SetQuietFunction(JSContext *ctx, JSValueConst func, JSQuietKind kind);
/* Up to the call with `false` a debugger evaluates something in which eval() and Function() work even if the host refuses them (JS_SetCodegenHook).
   The calls can be nested. */
JS_EXTERN void JS_SetDebugCodegen(JSRuntime *rt, bool on);

typedef enum JSDebugKind {
    JS_DEBUG_KIND_NONE,     /* none of these, or something that has a function to ask for it: JS_IsMap() ... */
    JS_DEBUG_KIND_ARGUMENTS, JS_DEBUG_KIND_WRAPPER, JS_DEBUG_KIND_STRING_OBJECT, JS_DEBUG_KIND_COLLECTION_ITERATOR, JS_DEBUG_KIND_GENERATOR,
    JS_DEBUG_KIND_GENERATOR_FUNCTION, JS_DEBUG_KIND_NAMESPACE, JS_DEBUG_KIND_DATAVIEW, JS_DEBUG_KIND_ARRAY_BUFFER
} JSDebugKind;
JS_EXTERN JSDebugKind JS_GetDebugKind(JSValueConst v);
/* The name of the function that made the object, as far as its prototypes say. */
JS_EXTERN JSValue JS_GetDebugClassName(JSContext *ctx, JSValueConst v);
/* The scopes and evaluations at a frame of WebAssembly have objects with the properties `type` and `value` for its values. The type of such a
   value, a string; undefined for all others. */
JS_EXTERN JSValue JS_GetDebugWasmType(JSContext *ctx, JSValueConst v);
JS_EXTERN JSValue JS_GetDebugFunctionText(JSContext *ctx, JSValueConst f);
JS_EXTERN JSValue JS_GetDebugDateText(JSContext *ctx, JSValueConst date);
JS_EXTERN JSValue JS_GetDebugDateISO(JSContext *ctx, JSValueConst date);
/* What the format specifier %d, %i, %f or %s of the console makes of a value. */
JS_EXTERN JSValue JS_ConvertDebugFormat(JSContext *ctx, JSValueConst v, char specifier);
JS_EXTERN JSValue JS_GetDebugRegExpText(JSContext *ctx, JSValueConst re); /* "/source/flags" */
JS_EXTERN bool JS_IsDebugBuiltin(JSValueConst f);
/* What a bound function calls in the end; any other value itself. It is held by `f`. */
JS_EXTERN JSValueConst JS_GetDebugTarget(JSValueConst f);
/* Where a function is written, or where a generator waits. 1-based. False: it is not from a script. */
JS_EXTERN bool JS_GetDebugLocation(JSContext *ctx, JSValueConst v, uint32_t *script, int *line, int *col);
/* Arrays: name, value, name, value ... The first: internal slots, such as "[[PromiseState]]". The second has four of each private member: name, kind (0:
   a field, 1: a method, 2: an accessor), the value or the getter, the setter. The third: the entries of
   a collection or of what is left for its iterator; with `pairs` each is a key and a value. undefined: it is no collection. */
JS_EXTERN JSValue JS_GetDebugInternals(JSContext *ctx, JSValueConst v);
JS_EXTERN JSValue JS_GetDebugPrivates(JSContext *ctx, JSValueConst v);
/* The callback is asked when the memory limit is reached. true: the limit is twice as high from now on, until JS_RestoreMemoryLimit(), so that the
   program can be stopped and looked at. It is called from inside an allocation and may do nothing with the engine but
   JS_RequestDebugInterrupt() and JS_SetDebugTraceArmed(). */
typedef bool JSDebugMemoryFunc(JSRuntime *rt, void *opaque);
JS_EXTERN void JS_SetDebugMemoryHandler(JSRuntime *rt, JSDebugMemoryFunc *cb, void *opaque);
/* The pause is over: the limit comes back, at once or when the program has freed some of its memory. */
JS_EXTERN void JS_RestoreMemoryLimit(JSRuntime *rt);
/* Until it is taken back, code that is compiled may use a private name that no class around it declares: `object.#name` then asks the object. */
JS_EXTERN void JS_SetDebugPrivateNames(JSRuntime *rt, bool allowed);
JS_EXTERN JSValue JS_GetDebugEntries(JSContext *ctx, JSValueConst v, bool *pairs);

/* The function that runs in the frame, or JS_UNDEFINED. */
JS_EXTERN JSValue JS_GetFrameFunctionAtLevel(JSContext *ctx, int level);

/* the following functions are used to select the intrinsic object to
   save memory */
JS_EXTERN JSContext *JS_NewContextRaw(JSRuntime *rt);
JS_EXTERN int JS_AddIntrinsicBaseObjects(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicDate(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicEval(JSContext *ctx);
JS_EXTERN void JS_AddIntrinsicRegExpCompiler(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicRegExp(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicJSON(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicProxy(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicMapSet(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicTypedArrays(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicPromise(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicBigInt(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicWeakRef(JSContext *ctx);
JS_EXTERN int JS_AddPerformance(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicDOMException(JSContext *ctx);
JS_EXTERN int JS_AddIntrinsicAToB(JSContext *ctx);
/* The function structuredClone. JS_NewContext adds it. */
JS_EXTERN int JS_AddIntrinsicStructuredClone(JSContext *ctx);
#if defined(QJS_WASM) && QJS_WASM
/* The object WebAssembly. JS_NewContext adds it. */
JS_EXTERN int JS_AddIntrinsicWebAssembly(JSContext *ctx);
#endif

/* for equality comparisons and sameness */
JS_EXTERN int JS_IsEqual(JSContext *ctx, JSValueConst op1, JSValueConst op2);
JS_EXTERN bool JS_IsStrictEqual(JSContext *ctx, JSValueConst op1, JSValueConst op2);
JS_EXTERN bool JS_IsSameValue(JSContext *ctx, JSValueConst op1, JSValueConst op2);
/* Similar to same-value equality, but +0 and -0 are considered equal. */
JS_EXTERN bool JS_IsSameValueZero(JSContext *ctx, JSValueConst op1, JSValueConst op2);

/* Only used for running 262 tests. TODO(saghul) add build time flag. */
JS_EXTERN JSValue js_string_codePointRange(JSContext *ctx, JSValueConst this_val,
                                           int argc, JSValueConst *argv);

JS_EXTERN void *js_calloc_rt(JSRuntime *rt, size_t count, size_t size);
JS_EXTERN void *js_malloc_rt(JSRuntime *rt, size_t size);
JS_EXTERN void js_free_rt(JSRuntime *rt, void *ptr);
JS_EXTERN void *js_realloc_rt(JSRuntime *rt, void *ptr, size_t size);
JS_EXTERN size_t js_malloc_usable_size_rt(JSRuntime *rt, const void *ptr);
JS_EXTERN void *js_mallocz_rt(JSRuntime *rt, size_t size);

JS_EXTERN void *js_calloc(JSContext *ctx, size_t count, size_t size);
JS_EXTERN void *js_malloc(JSContext *ctx, size_t size);
JS_EXTERN void js_free(JSContext *ctx, void *ptr);
JS_EXTERN void *js_realloc(JSContext *ctx, void *ptr, size_t size);
JS_EXTERN size_t js_malloc_usable_size(JSContext *ctx, const void *ptr);
JS_EXTERN void *js_mallocz(JSContext *ctx, size_t size);
JS_EXTERN char *js_strdup(JSContext *ctx, const char *str);
JS_EXTERN char *js_strndup(JSContext *ctx, const char *s, size_t n);

typedef struct JSMemoryUsage {
    int64_t malloc_size, malloc_limit, memory_used_size;
    int64_t malloc_count;
    int64_t memory_used_count;
    int64_t atom_count, atom_size;
    int64_t str_count, str_size;
    int64_t obj_count, obj_size;
    int64_t prop_count, prop_size;
    int64_t shape_count, shape_size;
    int64_t js_func_count, js_func_size, js_func_code_size;
    int64_t js_func_pc2line_count, js_func_pc2line_size;
    int64_t c_func_count, array_count;
    int64_t fast_array_count, fast_array_elements;
    int64_t binary_object_count, binary_object_size;
    /* The population the cycle collector walks (gc_obj_list), by type.
       `obj_count` counts only JSObjects, so it is a strict subset. */
    int64_t traced_count, notrace_count;
    int64_t traced_js_object, traced_fnbc, traced_shape, traced_var_ref,
            traced_async, traced_other;
} JSMemoryUsage;

JS_EXTERN void JS_ComputeMemoryUsage(JSRuntime *rt, JSMemoryUsage *s);
JS_EXTERN void JS_DumpMemoryUsage(FILE *fp, const JSMemoryUsage *s, JSRuntime *rt);

/* atom support */
#define JS_ATOM_NULL 0

JS_EXTERN JSAtom JS_NewAtomLen(JSContext *ctx, const char *str, size_t len);
JS_EXTERN JSAtom JS_NewAtom(JSContext *ctx, const char *str);
JS_EXTERN JSAtom JS_NewAtomUInt32(JSContext *ctx, uint32_t n);
JS_EXTERN JSAtom JS_DupAtom(JSContext *ctx, JSAtom v);
JS_EXTERN JSAtom JS_DupAtomRT(JSRuntime *rt, JSAtom v);
JS_EXTERN void JS_FreeAtom(JSContext *ctx, JSAtom v);
JS_EXTERN void JS_FreeAtomRT(JSRuntime *rt, JSAtom v);
#define JS_FreeAtoms(ctx, ...) JS_CALLX_(JS_FreeAtom, ctx, JS_COUNT_ARGS(__VA_ARGS__), __VA_ARGS__)
#define JS_FreeAtomsRT(rt, ...) JS_CALLX_(JS_FreeAtomRT, rt, JS_COUNT_ARGS(__VA_ARGS__), __VA_ARGS__)
JS_EXTERN JSValue JS_AtomToValue(JSContext *ctx, JSAtom atom);
JS_EXTERN JSValue JS_AtomToString(JSContext *ctx, JSAtom atom);
JS_EXTERN const char *JS_AtomToCStringLen(JSContext *ctx, size_t *plen, JSAtom atom);
static inline const char *JS_AtomToCString(JSContext *ctx, JSAtom atom)
{
    return JS_AtomToCStringLen(ctx, NULL, atom);
}
JS_EXTERN JSAtom JS_ValueToAtom(JSContext *ctx, JSValueConst val);

/* object class support */

typedef struct JSPropertyEnum {
    bool is_enumerable;
    JSAtom atom;
} JSPropertyEnum;

typedef struct JSPropertyDescriptor {
    int flags;
    JSValue value;
    JSValue getter;
    JSValue setter;
} JSPropertyDescriptor;

typedef struct JSClassExoticMethods {
    /* Return -1 if exception (can only happen in case of Proxy object),
       false if the property does not exists, true if it exists. If 1 is
       returned, the property descriptor 'desc' is filled if != NULL. */
    int (*get_own_property)(JSContext *ctx, JSPropertyDescriptor *desc,
                             JSValueConst obj, JSAtom prop);
    /* '*ptab' should hold the '*plen' property keys. Return 0 if OK,
       -1 if exception. The 'is_enumerable' field is ignored.
    */
    int (*get_own_property_names)(JSContext *ctx, JSPropertyEnum **ptab,
                                  uint32_t *plen, JSValueConst obj);
    /* return < 0 if exception, or true/false */
    int (*delete_property)(JSContext *ctx, JSValueConst obj, JSAtom prop);
    /* return < 0 if exception or true/false */
    int (*define_own_property)(JSContext *ctx, JSValueConst this_obj,
                               JSAtom prop, JSValueConst val,
                               JSValueConst getter, JSValueConst setter,
                               int flags);
    /* The following methods can be emulated with the previous ones,
       so they are usually not needed */
    /* return < 0 if exception or true/false */
    int (*has_property)(JSContext *ctx, JSValueConst obj, JSAtom atom);
    JSValue (*get_property)(JSContext *ctx, JSValueConst obj, JSAtom atom,
                            JSValueConst receiver);
    /* return < 0 if exception or true/false */
    int (*set_property)(JSContext *ctx, JSValueConst obj, JSAtom atom,
                        JSValueConst value, JSValueConst receiver, int flags);
} JSClassExoticMethods;

typedef void JSClassFinalizer(JSRuntime *rt, JSValueConst val);
typedef void JSClassGCMark(JSRuntime *rt, JSValueConst val,
                           JS_MarkFunc *mark_func);
#define JS_CALL_FLAG_CONSTRUCTOR (1 << 0)
typedef JSValue JSClassCall(JSContext *ctx, JSValueConst func_obj,
                            JSValueConst this_val, int argc,
                            JSValueConst *argv, int flags);

typedef struct JSClassDef {
    const char *class_name; /* pure ASCII only! */
    JSClassFinalizer *finalizer;
    JSClassGCMark *gc_mark;
    /* if call != NULL, the object is a function. If (flags &
       JS_CALL_FLAG_CONSTRUCTOR) != 0, the function is called as a
       constructor. In this case, 'this_val' is new.target. A
       constructor call only happens if the object constructor bit is
       set (see JS_SetConstructorBit()). */
    JSClassCall *call;
    /* XXX: suppress this indirection ? It is here only to save memory
       because only a few classes need these methods */
    JSClassExoticMethods *exotic;
} JSClassDef;

#define JS_EVAL_OPTIONS_VERSION 1

typedef struct JSEvalOptions {
  int version;
  int eval_flags;
  const char *filename;
  int line_num;
  // can add new fields in ABI-compatible manner by incrementing JS_EVAL_OPTIONS_VERSION
} JSEvalOptions;

#define JS_INVALID_CLASS_ID 0
JS_EXTERN JSClassID JS_NewClassID(JSRuntime *rt, JSClassID *pclass_id);
/* Returns the class ID if `v` is an object, otherwise returns JS_INVALID_CLASS_ID. */
JS_EXTERN JSClassID JS_GetClassID(JSValueConst v);
JS_EXTERN int JS_NewClass(JSRuntime *rt, JSClassID class_id, const JSClassDef *class_def);
JS_EXTERN bool JS_IsRegisteredClass(JSRuntime *rt, JSClassID class_id);
/* Returns the class name or JS_ATOM_NULL if `id` is not a registered class. Must be freed with JS_FreeAtom. */
JS_EXTERN JSAtom JS_GetClassName(JSRuntime *rt, JSClassID class_id);

/* value handling */

static inline JSValue JS_NewBool(JSContext *ctx, bool val)
{
    (void)&ctx;
    return JS_MKVAL(JS_TAG_BOOL, (val != 0));
}

static inline JSValue JS_NewInt32(JSContext *ctx, int32_t val)
{
    (void)&ctx;
    return JS_MKVAL(JS_TAG_INT, val);
}

static inline JSValue JS_NewFloat64(JSContext *ctx, double val)
{
    (void)&ctx;
    return __JS_NewFloat64(val);
}

static inline JSValue JS_NewCatchOffset(JSContext *ctx, int32_t val)
{
    (void)&ctx;
    return JS_MKVAL(JS_TAG_CATCH_OFFSET, val);
}

static inline JSValue JS_NewInt64(JSContext *ctx, int64_t val)
{
    JSValue v;
    if (val >= INT32_MIN && val <= INT32_MAX) {
        v = JS_NewInt32(ctx, (int32_t)val);
    } else {
        v = JS_NewFloat64(ctx, (double)val);
    }
    return v;
}

static inline JSValue JS_NewUint32(JSContext *ctx, uint32_t val)
{
    JSValue v;
    if (val <= INT32_MAX) {
        v = JS_NewInt32(ctx, (int32_t)val);
    } else {
        v = JS_NewFloat64(ctx, (double)val);
    }
    return v;
}

static inline JSValue JS_NewUint64(JSContext *ctx, uint64_t val)
{
    JSValue v;
    if (val <= INT32_MAX) {
        v = JS_NewInt32(ctx, (int32_t)val);
    } else {
        v = JS_NewFloat64(ctx, (double)val);
    }
    return v;
}

JS_EXTERN JSValue JS_NewNumber(JSContext *ctx, double d);
JS_EXTERN JSValue JS_NewBigInt64(JSContext *ctx, int64_t v);
JS_EXTERN JSValue JS_NewBigUint64(JSContext *ctx, uint64_t v);

static inline bool JS_IsNumber(JSValueConst v)
{
    int tag = JS_VALUE_GET_TAG(v);
    return tag == JS_TAG_INT || JS_TAG_IS_FLOAT64(tag);
}

static inline bool JS_IsBigInt(JSValueConst v)
{
    int tag = JS_VALUE_GET_TAG(v);
    return tag == JS_TAG_BIG_INT || tag == JS_TAG_SHORT_BIG_INT;
}

static inline bool JS_IsBool(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_BOOL;
}

static inline bool JS_IsNull(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_NULL;
}

static inline bool JS_IsUndefined(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_UNDEFINED;
}

static inline bool JS_IsException(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_EXCEPTION;
}

static inline bool JS_IsUninitialized(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_UNINITIALIZED;
}

static inline bool JS_IsString(JSValueConst v)
{
    int tag = JS_VALUE_GET_TAG(v);
    return tag == JS_TAG_STRING || tag == JS_TAG_STRING_ROPE;
}

static inline bool JS_IsSymbol(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_SYMBOL;
}

static inline bool JS_IsObject(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT;
}

static inline bool JS_IsModule(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_MODULE;
}

JS_EXTERN JSValue JS_Throw(JSContext *ctx, JSValue obj);
JS_EXTERN JSValue JS_GetException(JSContext *ctx);
JS_EXTERN bool JS_HasException(JSContext *ctx);
JS_EXTERN bool JS_IsError(JSValueConst val);
JS_EXTERN bool JS_IsUncatchableError(JSValueConst val);
#if defined(QJS_FAIL_ALLOC) && QJS_FAIL_ALLOC
/* Only in a build for tests/alloc-fail.c: the count of requests for memory starts again, and the one with the number `at` fails, with `all` every later one
   too. 0: none. js_alloc_failed is called where one fails. */
JS_EXTERN void JS_FailAlloc(JSRuntime *rt, uint64_t at, bool all);
JS_EXTERN uint64_t JS_CountAllocs(JSRuntime *rt);
JS_EXTERN extern void (*js_alloc_failed)(void);
#endif
JS_EXTERN void JS_SetUncatchableError(JSContext *ctx, JSValueConst val);
JS_EXTERN void JS_ClearUncatchableError(JSContext *ctx, JSValueConst val);
// Shorthand for:
//  JSValue exc = JS_GetException(ctx);
//  JS_ClearUncatchableError(ctx, exc);
//  JS_Throw(ctx, exc);
JS_EXTERN void JS_ResetUncatchableError(JSContext *ctx);
JS_EXTERN JSValue JS_NewError(JSContext *ctx);
// InternalError cannot be caught by JS code
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_NewInternalError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_NewPlainError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_NewRangeError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_NewReferenceError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_NewSyntaxError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_NewTypeError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
// InternalError cannot be caught by JS code
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_ThrowInternalError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_ThrowPlainError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_ThrowRangeError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_ThrowReferenceError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_ThrowSyntaxError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(2, 3) JS_ThrowTypeError(JSContext *ctx, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_PRINTF_FORMAT_ATTR(3, 4) JS_ThrowDOMException(JSContext *ctx, const char *name, JS_PRINTF_FORMAT const char *fmt, ...);
JS_EXTERN JSValue JS_ThrowOutOfMemory(JSContext *ctx);
JS_EXTERN void JS_FreeValue(JSContext *ctx, JSValue v);
JS_EXTERN void JS_FreeValueRT(JSRuntime *rt, JSValue v);
#define JS_FreeValues(ctx, ...) JS_CALLX_(JS_FreeValue, ctx, JS_COUNT_ARGS(__VA_ARGS__), __VA_ARGS__)
#define JS_FreeValuesRT(rt, ...) JS_CALLX_(JS_FreeValueRT, rt, JS_COUNT_ARGS(__VA_ARGS__), __VA_ARGS__)
JS_EXTERN JSValue JS_DupValue(JSContext *ctx, JSValueConst v);
JS_EXTERN JSValue JS_DupValueRT(JSRuntime *rt, JSValueConst v);
JS_EXTERN int JS_ToBool(JSContext *ctx, JSValueConst val); /* return -1 for JS_EXCEPTION */
static inline JSValue JS_ToBoolean(JSContext *ctx, JSValueConst val)
{
    return JS_NewBool(ctx, JS_ToBool(ctx, val));
}
JS_EXTERN JSValue JS_ToNumber(JSContext *ctx, JSValueConst val);
JS_EXTERN int JS_ToInt32(JSContext *ctx, int32_t *pres, JSValueConst val);
static inline int JS_ToUint32(JSContext *ctx, uint32_t *pres, JSValueConst val)
{
    return JS_ToInt32(ctx, (int32_t*)pres, val);
}
JS_EXTERN int JS_ToInt64(JSContext *ctx, int64_t *pres, JSValueConst val);
JS_EXTERN int JS_ToIndex(JSContext *ctx, uint64_t *plen, JSValueConst val);
JS_EXTERN int JS_ToFloat64(JSContext *ctx, double *pres, JSValueConst val);
/* return an exception if 'val' is a Number */
JS_EXTERN int JS_ToBigInt64(JSContext *ctx, int64_t *pres, JSValueConst val);
JS_EXTERN int JS_ToBigUint64(JSContext *ctx, uint64_t *pres, JSValueConst val);
/* same as JS_ToInt64() but allow BigInt */
JS_EXTERN int JS_ToInt64Ext(JSContext *ctx, int64_t *pres, JSValueConst val);

JS_EXTERN JSValue JS_NewStringLen(JSContext *ctx, const char *str1, size_t len1);
static inline JSValue JS_NewString(JSContext *ctx, const char *str) {
    return JS_NewStringLen(ctx, str, strlen(str));
}
// makes a copy of the input; does not check if the input is valid UTF-16,
// that is the responsibility of the caller
JS_EXTERN JSValue JS_NewStringUTF16(JSContext *ctx, const uint16_t *buf,
                                    size_t len);
/* Gives the text of a JS_NewStringExternal string back. It may run whenever a value is freed: it must not run JavaScript or free values. */
typedef void JSFreeStringDataFunc(JSRuntime *rt, void *opaque, const char *buf);
/* A string whose text stays where it is, in memory of the host: `len` characters of Latin-1, one byte each. No zero has to follow, and the
   text must not change until free_func is called (NULL: it stays forever). A short text is copied, and free_func called at once. With
   JS_EXCEPTION the text still belongs to the caller. */
JS_EXTERN JSValue JS_NewStringExternal(JSContext *ctx, const char *buf, size_t len, JSFreeStringDataFunc *free_func, void *opaque);
JS_EXTERN JSValue JS_NewAtomString(JSContext *ctx, const char *str);
JS_EXTERN JSValue JS_ToString(JSContext *ctx, JSValueConst val);
JS_EXTERN JSValue JS_ToPropertyKey(JSContext *ctx, JSValueConst val);
JS_EXTERN const char *JS_ToCStringLen2(JSContext *ctx, size_t *plen, JSValueConst val1, bool cesu8);
static inline const char *JS_ToCStringLen(JSContext *ctx, size_t *plen, JSValueConst val1)
{
    return JS_ToCStringLen2(ctx, plen, val1, 0);
}
static inline const char *JS_ToCString(JSContext *ctx, JSValueConst val1)
{
    return JS_ToCStringLen2(ctx, NULL, val1, 0);
}
// returns a utf-16 version of the string in native endianness; the
// string is not nul terminated and can contain unmatched surrogates
// |*plen| is in uint16s, not code points; a surrogate pair such as
// U+D834 U+DF06 has len=2; an unmatched surrogate has len=1
JS_EXTERN const uint16_t *JS_ToCStringLenUTF16(JSContext *ctx, size_t *plen,
                                               JSValueConst val1);
static inline const uint16_t *JS_ToCStringUTF16(JSContext *ctx,
                                                JSValueConst val1)
{
    return JS_ToCStringLenUTF16(ctx, NULL, val1);
}
JS_EXTERN void JS_FreeCString(JSContext *ctx, const char *ptr);
JS_EXTERN void JS_FreeCStringRT(JSRuntime *rt, const char *ptr);
JS_EXTERN void JS_FreeCStringUTF16(JSContext *ctx, const uint16_t *ptr);
JS_EXTERN void JS_FreeCStringRT_UTF16(JSRuntime *rt, const uint16_t *ptr);

JS_EXTERN JSValue JS_NewObjectProtoClass(JSContext *ctx, JSValueConst proto,
                                         JSClassID class_id);
JS_EXTERN JSValue JS_NewObjectClass(JSContext *ctx, JSClassID class_id);
JS_EXTERN JSValue JS_NewObjectProto(JSContext *ctx, JSValueConst proto);
JS_EXTERN JSValue JS_NewObject(JSContext *ctx);
// takes ownership of the values
JS_EXTERN JSValue JS_NewObjectFrom(JSContext *ctx, int count,
                                   const JSAtom *props,
                                   const JSValue *values);
// takes ownership of the values
JS_EXTERN JSValue JS_NewObjectFromStr(JSContext *ctx, int count,
                                      const char **props,
                                      const JSValue *values);
JS_EXTERN JSValue JS_ToObject(JSContext *ctx, JSValueConst val);
JS_EXTERN JSValue JS_ToObjectString(JSContext *ctx, JSValueConst val);

JS_EXTERN bool JS_IsFunction(JSContext* ctx, JSValueConst val);
JS_EXTERN bool JS_IsAsyncFunction(JSValueConst val);
JS_EXTERN bool JS_IsConstructor(JSContext* ctx, JSValueConst val);
JS_EXTERN bool JS_SetConstructorBit(JSContext *ctx, JSValueConst func_obj, bool val);

JS_EXTERN bool JS_IsRegExp(JSValueConst val);
JS_EXTERN bool JS_IsMap(JSValueConst val);
JS_EXTERN bool JS_IsSet(JSValueConst val);
JS_EXTERN bool JS_IsWeakRef(JSValueConst val);
JS_EXTERN bool JS_IsWeakSet(JSValueConst val);
JS_EXTERN bool JS_IsWeakMap(JSValueConst val);
JS_EXTERN bool JS_IsDataView(JSValueConst val);

JS_EXTERN JSValue JS_NewArray(JSContext *ctx);
// takes ownership of the values
JS_EXTERN JSValue JS_NewArrayFrom(JSContext *ctx, int count,
                                  const JSValue *values);
// reader beware: JS_IsArray used to "punch" through proxies and check
// if the target object is an array but it no longer does; use JS_IsProxy
// and JS_GetProxyTarget instead, and remember that the target itself can
// also be a proxy, ad infinitum
JS_EXTERN bool JS_IsArray(JSValueConst val);

JS_EXTERN bool JS_IsProxy(JSValueConst val);
JS_EXTERN JSValue JS_GetProxyTarget(JSContext *ctx, JSValueConst proxy);
JS_EXTERN JSValue JS_GetProxyHandler(JSContext *ctx, JSValueConst proxy);
JS_EXTERN JSValue JS_NewProxy(JSContext *ctx, JSValueConst target,
                              JSValueConst handler);

JS_EXTERN JSValue JS_NewDate(JSContext *ctx, double epoch_ms);
JS_EXTERN bool JS_IsDate(JSValueConst v);

JS_EXTERN JSValue JS_GetProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop);
JS_EXTERN JSValue JS_GetPropertyUint32(JSContext *ctx, JSValueConst this_obj,
                                       uint32_t idx);
JS_EXTERN JSValue JS_GetPropertyInt64(JSContext *ctx, JSValueConst this_obj,
                                      int64_t idx);
JS_EXTERN JSValue JS_GetPropertyStr(JSContext *ctx, JSValueConst this_obj,
                                    const char *prop);
JS_EXTERN JSValue JS_GetPropertyValue(JSContext *ctx, JSValueConst this_obj,
                                      JSValue prop);

JS_EXTERN int JS_SetProperty(JSContext *ctx, JSValueConst this_obj,
                             JSAtom prop, JSValue val);
JS_EXTERN int JS_SetPropertyUint32(JSContext *ctx, JSValueConst this_obj,
                                   uint32_t idx, JSValue val);
JS_EXTERN int JS_SetPropertyInt64(JSContext *ctx, JSValueConst this_obj,
                                  int64_t idx, JSValue val);
JS_EXTERN int JS_SetPropertyStr(JSContext *ctx, JSValueConst this_obj,
                                const char *prop, JSValue val);
// |flags| is a mix of JS_PROP_* values; when in doubt use JS_PROP_C_W_E
JS_EXTERN int JS_SetPropertyValue(JSContext *ctx, JSValueConst this_obj,
                                  JSValue prop, JSValue val, int flags);
JS_EXTERN int JS_HasProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop);
JS_EXTERN int JS_IsExtensible(JSContext *ctx, JSValueConst obj);
JS_EXTERN int JS_PreventExtensions(JSContext *ctx, JSValueConst obj);
JS_EXTERN int JS_DeleteProperty(JSContext *ctx, JSValueConst obj, JSAtom prop, int flags);
JS_EXTERN int JS_SetPrototype(JSContext *ctx, JSValueConst obj, JSValueConst proto_val);
JS_EXTERN JSValue JS_GetPrototype(JSContext *ctx, JSValueConst val);
JS_EXTERN int JS_GetLength(JSContext *ctx, JSValueConst obj, int64_t *pres);
JS_EXTERN int JS_SetLength(JSContext *ctx, JSValueConst obj, int64_t len);
JS_EXTERN int JS_SealObject(JSContext *ctx, JSValueConst obj);
JS_EXTERN int JS_FreezeObject(JSContext *ctx, JSValueConst obj);

#define JS_GPN_STRING_MASK  (1 << 0)
#define JS_GPN_SYMBOL_MASK  (1 << 1)
#define JS_GPN_PRIVATE_MASK (1 << 2)
/* only include the enumerable properties */
#define JS_GPN_ENUM_ONLY    (1 << 4)
/* set theJSPropertyEnum.is_enumerable field */
#define JS_GPN_SET_ENUM     (1 << 5)
/* leave array indices out, without looking at the elements of an array, typed array or String object */
#define JS_GPN_SKIP_INDEX   (1 << 6)

JS_EXTERN int JS_GetOwnPropertyNames(JSContext *ctx, JSPropertyEnum **ptab,
                                     uint32_t *plen, JSValueConst obj,
                                     int flags);
JS_EXTERN int JS_GetOwnProperty(JSContext *ctx, JSPropertyDescriptor *desc,
                                JSValueConst obj, JSAtom prop);
JS_EXTERN void JS_FreePropertyEnum(JSContext *ctx, JSPropertyEnum *tab,
                                   uint32_t len);

JS_EXTERN JSValue JS_Call(JSContext *ctx, JSValueConst func_obj,
                          JSValueConst this_obj, int argc, JSValueConst *argv);
JS_EXTERN JSValue JS_Invoke(JSContext *ctx, JSValueConst this_val, JSAtom atom,
                            int argc, JSValueConst *argv);
JS_EXTERN JSValue JS_CallConstructor(JSContext *ctx, JSValueConst func_obj,
                                     int argc, JSValueConst *argv);
JS_EXTERN JSValue JS_CallConstructor2(JSContext *ctx, JSValueConst func_obj,
                                      JSValueConst new_target,
                                      int argc, JSValueConst *argv);
/* Try to detect if the input is a module. Returns true if parsing the input
 * as a module produces no syntax errors. It's a naive approach that is not
 * wholly infallible: non-strict classic scripts may _parse_ okay as a module
 * but not _execute_ as one (different runtime semantics.) Use with caution.
 * |input| can be either ASCII or UTF-8 encoded source code.
 * Returns false if QuickJS was built with -DQJS_DISABLE_PARSER.
 */
JS_EXTERN bool JS_DetectModule(const char *input, size_t input_len);
/* 'input' must be zero terminated i.e. input[input_len] = '\0'. */
JS_EXTERN JSValue JS_Eval(JSContext *ctx, const char *input, size_t input_len,
                          const char *filename, int eval_flags);
typedef void JSFreeBytecodeFunc(JSRuntime *rt, void *opaque, const uint8_t *buf);
/* As JS_Eval, but the functions keep `input` itself and not a copy of their text: it has to stay as it is until `free_func` is called with it.
   That is when the last function of the source is gone, at the latest in JS_FreeRuntime(), or before this returns. */
JS_EXTERN JSValue JS_EvalOwned(JSContext *ctx, const char *input, size_t input_len, const char *filename, int eval_flags,
                               JSFreeBytecodeFunc *free_func, void *opaque);
JS_EXTERN JSValue JS_Eval2(JSContext *ctx, const char *input, size_t input_len,
                           JSEvalOptions *options);
JS_EXTERN JSValue JS_EvalThis(JSContext *ctx, JSValueConst this_obj,
                              const char *input, size_t input_len,
                              const char *filename, int eval_flags);
JS_EXTERN JSValue JS_EvalThis2(JSContext *ctx, JSValueConst this_obj,
                              const char *input, size_t input_len,
                              JSEvalOptions *options);
JS_EXTERN JSValue JS_GetGlobalObject(JSContext *ctx);
JS_EXTERN int JS_IsInstanceOf(JSContext *ctx, JSValueConst val, JSValueConst obj);
JS_EXTERN int JS_DefineProperty(JSContext *ctx, JSValueConst this_obj,
                                JSAtom prop, JSValueConst val,
                                JSValueConst getter, JSValueConst setter,
                                int flags);
JS_EXTERN int JS_DefinePropertyValue(JSContext *ctx, JSValueConst this_obj,
                                     JSAtom prop, JSValue val, int flags);
JS_EXTERN int JS_DefinePropertyValueUint32(JSContext *ctx, JSValueConst this_obj,
                                           uint32_t idx, JSValue val, int flags);
JS_EXTERN int JS_DefinePropertyValueStr(JSContext *ctx, JSValueConst this_obj,
                                        const char *prop, JSValue val, int flags);
JS_EXTERN int JS_DefinePropertyGetSet(JSContext *ctx, JSValueConst this_obj,
                                      JSAtom prop, JSValue getter, JSValue setter,
                                      int flags);
/* Only supported for custom classes, returns 0 on success < 0 otherwise. */
JS_EXTERN int JS_SetOpaque(JSValueConst obj, void *opaque);
JS_EXTERN void *JS_GetOpaque(JSValueConst obj, JSClassID class_id);
JS_EXTERN void *JS_GetOpaque2(JSContext *ctx, JSValueConst obj, JSClassID class_id);
JS_EXTERN void *JS_GetAnyOpaque(JSValueConst obj, JSClassID *class_id);

/* 'buf' must be zero terminated i.e. buf[buf_len] = '\0'. */
JS_EXTERN JSValue JS_ParseJSON(JSContext *ctx, const char *buf, size_t buf_len,
                               const char *filename);
/* JSON.parse(text) for a string value: its text is read where it is.
   JS_PARSE_JSON_SHARE: a string value that is at least half of the text has no copy of it, it keeps the text. A memory target does this too. */
#define JS_PARSE_JSON_SHARE (1 << 0)
JS_EXTERN JSValue JS_ParseJSONText(JSContext *ctx, JSValueConst text, int flags);
JS_EXTERN JSValue JS_JSONStringify(JSContext *ctx, JSValueConst obj,
                                   JSValueConst replacer, JSValueConst space0);

/* Manages the backing memory of an externally created ArrayBuffer.
   When 'size' is zero, 'ptr' must be freed and NULL returned. Otherwise the
   block must be resized to 'size' bytes and the new pointer returned, or NULL
   if that is not possible, indicating a memory error, in which case 'ptr' must
   stay valid and the ArrayBuffer keeps its current size. */
typedef void *JSReallocArrayBufferDataFunc(JSRuntime *rt, void *opaque,
                                           void *ptr, size_t size);
/* Creates an ArrayBuffer backed by 'buf'. Pass a zero 'max_len' for a regular,
   fixed length ArrayBuffer; a non-zero 'max_len' makes it resizable and is its
   maxByteLength. 'realloc_func' may be NULL if the memory must not be managed
   by quickjs at all; such an ArrayBuffer can neither be resized nor
   transferred to a different length. It is required for resizable
   ArrayBuffers, except for SharedArrayBuffers: those commit their maximum size
   upfront and therefore need 'buf' to be at least 'max_len' bytes big. */
JS_EXTERN JSValue JS_NewArrayBuffer(JSContext *ctx, uint8_t *buf, size_t len,
                                    size_t max_len,
                                    JSReallocArrayBufferDataFunc *realloc_func,
                                    void *opaque, bool is_shared);
JS_EXTERN JSValue JS_NewArrayBufferCopy(JSContext *ctx, const uint8_t *buf, size_t len);
JS_EXTERN void JS_DetachArrayBuffer(JSContext *ctx, JSValueConst obj);
JS_EXTERN uint8_t *JS_GetArrayBuffer(JSContext *ctx, size_t *psize, JSValueConst obj);
JS_EXTERN bool JS_IsArrayBuffer(JSValueConst obj);
// returns true or false if obj is an ArrayBuffer, -1 otherwise
JS_EXTERN int JS_IsImmutableArrayBuffer(JSValueConst obj);
// returns 0 if obj is an ArrayBuffer, -1 otherwise
JS_EXTERN int JS_SetImmutableArrayBuffer(JSValueConst obj, bool immutable);
JS_EXTERN uint8_t *JS_GetUint8Array(JSContext *ctx, size_t *psize, JSValueConst obj);

typedef enum JSTypedArrayEnum {
    JS_TYPED_ARRAY_UINT8C = 0,
    JS_TYPED_ARRAY_INT8,
    JS_TYPED_ARRAY_UINT8,
    JS_TYPED_ARRAY_INT16,
    JS_TYPED_ARRAY_UINT16,
    JS_TYPED_ARRAY_INT32,
    JS_TYPED_ARRAY_UINT32,
    JS_TYPED_ARRAY_BIG_INT64,
    JS_TYPED_ARRAY_BIG_UINT64,
    JS_TYPED_ARRAY_FLOAT16,
    JS_TYPED_ARRAY_FLOAT32,
    JS_TYPED_ARRAY_FLOAT64,
} JSTypedArrayEnum;

JS_EXTERN JSValue JS_NewTypedArray(JSContext *ctx, int argc, JSValueConst *argv,
                                   JSTypedArrayEnum array_type);
JS_EXTERN JSValue JS_GetTypedArrayBuffer(JSContext *ctx, JSValueConst obj,
                                         size_t *pbyte_offset,
                                         size_t *pbyte_length,
                                         size_t *pbytes_per_element);
JS_EXTERN JSValue JS_NewUint8Array(JSContext *ctx, uint8_t *buf, size_t len,
                                   JSReallocArrayBufferDataFunc *realloc_func,
                                   void *opaque, bool is_shared);
/* returns -1 if not a typed array otherwise return a JSTypedArrayEnum value */
JS_EXTERN int JS_GetTypedArrayType(JSValueConst obj);
JS_EXTERN JSValue JS_NewUint8ArrayCopy(JSContext *ctx, const uint8_t *buf, size_t len);
typedef struct {
    void *(*sab_alloc)(void *opaque, size_t size);
    void (*sab_free)(void *opaque, void *ptr);
    void (*sab_dup)(void *opaque, void *ptr);
    void *sab_opaque;
} JSSharedArrayBufferFunctions;
JS_EXTERN void JS_SetSharedArrayBufferFunctions(JSRuntime *rt, const JSSharedArrayBufferFunctions *sf);
/* What JSSABTab lists may also be the bytes of a shared WebAssembly.Memory, which sab_alloc did not make. These take and give back a reference to
   such a memory; false: `ptr` is no such one, and nothing was done. Any thread may call them. */
JS_EXTERN bool JS_DupWasmMemory(void *ptr);
JS_EXTERN bool JS_FreeWasmMemory(void *ptr);

typedef enum JSPromiseStateEnum {
    // argument to JS_PromiseState() was not in fact a promise
    JS_PROMISE_NOT_A_PROMISE = -1,
    JS_PROMISE_PENDING       =  0,
    JS_PROMISE_FULFILLED,
    JS_PROMISE_REJECTED,
} JSPromiseStateEnum;

JS_EXTERN JSValue JS_NewPromiseCapability(JSContext *ctx, JSValue *resolving_funcs);
JS_EXTERN JSValue JS_PromiseThen(JSContext *ctx, JSValueConst promise,
                                JSValueConst on_fulfilled,
                                JSValueConst on_rejected);
JS_EXTERN JSPromiseStateEnum JS_PromiseState(JSContext *ctx,
                                             JSValueConst promise);
JS_EXTERN JSValue JS_PromiseResult(JSContext *ctx, JSValueConst promise);
JS_EXTERN bool JS_IsPromise(JSValueConst val);
JS_EXTERN void JS_PromiseMarkAsHandled(JSContext *ctx, JSValueConst promise);
JS_EXTERN JSValue JS_NewSettledPromise(JSContext *ctx, bool is_reject, JSValueConst value);

// a symbol that is visible to JavaScript code
JS_EXTERN JSValue JS_NewSymbol(JSContext *ctx, const char *description, bool is_global);
/* A symbol that script cannot reach: property enumeration, including
   Object.getOwnPropertySymbols and JSON.stringify, skips keys of this kind.
   Intended for an embedder attaching its own data to an arbitrary object. */
JS_EXTERN JSValue JS_NewPrivateSymbol(JSContext *ctx, const char *description);

typedef enum JSPromiseHookType {
    JS_PROMISE_HOOK_INIT,     // emitted when a new promise is created
    JS_PROMISE_HOOK_BEFORE,   // runs right before promise.then is invoked
    JS_PROMISE_HOOK_AFTER,    // runs right after promise.then is invoked
    JS_PROMISE_HOOK_RESOLVE,  // not emitted for rejected promises
} JSPromiseHookType;

// parent_promise is only passed in when type == JS_PROMISE_HOOK_INIT and
// is then either a promise object or JS_UNDEFINED if the new promise does
// not have a parent promise; only promises created with promise.then have
// a parent promise
typedef void JSPromiseHook(JSContext *ctx, JSPromiseHookType type,
                           JSValueConst promise, JSValueConst parent_promise,
                           void *opaque);
JS_EXTERN void JS_SetPromiseHook(JSRuntime *rt, JSPromiseHook promise_hook,
                                 void *opaque);
/* One for a debugger, beside that of the host. It hears of rejected promises too,
   and of every reaction that runs (JS_PROMISE_HOOK_BEFORE, _AFTER): with the
   promise that then() gave, or that of the async function which goes on. */
JS_EXTERN void JS_SetDebugPromiseHook(JSRuntime *rt, JSPromiseHook promise_hook,
                                      void *opaque);

/* is_handled = true means that the rejection is handled */
typedef void JSHostPromiseRejectionTracker(JSContext *ctx, JSValueConst promise,
                                           JSValueConst reason,
                                           bool is_handled, void *opaque);
JS_EXTERN void JS_SetHostPromiseRejectionTracker(JSRuntime *rt, JSHostPromiseRejectionTracker *cb, void *opaque);

/* return != 0 if the JS code needs to be interrupted */
typedef int JSInterruptHandler(JSContext *ctx, void *opaque);
JS_EXTERN void JS_SetInterruptHandler(JSRuntime *rt, JSInterruptHandler *cb, void *opaque);
/* if can_block is true, Atomics.wait() can be used */
JS_EXTERN void JS_SetCanBlock(JSRuntime *rt, bool can_block);

/* Atomics.waitAsync. The engine has no event loop: a promise of it is settled only
   by JS_SettleAsyncWaits, which the host calls on the runtime's thread when it was
   woken and when the time of JS_NextAsyncWait has come. */

/* Called when something of the runtime is to be settled, by the thread that
   notified, which may be any one, also the runtime's own. Once, until the next
   JS_SettleAsyncWaits. A lock of the engine is held: it may only wake the loop, and
   not call the engine or wait for a thread that does. It is not called after
   JS_SetAsyncWaitWake with another function, or JS_FreeRuntime, has returned. What
   was notified before it was set is only told by JS_NextAsyncWait. */
/* `delay_ns` is 0 then. It is above 0 when a wait with a timeout has begun, on the
   runtime's thread and without the lock: the time until it ends. */
typedef void JSAsyncWaitWakeFunc(JSRuntime *rt, int64_t delay_ns, void *opaque);
JS_EXTERN void JS_SetAsyncWaitWake(JSRuntime *rt, JSAsyncWaitWakeFunc *func, void *opaque);
/* Settles the promises that were notified, in that order, and then those whose
   timeout is over. Runs no JS, but there can be jobs afterwards. Returns how many. */
JS_EXTERN int JS_SettleAsyncWaits(JSRuntime *rt);
/* The nanoseconds until JS_SettleAsyncWaits has something to do: 0: now;
   INT64_MAX: when one is notified, they have no timeout; -1: nothing waits. */
JS_EXTERN int64_t JS_NextAsyncWait(JSRuntime *rt);
/* set the [IsHTMLDDA] internal slot */
JS_EXTERN void JS_SetIsHTMLDDA(JSContext *ctx, JSValueConst obj);

typedef struct JSModuleDef JSModuleDef;

/* return the module specifier (allocated with js_malloc()) or NULL if
   exception */
typedef char *JSModuleNormalizeFunc(JSContext *ctx,
                                    const char *module_base_name,
                                    const char *module_name, void *opaque);
typedef char *JSModuleNormalizeFunc2(JSContext *ctx,
                                     const char *module_base_name,
                                     const char *module_name,
                                     JSValueConst attributes,
                                     void *opaque);
typedef JSModuleDef *JSModuleLoaderFunc(JSContext *ctx,
                                        const char *module_name, void *opaque);

// Dynamic module loading in detail:
//
// 1. JS code calls `import(url, {with: /*...*/})`
//
// 2. If there are import attributes, JSModuleCheckSupportedImportAttributes
//    runs synchronously (with the |opaque| passed to JS_SetModuleLoaderFunc2)
//
// 3. An unfulfilled promise is returned to the JS caller
//
// 4. A job is posted to the microtask queue that runs when something
//    calls JS_ExecutePendingJob or js_std_await
//
// 5. The JSDynamicImportFunc callback is called
//
// 6. You, the embedder, load the resource at your convenience and eventually
//    call JS_LoadModule(). Pass the result to JS_FinishDynamicImport().
//
// Step 6 means the non-dynamic module loader needs to be aware of resources
// loaded by the dynamic module loader. How to implement that is up to you.
//
// Ownership of |token| passes to JSDynamicImportFunc. If you need to hold
// on to |basename|, |filename| or |attributes|, strdup or JS_DupValue them.
//
// You must *always* call JS_FinishDynamicImport(), even on error, otherwise
// the resources associated with |token| leak.
typedef void JSDynamicImportFunc(JSContext *ctx, const char *basename,
                                 const char *filename, JSValue token,
                                 JSValueConst attributes, void *opaque);

/* module loader with import attributes support */
typedef JSModuleDef *JSModuleLoaderFunc2(JSContext *ctx,
                                         const char *module_name, void *opaque,
                                         JSValueConst attributes);

/* return -1 if exception, 0 if OK */
typedef int JSModuleCheckSupportedImportAttributes(JSContext *ctx, void *opaque,
                                                   JSValueConst attributes);

/* module_normalize = NULL is allowed and invokes the default module
   filename normalizer */
JS_EXTERN void JS_SetModuleLoaderFunc(JSRuntime *rt,
                                      JSModuleNormalizeFunc *module_normalize,
                                      JSModuleLoaderFunc *module_loader, void *opaque);

/* same as JS_SetModuleLoaderFunc but with import attributes support */
JS_EXTERN void JS_SetModuleLoaderFunc2(JSRuntime *rt,
                                       JSModuleNormalizeFunc *module_normalize,
                                       JSModuleLoaderFunc2 *module_loader,
                                       JSModuleCheckSupportedImportAttributes *module_check_attrs,
                                       void *opaque);

JS_EXTERN void JS_SetDynamicImportFunc(JSRuntime *rt, JSDynamicImportFunc *func,
                                       void *opaque);

/* Set an attributes-aware module normalizer. Call after JS_SetModuleLoaderFunc2. */
JS_EXTERN void JS_SetModuleNormalizeFunc2(JSRuntime *rt,
                                          JSModuleNormalizeFunc2 *module_normalize);

// pass promise=JS_EXCEPTION and exception=<something> if an exception
// occurred during module loading; pass exception=JS_UNDEFINED otherwise
JS_EXTERN int JS_FinishDynamicImport(JSContext *ctx, JSValue token,
                                     JSValue promise, JSValue exception);

/* return the import.meta object of a module */
JS_EXTERN JSValue JS_GetImportMeta(JSContext *ctx, JSModuleDef *m);
JS_EXTERN JSAtom JS_GetModuleName(JSContext *ctx, JSModuleDef *m);
JS_EXTERN JSValue JS_GetModuleNamespace(JSContext *ctx, JSModuleDef *m);

/* associate a JSValue to a C module */
JS_EXTERN int JS_SetModulePrivateValue(JSContext *ctx, JSModuleDef *m, JSValue val);
JS_EXTERN JSValue JS_GetModulePrivateValue(JSContext *ctx, JSModuleDef *m);

/* JS Job support */

typedef JSValue JSJobFunc(JSContext *ctx, int argc, JSValueConst *argv);
JS_EXTERN int JS_EnqueueJob(JSContext *ctx, JSJobFunc *job_func,
                            int argc, JSValueConst *argv);

JS_EXTERN bool JS_IsJobPending(JSRuntime *rt);
JS_EXTERN JSContext *JS_GetPendingJobContext(JSRuntime *rt);
JS_EXTERN int JS_ExecutePendingJob(JSRuntime *rt, JSContext **pctx);
/* The jobs that wait never run, as when the program is ended from outside. */
JS_EXTERN void JS_DropPendingJobs(JSRuntime *rt);

/* Structure to retrieve (de)serialized SharedArrayBuffer objects. */
typedef struct JSSABTab {
    uint8_t **tab;
    size_t len;
} JSSABTab;

/* Object Writer/Reader (currently only used to handle precompiled code) */
#define JS_WRITE_OBJ_BYTECODE  (1 << 0) /* allow function/module */
#define JS_WRITE_OBJ_BSWAP     (0)      /* byte swapped output (obsolete, handled transparently) */
#define JS_WRITE_OBJ_SAB       (1 << 2) /* allow SharedArrayBuffer */
#define JS_WRITE_OBJ_REFERENCE (1 << 3) /* allow object references to encode arbitrary object graph */
#define JS_WRITE_OBJ_STRIP_SOURCE  (1 << 4) /* do not write source code information */
#define JS_WRITE_OBJ_STRIP_DEBUG   (1 << 5) /* do not write debug information */
/* Write register bytecode in its packed form, about a third of the plain one's size. Has an effect only for a register-VM build, together with
   JS_WRITE_OBJ_BYTECODE and JS_WRITE_OBJ_STRIP_SOURCE and without references and SharedArrayBuffers. JS_ReadObject reads both forms. */
#define JS_WRITE_OBJ_PACK          (1 << 6)
/* Register VM: a function that was not called yet is written as a place in the source text, which the file has once, and is compiled at its first
   call by whoever reads the file. Takes JS_WRITE_OBJ_BYTECODE, the source and the debug information, no references, SharedArrayBuffers or
   JS_WRITE_OBJ_PACK; it is ignored otherwise. For code compiled with JS_EVAL_FLAG_COMPILE_ONLY and without JS_EVAL_FLAG_FOR_WRITE.

   This or JS_EVAL_FLAG_FOR_WRITE: with this one the file is ready three to seven times sooner and is smaller, which is right for a script that is
   compiled on another thread because it is wanted soon. With FOR_WRITE no function is left to compile where the script runs, which is right for a
   file that is kept and started often. Milliseconds to compile and write, size of the file, and milliseconds to read it (lazily, borrowed) and
   run the top level, on one x86-64 PC:
                   FOR_WRITE                  JS_WRITE_OBJ_WAITING       compiled and run in place
     react-dom      23 ms,  1.0 MB,  0.7 ms    6 ms, 0.7 MB,  0.8 ms       6 ms
     typescript    369 ms, 29.1 MB, 19 ms     99 ms, 11.2 MB, 20 ms       94 ms
     jsdom and d3  325 ms, 19.7 MB, 25 ms     44 ms,  4.8 MB, 69 ms      106 ms
   The last one calls 850 functions as it starts, and each is compiled then. */
#define JS_WRITE_OBJ_WAITING       (1 << 7)
JS_EXTERN uint8_t *JS_WriteObject(JSContext *ctx, size_t *psize, JSValueConst obj, int flags);
JS_EXTERN uint8_t *JS_WriteObject2(JSContext *ctx, size_t *psize, JSValueConst obj,
                                   int flags, JSSABTab *psab_tab);

/* WARNING: only enable JS_READ_OBJ_BYTECODE on input from a trusted
   writer. The bytecode format is not designed to resist a hostile
   producer; loading adversarial bytecode can lead to memory corruption. */
#define JS_READ_OBJ_BYTECODE  (1 << 0) /* allow function/module */
#define JS_READ_OBJ_ROM_DATA  (0)      /* avoid duplicating 'buf' data (obsolete, broken by ICs) */
/* WARNING: serialized SharedArrayBuffers carry a literal host pointer in
   the blob; only enable JS_READ_OBJ_SAB on input produced by a trusted
   writer in the same process (e.g. another Worker on the same runtime). */
#define JS_READ_OBJ_SAB       (1 << 2) /* allow SharedArrayBuffer */
#define JS_READ_OBJ_REFERENCE (1 << 3) /* allow object references */
/* Defer function-body deserialization, including local definitions, constant
   pools, bytecode, object-literal metadata and debug data, until first use.
   The atom table is also populated on demand. This moves work from startup to
   the first call of each deferred function. The payload is copied internally,
   so `buf` need not outlive the call. Requires JS_READ_OBJ_BYTECODE and is
   incompatible with JS_READ_OBJ_REFERENCE and JS_READ_OBJ_SAB. */
#define JS_READ_OBJ_LAZY      (1 << 4)
/* With JS_READ_OBJ_LAZY, point at the caller's buffer instead of copying it.
   The caller owns the bytes and must keep them alive and unmodified until every
   value and runtime created from the payload has been freed. That holds for a
   file of JS_WRITE_OBJ_WAITING as well: its functions are compiled from the text
   in the buffer, and have their text there afterwards too. Requires
   JS_READ_OBJ_LAZY; invalid combinations are rejected. */
#define JS_READ_OBJ_BORROW    (1 << 5)
JS_EXTERN JSValue JS_ReadObject(JSContext *ctx, const uint8_t *buf, size_t buf_len, int flags);
JS_EXTERN JSValue JS_ReadObject2(JSContext *ctx, const uint8_t *buf, size_t buf_len,
                                 int flags, JSSABTab *psab_tab);
/* As JS_ReadObject, but nothing is copied: `buf` has to stay as it is until `free_func` is called with it, also when reading fails. With
   JS_READ_OBJ_LAZY that is when no function is left that was not read yet, at the latest in JS_FreeRuntime(), otherwise before this returns.
   With JS_WRITE_OBJ_WAITING the source text is in `buf` too: it then also has to stay while a function has its text there, whether it was compiled
   or not. That can end sooner, as a few functions that are left of a large text get copies of theirs in a collection.
   A mapped file is read only where the program goes. */
JS_EXTERN JSValue JS_ReadObjectOwned(JSContext *ctx, const uint8_t *buf, size_t buf_len, int flags,
                                     JSFreeBytecodeFunc *free_func, void *opaque);
/* instantiate and evaluate a bytecode function. Only used when
   reading a script or module with JS_ReadObject() */
JS_EXTERN JSValue JS_EvalFunction(JSContext *ctx, JSValue fun_obj);
/* load the dependencies of the module 'obj'. Useful when JS_ReadObject()
   returns a module. */
JS_EXTERN int JS_ResolveModule(JSContext *ctx, JSValueConst obj);

/* only exported for os.Worker() */
JS_EXTERN JSAtom JS_GetScriptOrModuleName(JSContext *ctx, int n_stack_levels);
/* don't call this recursively */
JS_EXTERN JSValue JS_LoadModule(JSContext *ctx, const char *basename,
                                const char *filename, JSValueConst attributes);

/* C function definition */
typedef enum JSCFunctionEnum {  /* XXX: should rename for namespace isolation */
    JS_CFUNC_generic,
    JS_CFUNC_generic_magic,
    JS_CFUNC_constructor,
    JS_CFUNC_constructor_magic,
    JS_CFUNC_constructor_or_func,
    JS_CFUNC_constructor_or_func_magic,
    JS_CFUNC_f_f,
    JS_CFUNC_f_f_f,
    JS_CFUNC_getter,
    JS_CFUNC_setter,
    JS_CFUNC_getter_magic,
    JS_CFUNC_setter_magic,
    JS_CFUNC_iterator_next,
    JS_CFUNC_field, /* a getter that reads a field in memory: JS_FIELD_DEF and JS_NewFieldGetter make it */
} JSCFunctionEnum;

typedef union JSCFunctionType {
    JSCFunction *generic;
    JSValue (*generic_magic)(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic);
    JSCFunction *constructor;
    JSValue (*constructor_magic)(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, int magic);
    JSCFunction *constructor_or_func;
    double (*f_f)(double);
    double (*f_f_f)(double, double);
    JSValue (*getter)(JSContext *ctx, JSValueConst this_val);
    JSValue (*setter)(JSContext *ctx, JSValueConst this_val, JSValueConst val);
    JSValue (*getter_magic)(JSContext *ctx, JSValueConst this_val, int magic);
    JSValue (*setter_magic)(JSContext *ctx, JSValueConst this_val, JSValueConst val, int magic);
    JSValue (*iterator_next)(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv, int *pdone, int magic);
} JSCFunctionType;

JS_EXTERN JSValue JS_NewCFunction2(JSContext *ctx, JSCFunction *func,
                                   const char *name,
                                   int length, JSCFunctionEnum cproto, int magic);
JS_EXTERN JSValue JS_NewCFunction3(JSContext *ctx, JSCFunction *func,
                                   const char *name,
                                   int length, JSCFunctionEnum cproto, int magic,
                                   JSValueConst proto_val, int n_fields);
/* Where stacks are written as V8 does they leave this native function out, as V8 does with a function of its API. */
JS_EXTERN void JS_HideFromStacks(JSValueConst func);
JS_EXTERN JSValue JS_NewCFunctionData(JSContext *ctx, JSCFunctionData *func,
                                      int length, int magic, int data_len,
                                      JSValueConst *data);
JS_EXTERN JSValue JS_NewCFunctionData2(JSContext *ctx, JSCFunctionData *func,
                                       const char *name,
                                       int length, int magic, int data_len,
                                       JSValueConst *data);
typedef void JSCClosureFinalizerFunc(void*);
JS_EXTERN JSValue JS_NewCClosure(JSContext *ctx, JSCClosure *func,
                                 const char *name,
                                 JSCClosureFinalizerFunc *opaque_finalize,
                                 int length, int magic, void *opaque);

static inline JSValue JS_NewCFunction(JSContext *ctx, JSCFunction *func,
                                      const char *name, int length)
{
    return JS_NewCFunction2(ctx, func, name, length, JS_CFUNC_generic, 0);
}

static inline JSValue JS_NewCFunctionMagic(JSContext *ctx, JSCFunctionMagic *func,
                                           const char *name, int length,
                                           JSCFunctionEnum cproto, int magic)
{
    /* Used to squelch a -Wcast-function-type warning. */
    JSCFunctionType ft;
    ft.generic_magic = func;
    return JS_NewCFunction2(ctx, ft.generic, name, length, cproto, magic);
}
JS_EXTERN int JS_SetConstructor(JSContext *ctx, JSValueConst func_obj,
                                JSValueConst proto);

/* What a field in a C structure holds. All but JS_FIELD_BOOL, a byte that is not 0 for true, are read as a number. */
typedef enum JSFieldType {
    JS_FIELD_BOOL,
    JS_FIELD_INT8,
    JS_FIELD_UINT8,
    JS_FIELD_INT16,
    JS_FIELD_UINT16,
    JS_FIELD_INT32,
    JS_FIELD_UINT32,
    JS_FIELD_FLOAT32,
    JS_FIELD_FLOAT64,
} JSFieldType;

/* A getter that reads the field at `offset` (less than 65536) of what JS_GetOpaque2(ctx, this_val, class_id) gives. Compiled code reads the field
   itself, with no call, so the memory may be read whenever a property of the object is: the opaque pointer has to be good, or NULL, for as long as
   the object can be reached. Code that runs in a loop without calls may read a field once: only the thread of the runtime may change it. */
JS_EXTERN JSValue JS_NewFieldGetter(JSContext *ctx, const char *name, JSClassID class_id, size_t offset, JSFieldType type);

/* C property definition */

typedef struct JSCFunctionListEntry {
    const char *name;       /* pure ASCII or UTF-8 encoded */
    uint8_t prop_flags;
    uint8_t def_type;
    int16_t magic;
    union {
        struct {
            uint8_t length; /* XXX: should move outside union */
            uint8_t cproto; /* XXX: should move outside union */
            JSCFunctionType cfunc;
        } func;
        struct {
            JSCFunctionType get;
            JSCFunctionType set;
        } getset;
        struct {
            const JSClassID *class_id;
            JSCFunctionType set;
        } field;                /* the offset is in `magic` */
        struct {
            const char *name;
            int base;
        } alias;
        struct {
            const struct JSCFunctionListEntry *tab;
            int len;
        } prop_list;
        const char *str;    /* pure ASCII or UTF-8 encoded */
        int32_t i32;
        int64_t i64;
        uint64_t u64;
        double f64;
    } u;
} JSCFunctionListEntry;

#define JS_DEF_CFUNC          0
#define JS_DEF_CGETSET        1
#define JS_DEF_CGETSET_MAGIC  2
#define JS_DEF_PROP_STRING    3
#define JS_DEF_PROP_INT32     4
#define JS_DEF_PROP_INT64     5
#define JS_DEF_PROP_DOUBLE    6
#define JS_DEF_PROP_UNDEFINED 7
#define JS_DEF_OBJECT         8
#define JS_DEF_ALIAS          9
#define JS_DEF_PROP_SYMBOL   10
#define JS_DEF_PROP_BOOL     11
#define JS_DEF_FIELD         16 /* and the JSFieldType */

/* Note: c++ does not like nested designators */
#define JS_CFUNC_DEF(name, length, func1) { name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_CFUNC, 0, { .func = { length, JS_CFUNC_generic, { .generic = func1 } } } }
#define JS_CFUNC_DEF2(name, length, func1, prop_flags) { name, prop_flags, JS_DEF_CFUNC, 0, { .func = { length, JS_CFUNC_generic, { .generic = func1 } } } }
#define JS_CFUNC_MAGIC_DEF(name, length, func1, magic) { name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_CFUNC, magic, { .func = { length, JS_CFUNC_generic_magic, { .generic_magic = func1 } } } }
#define JS_CFUNC_SPECIAL_DEF(name, length, cproto, func1) { name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_CFUNC, 0, { .func = { length, JS_CFUNC_ ## cproto, { .cproto = func1 } } } }
/* A property that is a field of the C structure behind an object, like
       JS_FIELD_DEF("width", js_box_class_id, offsetof(Box, width), JS_FIELD_FLOAT64)
   js_box_class_id is the variable that JS_NewClassID filled; it is read when the list is used. See JS_NewFieldGetter for what the memory has to
   fulfil. The property is an accessor like that of JS_CGETSET_DEF; fsetter is a C function or NULL. The offset is less than 65536. */
#define JS_FIELD_DEF(name, class_id, offset, type) JS_FIELD_DEF2(name, class_id, offset, type, NULL)
#define JS_FIELD_DEF2(name, class_id, offset, type, fsetter) { name, JS_PROP_CONFIGURABLE, JS_DEF_FIELD + (type), (int16_t)((offset) + 0 * sizeof(char[(offset) < 65536 ? 1 : -1])), { .field = { &(class_id), { .setter = fsetter } } } }
#define JS_ITERATOR_NEXT_DEF(name, length, func1, magic) { name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_CFUNC, magic, { .func = { length, JS_CFUNC_iterator_next, { .iterator_next = func1 } } } }
#define JS_CGETSET_DEF(name, fgetter, fsetter) { name, JS_PROP_CONFIGURABLE, JS_DEF_CGETSET, 0, { .getset = { .get = { .getter = fgetter }, .set = { .setter = fsetter } } } }
#define JS_CGETSET_DEF2(name, fgetter, fsetter, prop_flags) { name, prop_flags, JS_DEF_CGETSET, 0, { .getset = { .get = { .getter = fgetter }, .set = { .setter = fsetter } } } }
#define JS_CGETSET_MAGIC_DEF(name, fgetter, fsetter, magic) { name, JS_PROP_CONFIGURABLE, JS_DEF_CGETSET_MAGIC, magic, { .getset = { .get = { .getter_magic = fgetter }, .set = { .setter_magic = fsetter } } } }
#define JS_CGETSET_MAGIC_DEF2(name, fgetter, fsetter, magic, prop_flags) { name, prop_flags, JS_DEF_CGETSET_MAGIC, magic, { .getset = { .get = { .getter_magic = fgetter }, .set = { .setter_magic = fsetter } } } }
#define JS_PROP_STRING_DEF(name, cstr, prop_flags) { name, prop_flags, JS_DEF_PROP_STRING, 0, { .str = cstr } }
#define JS_PROP_INT32_DEF(name, val, prop_flags) { name, prop_flags, JS_DEF_PROP_INT32, 0, { .i32 = val } }
#define JS_PROP_INT64_DEF(name, val, prop_flags) { name, prop_flags, JS_DEF_PROP_INT64, 0, { .i64 = val } }
#define JS_PROP_DOUBLE_DEF(name, val, prop_flags) { name, prop_flags, JS_DEF_PROP_DOUBLE, 0, { .f64 = val } }
#define JS_PROP_U2D_DEF(name, val, prop_flags) { name, prop_flags, JS_DEF_PROP_DOUBLE, 0, { .u64 = val } }
#define JS_PROP_UNDEFINED_DEF(name, prop_flags) { name, prop_flags, JS_DEF_PROP_UNDEFINED, 0, { .i32 = 0 } }
#define JS_PROP_SYMBOL_DEF(name, val, prop_flags) { name, prop_flags, JS_DEF_PROP_SYMBOL, 0, { .i32 = val } }
#define JS_PROP_BOOL_DEF(name, val, prop_flags) { name, prop_flags, JS_DEF_PROP_BOOL, 0, { .i32 = val } }
#define JS_OBJECT_DEF(name, tab, len, prop_flags) { name, prop_flags, JS_DEF_OBJECT, 0, { .prop_list = { tab, len } } }
#define JS_ALIAS_DEF(name, from) { name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_ALIAS, 0, { .alias = { from, -1 } } }
#define JS_ALIAS_BASE_DEF(name, from, base) { name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_ALIAS, 0, { .alias = { from, base } } }

JS_EXTERN int JS_SetPropertyFunctionList(JSContext *ctx, JSValueConst obj,
                                          const JSCFunctionListEntry *tab,
                                          int len);

/* C module definition */

typedef int JSModuleInitFunc(JSContext *ctx, JSModuleDef *m);

JS_EXTERN JSModuleDef *JS_NewCModule(JSContext *ctx, const char *name_str,
                                     JSModuleInitFunc *func);
/* can only be called before the module is instantiated */
JS_EXTERN int JS_AddModuleExport(JSContext *ctx, JSModuleDef *m, const char *name_str);
JS_EXTERN int JS_AddModuleExportList(JSContext *ctx, JSModuleDef *m,
                                      const JSCFunctionListEntry *tab, int len);
/* can only be called after the module is instantiated */
JS_EXTERN int JS_SetModuleExport(JSContext *ctx, JSModuleDef *m, const char *export_name,
                                 JSValue val);
JS_EXTERN int JS_SetModuleExportList(JSContext *ctx, JSModuleDef *m,
                                     const JSCFunctionListEntry *tab, int len);

/* Version */

#define QJS_VERSION_MAJOR 0
#define QJS_VERSION_MINOR 18
#define QJS_VERSION_PATCH 0
#define QJS_VERSION_SUFFIX ""

JS_EXTERN const char* JS_GetVersion(void);

/* Integration point for quickjs-libc.c, not for public use. */
JS_EXTERN uintptr_t js_std_cmd(int cmd, ...);

/* ---- fact groups (AOT-REDESIGN.md section 4) ----------------------------------------------------
   One group per watched object: its [[prototype]] (PROTO), the values of the listed own data properties, and with CLOSED no other
   own property. PENDING until `qjs_aot_fact_validate` finds the object matching; VALID until any mutator changes it; then BROKEN for good.
   `qjs_aot_fact_depend` ties a bit of a word the caller owns to the group: set while VALID, cleared on break. FRESH: a construct of the
   object (a constructor) while the group is still PENDING breaks it, because an instance made earlier has another prototype.
   Per runtime: a group belongs to the runtime of the context that made it. */
typedef struct JSAotFact JSAotFact;
#define QJS_AOT_FACT_PROTO  1u
#define QJS_AOT_FACT_CLOSED 2u
#define QJS_AOT_FACT_FRESH  4u
enum { QJS_AOT_FACT_PENDING = 0, QJS_AOT_FACT_VALID = 1, QJS_AOT_FACT_BROKEN = 2 };
JS_EXTERN JSAotFact *qjs_aot_fact_new(JSContext *ctx, JSValueConst obj, JSValueConst proto, uint32_t flags,
                            const JSAtom *atoms, int natoms);
JS_EXTERN int qjs_aot_fact_expect(JSContext *ctx, JSAotFact *g, JSAtom atom, JSValueConst val);
JS_EXTERN int qjs_aot_fact_expect_proto(JSContext *ctx, JSAotFact *g, JSValueConst proto);
JS_EXTERN int qjs_aot_fact_validate(JSContext *ctx, JSAotFact *g);
JS_EXTERN int qjs_aot_fact_state(const JSAotFact *g);
JS_EXTERN void qjs_aot_fact_depend(JSAotFact *g, uint32_t *word, uint32_t mask);
JS_EXTERN void qjs_aot_fact_break(JSContext *ctx, JSAotFact *g);
JS_EXTERN uint32_t qjs_aot_facts_breaks(JSRuntime *rt);
/* ---- the facts_valid word (AOT-FACTS-WORD.md) ------------------------------------------------------------------------------
   A compiled region owns ONE uint64_t `word` (a static of the unit, one per region instance). Each bit of it stands for "these facts
   hold": a bit is made a dependent of any number of groups (`qjs_aot_fact_depend64`) and of layouts (`qjs_aot_layout_depend`), is armed
   only by `qjs_aot_facts_commit` (which refuses unless every dependent is VALID / unbroken, so a bit is the AND of its dependents),
   and is CLEARED, never set, by any break of any dependent. Generated code tests `QJS_AOT_FACTS_OK(word, MASK)` (one load, one compare)
   at region entry, after the interrupt-poll slow path that ran a handler, and after every call with unknown effects, and leaves the
   fast body when it is false. A break only clears bits, synchronously, on the mutating thread; it never blocks, allocates or calls JS.
   The word must outlive its dependents: `qjs_aot_facts_undepend` before the storage goes away (the runtime clears every word it knows
   when it is freed). The word is plain memory: read it volatile, never cache it across a call. */
#define QJS_AOT_FACTS_OK(word_, mask_) ((*(volatile const uint64_t *)(word_) & (uint64_t)(mask_)) == (uint64_t)(mask_))
JS_EXTERN void qjs_aot_fact_depend64(JSAotFact *g, uint64_t *word, uint64_t mask);
/* layout kind: bit `mask` of `word` depends on contracted layout `layout_id` (1..63) staying unbroken: no add, delete, attribute change
   or prototype change on an instance, no instance turning into a prototype, no slot claim refused. 1: dependent registered; 0: the layout
   is already broken (the bits are cleared); -1: bad id or out of memory. */
JS_EXTERN int qjs_aot_layout_depend(JSContext *ctx, uint32_t layout_id, uint64_t *word, uint64_t mask);
/* Arm the bits of `mask`: 1 and the bits are set when every dependent registered on them (groups and layouts) is VALID / unbroken, else
   0 and no bit of `mask` is set. Call it again after a rebuild; it is cheap but not free (it scans the dependents). */
JS_EXTERN int qjs_aot_facts_commit(JSContext *ctx, uint64_t *word, uint64_t mask);
/* Forget every dependent registered on `word` (all its bits); the word is left as it is. */
JS_EXTERN void qjs_aot_facts_undepend(JSContext *ctx, uint64_t *word);
/* The broken layouts (bit k-1: layout k), the same data generated code reads through the runtime. */
JS_EXTERN uint64_t qjs_aot_layouts_broken(JSRuntime *rt);
/* METHOD kind: a group on `holder` whose own data property `atom` is the function `fn`, created VALID, or NULL when the property is
   absent, an accessor, another value, `fn` is not callable, or `digest` (16 bytes, may be NULL) is not the digest of the bytecode of `fn`. */
JS_EXTERN JSAotFact *qjs_aot_fact_method(JSContext *ctx, JSValueConst holder, JSAtom atom, JSValueConst fn, const uint8_t *digest);
JS_EXTERN JSAotFact *qjs_aot_fact_getter(JSContext *ctx, JSValueConst holder, JSAtom atom, JSValueConst fn, const uint8_t *digest);
/* PROTO-IDENTITY kind: a group on `obj` whose [[prototype]] stays `proto` (an object, or null), created VALID, or NULL if it is not now. */
JS_EXTERN JSAotFact *qjs_aot_fact_proto_is(JSContext *ctx, JSValueConst obj, JSValueConst proto);
/* ABSENT: while PENDING, the object must have no own property `atom` (adding it breaks the group). With the lookup of a method found
   further up the chain this is how a read through P to a method on Q is stated: absent(P, atom) + proto_is(P, Q) + method(Q, atom, fn). */
JS_EXTERN int qjs_aot_fact_absent(JSContext *ctx, JSAotFact *g, JSAtom atom);
/* A compiled unit serves one runtime at a time (the first to bind a function owns it; another binds nothing and interprets). These
   report the number of functions bound in `rt`, and the bundle tag the unit was generated for (0: none). */
JS_EXTERN uint32_t qjs_aot_runtime_bound(JSRuntime *rt);
JS_EXTERN uint64_t qjs_aot_runtime_bundle(JSRuntime *rt);

#ifdef __cplusplus
} /* extern "C" { */
#endif

#endif /* QUICKJS_H */
