/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#ifndef QJS_INTL_MODULE_C_H
#define QJS_INTL_MODULE_C_H

/*
 * Intl for a program that has a JSContext.
 */

#include <stdbool.h>
#include <stddef.h>

struct JSContext;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Installs the lazy `globalThis.Intl` accessor into `ctx`.
 *
 * Call once per context, before any application JavaScript. Costs one accessor
 * property; the ECMA-402 implementation is not loaded until `Intl` is first
 * read. Safe to call with NULL (does nothing).
 */
void qjs_intl_install(struct JSContext *ctx);

/**
 * Where the languages come from, on a system that is neither Apple's nor
 * Android: the ICU of the system (`system`), or the one in the program (`mini`
 * and `compressed`). Call it once, before the first use of Intl. Without it,
 * or when there is no ICU, Intl speaks US English.
 */
void qjs_intl_install_desktop_platform(void);

/** The same when Intl is used for the first time: the program starts without
 *  opening ICU. */
void qjs_intl_install_desktop_platform_lazily(void);

/** The program changed its time zone, for example the variable TZ. */
void qjs_intl_time_zone_changed(void);

/**
 * The name of the local time zone at `ms` (from 1970) in US English, as in
 * "Central European Summer Time". The desktop platform only. 0 without ICU,
 * else the length of the UTF-8 text in `out`.
 */
size_t qjs_intl_time_zone_name(double ms, char *out, size_t size);

/**
 * `mini` and `compressed`: other language data than what is linked in, written
 * by icu/pack.mjs, for example a file with all languages for a program built
 * with a few. `data` stays with the caller and must live as long as the process,
 * at an address that is a multiple of 16. To be called before the first use of
 * Intl; false if it is too late or `data` is no such file.
 */
bool qjs_intl_set_data(const void *data, size_t size);

/** `mini` and `compressed`: how many bytes of language data are unpacked. */
size_t qjs_intl_unpacked_size(void);

/** `compressed`: the old text encodings, for qjs_text_encoding_set_decoders()
 *  of modules/text-encoding. */
struct QJSTextDecoders;
const struct QJSTextDecoders *qjs_intl_text_decoders(void);

/**
 * Writes the instrumentation counters to stdout, or does nothing when the
 * module was built without -DQJS_INTL_COUNTERS=1.
 *
 * `intl.sourceLoads` must be zero in a build that is said to load Intl from
 * bytecode: otherwise the compile step of the build did not run, and Intl was
 * compiled from its source.
 */
void qjs_intl_dump_counters(void);

/* The names these had in react-native-quickjs. */
#define rnqjs_intl_install qjs_intl_install
#define rnqjs_intl_install_desktop_platform qjs_intl_install_desktop_platform
#define rnqjs_intl_dump_counters qjs_intl_dump_counters

#ifdef __cplusplus
} /* extern "C" */

#include <cstdio>

namespace qjs::intl {

/** The same as qjs_intl_install, in the module's namespace. */
void installInto(JSContext *ctx);

#if defined(QJS_INTL_COUNTERS) && QJS_INTL_COUNTERS
/** Writes the instrumentation counters. */
void dumpCounters(std::FILE *out);
#endif

}  // namespace qjs::intl
#endif

#endif /* QJS_INTL_MODULE_C_H */
