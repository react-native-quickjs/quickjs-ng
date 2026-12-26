// The package of ICU data that pack.mjs writes, and what ucmndata.cpp of this directory can say about it.
#ifndef QJS_ICU_PACK_H
#define QJS_ICU_PACK_H

#include <stddef.h>

bool qjs_icu_is_pack(const void *data, size_t size);
// `item` without the name of the package: "de.res", "coll/de.res".
bool qjs_icu_has(const void *pack, const char *item);
// Bytes of the blocks unpacked until now.
size_t qjs_icu_unpacked_size();

#endif
