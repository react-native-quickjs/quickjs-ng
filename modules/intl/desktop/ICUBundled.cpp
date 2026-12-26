/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

/*
 * The function table of ICULoader.h, filled with an ICU that is linked into the program: the flavors `mini` and `compressed`. It takes the place of
 * ICULoader.cpp. ICULoader.h has its own declarations of ICU's types, so this file is the one that sees both sides.
 */

#include "ICULoader.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

/* ICU's headers rename its functions with macros (ucol_open becomes ucol_open_78_qjs), and with them the members of the table. So all uses of a
   member are here, before those headers. */
namespace qjs::intl::icu {
namespace {

Functions g_table;

/* `fn`: the functions in the order of the two lists. */
void fillTable(void *const *fn, int32_t (*count)(), const char *(*available)(int32_t), const char *(*defaultId)(), int major) {
#define QJS_ICU_FILL(name, ret, params) g_table.name = reinterpret_cast<decltype(g_table.name)>(*fn++);
  QJS_ICU_REQUIRED(QJS_ICU_FILL)
  QJS_ICU_OPTIONAL(QJS_ICU_FILL)
#undef QJS_ICU_FILL
  g_table.uloc_countAvailable = count;
  g_table.uloc_getAvailable = available;
  g_table.uloc_getDefault = defaultId;
  g_table.majorVersion = major;
}

}  // namespace
}  // namespace qjs::intl::icu

#include "unicode/ubrk.h"
#include "unicode/ucal.h"
#include "unicode/uclean.h"
#include "unicode/ucol.h"
#include "unicode/ucurr.h"
#include "unicode/udat.h"
#include "unicode/udata.h"
#include "unicode/udatpg.h"
#include "unicode/udisplaycontext.h"
#include "unicode/uenum.h"
#include "unicode/ufieldpositer.h"
#include "unicode/uldnames.h"
#include "unicode/ulistformatter.h"
#include "unicode/uloc.h"
#include "unicode/unum.h"
#include "unicode/unumberformatter.h"
#include "unicode/unumsys.h"
#include "unicode/ureldatefmt.h"
#include "unicode/ustring.h"
#include "unicode/uversion.h"

#include "IntlModuleC.h"
#include "icu-pack.h"

/* The pack that is linked in (icu/embed.S.in). ICU looks for its data under this name of its own. */
extern "C" const unsigned char qjs_intl_pack[];
extern "C" const unsigned int qjs_intl_pack_size;

namespace qjs::intl::icu {
namespace {

const void *g_pack;

/* Only what is in the pack: `mini` has a part of the languages that ICU's code knows. */
const std::vector<std::string> &locales() {
  static const std::vector<std::string> all = [] {
    std::vector<std::string> v;
    const int32_t n = ::uloc_countAvailable();
    for (int32_t i = 0; i < n; i++) {
      const char *id = ::uloc_getAvailable(i);
      if (qjs_icu_has(g_pack, (std::string(id) + ".res").c_str())) v.push_back(id);
    }
    return v;
  }();
  return all;
}
int32_t countAvailable() {
  return static_cast<int32_t>(locales().size());
}
const char *getAvailable(int32_t i) {
  return locales()[static_cast<size_t>(i)].c_str();
}

/* The user's language if the pack has it, or US English. */
const char *defaultLocale() {
  static const std::string id = [] {
    const char *d = ::uloc_getDefault();
    char language[ULOC_LANG_CAPACITY];
    ::UErrorCode status = ::U_ZERO_ERROR;
    ::uloc_getLanguage(d, language, sizeof(language), &status);
    const bool here = status <= ::U_ZERO_ERROR && language[0] != '\0' &&
                      qjs_icu_has(g_pack, (std::string(language) + ".res").c_str());
    return std::string(here ? d : "en_US");
  }();
  return id.c_str();
}

}  // namespace

bool setPack(const void *data, size_t size) {
  if (g_pack != nullptr || !qjs_icu_is_pack(data, size)) return false;
  g_pack = data;
  return true;
}

const Functions *load() {
  static const Functions *const table = []() -> const Functions * {
    if (g_pack == nullptr) g_pack = qjs_intl_pack_size != 0 ? qjs_intl_pack : nullptr;
    ::UErrorCode status = ::U_ZERO_ERROR;
    if (g_pack != nullptr) {
      ::udata_setFileAccess(UDATA_ONLY_PACKAGES, &status);
      ::udata_setCommonData(g_pack, &status);
    }
    if (g_pack == nullptr || status > ::U_ZERO_ERROR) {
      std::fprintf(stderr, "intl: the program has no language data; Intl uses its built-in en-US fallback\n");
      return nullptr;
    }
#define QJS_ICU_ADDRESS(name, ret, params) reinterpret_cast<void *>(&::name),
    static void *const functions[] = {QJS_ICU_REQUIRED(QJS_ICU_ADDRESS) QJS_ICU_OPTIONAL(QJS_ICU_ADDRESS)};
#undef QJS_ICU_ADDRESS
    fillTable(functions, countAvailable, getAvailable, defaultLocale, U_ICU_VERSION_MAJOR_NUM);
    return &g_table;
  }();
  return table;
}

}  // namespace qjs::intl::icu

extern "C" bool qjs_intl_set_data(const void *data, size_t size) {
  return qjs::intl::icu::setPack(data, size);
}

extern "C" size_t qjs_intl_unpacked_size(void) {
  return qjs_icu_unpacked_size();
}
