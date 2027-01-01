/*
 * JIT for the register VM: build guards.
 *
 * QJS_JIT is off unless a build asks for it. An engine built without it contains no part of the JIT.
 */
#ifndef QUICKJS_JIT_H
#define QUICKJS_JIT_H

#ifndef QJS_JIT
#define QJS_JIT 0
#endif
/* Set only for the object file the template tool reads (see jit/tplgen.c). */
/* 1: only code compiled ahead of time is used, which is linked into the program (JSJITUnit in quickjs.h). The compiler is left out, and nothing is
   made executable at run time, so that such a build does where a JIT is not allowed. */
#ifndef QJS_JIT_AHEAD
#define QJS_JIT_AHEAD 0
#endif

#ifndef QJS_JIT_TPL
#define QJS_JIT_TPL 0
#endif
/* Verifiers, dumps and forced exits. */
#ifndef QJS_JIT_DEBUG
#define QJS_JIT_DEBUG 0
#endif

/* WebAssembly, whose code the JIT's back end makes; see quickjs-wasm.h. */
#ifndef QJS_WASM
#define QJS_WASM 0
#endif
/* 128-bit vectors in WebAssembly modules */
#ifndef QJS_WASM_SIMD
#define QJS_WASM_SIMD QJS_WASM
#endif
#if !QJS_WASM && QJS_WASM_SIMD
#undef QJS_WASM_SIMD                /* a build may define it with the rest of it switched off */
#define QJS_WASM_SIMD 0
#endif
/* Modules are compiled by the JIT, or all interpreted, as with QJS_JIT_AHEAD and no unit. For the second the engine needs no JIT, which would
   cost each JavaScript function some memory. */
#if QJS_WASM && !QJS_JIT && !QJS_JIT_AHEAD
#error "QJS_WASM needs QJS_JIT or QJS_JIT_AHEAD"
#endif
#if QJS_WASM && (!defined(QJS_REGVM) || !QJS_REGVM || !defined(QJS_NAN_BOXING64) || !QJS_NAN_BOXING64)
#error "QJS_WASM needs the register VM (QJS_REGVM) with one-word values (QJS_NAN_BOXING64)"
#endif

/* Properties of 4 bytes, see quickjs.c */
#ifndef QJS_FIELD4
#define QJS_FIELD4 0
#endif

/* Modules are only interpreted although there is a JIT, which then compiles JavaScript alone. What is kept of a module comes from the runtime's
   allocator as in a build without the compiler. */
#ifndef QJS_WASM_INTERPRET
#define QJS_WASM_INTERPRET QJS_JIT_AHEAD
#endif

#if QJS_JIT || QJS_WASM
#include <stddef.h>
/* Where memory comes from when the program gives it, see JSJITMemoryFunctions. */
typedef struct JSJitHost {
    void *opaque;
    void *(*reserve)(void *opaque, void *hint, size_t size, int code);
    void (*release)(void *opaque, void *base, size_t size, int code);
    void (*used)(void *opaque, size_t bytes);
    struct JSRuntime *rt;
    size_t in_use;
} JSJitHost;
#endif

/* The processor code is made for. It is the one this runs on, except in a tool that compiles for another one. */
#if defined(QJS_JIT_TARGET_ARM64) && QJS_JIT_TARGET_ARM64
#define JJ_X64 0
#define JJ_ARM64 1
#elif defined(QJS_JIT_TARGET_X64) && QJS_JIT_TARGET_X64
#define JJ_X64 1
#define JJ_ARM64 0
#else
#if defined(__x86_64__)
#define JJ_X64 1
#else
#define JJ_X64 0
#endif
#if defined(__aarch64__)
#define JJ_ARM64 1
#else
#define JJ_ARM64 0
#endif
#endif

/* Compiled code for x86-64 calls and is called as on Linux on every system, so that there is one kind of it. On Windows the C functions between which
   and compiled code calls go are marked with JJ_CC. */
#if defined(_WIN32) && JJ_X64
#define JJ_WIN 1
#define JJ_CC __attribute__((sysv_abi))
/* the address of a function that compiled code calls: one without the mark does not compile */
#define JJ_CALLED(f) _Generic((f), __typeof__(f) JJ_CC *: (const void *)(f))
#else
#define JJ_WIN 0
#define JJ_CC
#define JJ_CALLED(f) ((const void *)(f))
#endif

/* On Windows, C functions that everybody calls are called through jit_host_stub, which changes to the system's convention. QJS_JIT_TEST_HOST does the
   same elsewhere, and changes back again in front of the function: for tests. */
#ifndef QJS_JIT_TEST_HOST
#define QJS_JIT_TEST_HOST 0
#endif
#define JJ_HOST_STUB (JJ_WIN || (QJS_JIT_TEST_HOST && JJ_X64))

#if QJS_JIT
#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE && !QJS_JIT_AHEAD
#error "QJS_JIT: iOS apps cannot map executable memory. Build with QJS_JIT_AHEAD and code compiled ahead of time."
#endif
#endif
#if !defined(__x86_64__) && !defined(__aarch64__)
#error "QJS_JIT needs x86-64 or arm64"
#endif
#if defined(_WIN32) && !defined(__x86_64__)
#error "QJS_JIT: on Windows only for x86-64"
#endif
#if !defined(QJS_REGVM) || !QJS_REGVM || !defined(QJS_NAN_BOXING64) || !QJS_NAN_BOXING64
#error "QJS_JIT needs the register VM (QJS_REGVM) with one-word values (QJS_NAN_BOXING64)"
#endif
#if defined(QJS_DRC) && !QJS_DRC
#error "QJS_JIT needs QJS_DRC: compiled code borrows the values it holds"
#endif
#if !defined(QJS_AOT) || !QJS_AOT
#error "QJS_JIT needs the runtime helpers of QJS_AOT"
#endif
#endif /* QJS_JIT */

#endif /* QUICKJS_JIT_H */
