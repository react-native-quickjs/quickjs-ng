/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

/*
 * The old encodings of WHATWG Encoding for modules/text-encoding, from the converters of the linked ICU. Only the flavor `compressed` has their
 * tables. UTF-8, UTF-16 and windows-1252 are not here: that module has them itself.
 */

#include <cstring>
#include <new>

#include "unicode/ucnv.h"
#include "unicode/ucnv_cb.h"
#include "unicode/ucnv_err.h"

#include "ICULoader.h"
#include "IntlModuleC.h"
#include "quickjs-text-encoding.h"

namespace {

struct Encoding {
  const char *name;      /* what TextDecoder.encoding says */
  const char *converter; /* ICU's name of it */
  const char *labels;    /* the names it is known by, each with a space behind it */
};

const Encoding kEncodings[] = {
    {"ibm866", "ibm-866_P100-1995", "866 cp866 csibm866 ibm866 "},
    {"iso-8859-2", "ibm-912_P100-1995",
     "csisolatin2 iso-8859-2 iso-ir-101 iso8859-2 iso88592 iso_8859-2 iso_8859-2:1987 l2 latin2 "},
    {"iso-8859-3", "ibm-913_P100-2000",
     "csisolatin3 iso-8859-3 iso-ir-109 iso8859-3 iso88593 iso_8859-3 iso_8859-3:1988 l3 latin3 "},
    {"iso-8859-4", "ibm-914_P100-1995",
     "csisolatin4 iso-8859-4 iso-ir-110 iso8859-4 iso88594 iso_8859-4 iso_8859-4:1988 l4 latin4 "},
    {"iso-8859-5", "ibm-915_P100-1995",
     "csisolatincyrillic cyrillic iso-8859-5 iso-ir-144 iso8859-5 iso88595 iso_8859-5 iso_8859-5:1988 "},
    {"iso-8859-6", "ibm-1089_P100-1995",
     "arabic asmo-708 csiso88596e csiso88596i csisolatinarabic ecma-114 iso-8859-6 iso-8859-6-e iso-8859-6-i iso-ir-127 iso8859-6 iso88596 "
     "iso_8859-6 iso_8859-6:1987 "},
    {"iso-8859-7", "ibm-9005_X110-2007",
     "csisolatingreek ecma-118 elot_928 greek greek8 iso-8859-7 iso-ir-126 iso8859-7 iso88597 iso_8859-7 iso_8859-7:1987 sun_eu_greek "},
    {"iso-8859-8", "ibm-5012_P100-1999",
     "csiso88598e csisolatinhebrew hebrew iso-8859-8 iso-8859-8-e iso-ir-138 iso8859-8 iso88598 iso_8859-8 iso_8859-8:1988 visual "},
    {"iso-8859-8-i", "ibm-5012_P100-1999", "csiso88598i iso-8859-8-i logical "},
    {"iso-8859-10", "iso-8859_10-1998", "csisolatin6 iso-8859-10 iso-ir-157 iso8859-10 iso885910 l6 latin6 "},
    {"iso-8859-13", "ibm-921_P100-1995", "iso-8859-13 iso8859-13 iso885913 "},
    {"iso-8859-14", "iso-8859_14-1998", "iso-8859-14 iso8859-14 iso885914 "},
    {"iso-8859-15", "ibm-923_P100-1998", "csisolatin9 iso-8859-15 iso8859-15 iso885915 iso_8859-15 l9 "},
    {"koi8-r", "ibm-878_P100-1996", "cskoi8r koi koi8 koi8-r koi8_r "},
    {"koi8-u", "ibm-1168_P100-2002", "koi8-ru koi8-u "},
    {"macintosh", "macos-0_2-10.2", "csmacintosh mac macintosh x-mac-roman "},
    {"windows-874", "windows-874-2000", "dos-874 iso-8859-11 iso8859-11 iso885911 tis-620 windows-874 "},
    {"windows-1250", "ibm-5346_P100-1998", "cp1250 windows-1250 x-cp1250 "},
    {"windows-1251", "ibm-5347_P100-1998", "cp1251 windows-1251 x-cp1251 "},
    {"windows-1253", "ibm-5349_P100-1998", "cp1253 windows-1253 x-cp1253 "},
    {"windows-1254", "ibm-5350_P100-1998",
     "cp1254 csisolatin5 iso-8859-9 iso-ir-148 iso8859-9 iso88599 iso_8859-9 iso_8859-9:1989 l5 latin5 windows-1254 x-cp1254 "},
    {"windows-1255", "ibm-9447_P100-2002", "cp1255 windows-1255 x-cp1255 "},
    {"windows-1256", "ibm-9448_X100-2005", "cp1256 windows-1256 x-cp1256 "},
    {"windows-1257", "ibm-9449_P100-2002", "cp1257 windows-1257 x-cp1257 "},
    {"windows-1258", "ibm-5354_P100-1998", "cp1258 windows-1258 x-cp1258 "},
    {"x-mac-cyrillic", "macos-7_3-10.2", "x-mac-cyrillic x-mac-ukrainian "},
    {"gbk", "gb18030-2022", "chinese csgb2312 csiso58gb231280 gb2312 gb_2312 gb_2312-80 gbk iso-ir-58 x-gbk "},
    {"gb18030", "gb18030-2022", "gb18030 "},
    {"big5", "ibm-1375_P100-2008", "big5 big5-hkscs cn-big5 csbig5 x-x-big5 "},
    {"euc-jp", "euc-jp-2007", "cseucpkdfmtjapanese euc-jp x-euc-jp "},
    {"iso-2022-jp", "ISO_2022,locale=ja,version=0", "csiso2022jp iso-2022-jp "},
    {"shift_jis", "ibm-943_P15A-2003",
     "csshiftjis ms932 ms_kanji shift-jis shift_jis sjis windows-31j x-sjis "},
    {"euc-kr", "windows-949-2000",
     "cseuckr csksc56011987 euc-kr iso-ir-149 korean ks_c_5601-1987 ks_c_5601-1989 ksc5601 ksc_5601 windows-949 "},
};

const Encoding *lookUp(const char *label) {
  const size_t n = strlen(label);
  if (n == 0 || strchr(label, ' ') != nullptr) return nullptr;
  for (const Encoding &e : kEncodings) {
    for (const char *p = e.labels; (p = strstr(p, label)) != nullptr; p += n) {
      if (p[n] == ' ' && (p == e.labels || p[-1] == ' ')) return &e;
    }
  }
  return nullptr;
}

/* ICU's own substitution writes U+001A for a single byte in some encodings; WHATWG wants U+FFFD for whatever is not valid. */
void U_CALLCONV replaceInvalid(
    const void *, UConverterToUnicodeArgs *args, const char *, int32_t,
    UConverterCallbackReason reason, UErrorCode *status) {
  if (reason > UCNV_IRREGULAR) return; /* the converter is reset, closed or copied */
  static const UChar replacement = 0xFFFD;
  *status = U_ZERO_ERROR;
  ucnv_cbToUWriteUChars(args, &replacement, 1, 0, status);
}

struct Decoder {
  UConverter *converter;
  bool fatal;
};

void *openDecoder(const char *label, const char **name) {
  const Encoding *e = lookUp(label);
  if (e == nullptr || qjs::intl::icu::load() == nullptr) return nullptr;
  UErrorCode status = U_ZERO_ERROR;
  UConverter *converter = ucnv_open(e->converter, &status);
  ucnv_setToUCallBack(
      converter, replaceInvalid, nullptr, nullptr, nullptr, &status);
  if (U_FAILURE(status)) return nullptr; /* the pack has no encodings */
  auto *d = new (std::nothrow) Decoder{converter, false};
  if (d == nullptr) {
    ucnv_close(converter);
    return nullptr;
  }
  *name = e->name;
  return d;
}

bool decode(
    void *decoder, const uint8_t *in, size_t len, bool fatal, bool last,
    void (*emit)(void *, const uint16_t *, size_t), void *to) {
  auto *d = static_cast<Decoder *>(decoder);
  UErrorCode status = U_ZERO_ERROR;
  if (fatal != d->fatal) {
    ucnv_setToUCallBack(
        d->converter,
        fatal ? UCNV_TO_U_CALLBACK_STOP : replaceInvalid,
        nullptr, nullptr, nullptr, &status);
    d->fatal = fatal;
  }
  const char *from = reinterpret_cast<const char *>(in);
  const char *end = from + len;
  for (;;) {
    UChar room[1024];
    UChar *put = room;
    status = U_ZERO_ERROR;
    ucnv_toUnicode(
        d->converter, &put, room + 1024, &from, end, nullptr, last, &status);
    if (put != room)
      emit(to, reinterpret_cast<const uint16_t *>(room),
           static_cast<size_t>(put - room));
    if (status != U_BUFFER_OVERFLOW_ERROR) break;
  }
  const bool ok = U_SUCCESS(status);
  if (last || !ok) ucnv_reset(d->converter);
  return ok;
}

void closeDecoder(void *decoder) {
  auto *d = static_cast<Decoder *>(decoder);
  ucnv_close(d->converter);
  delete d;
}

const QJSTextDecoders kDecoders = {openDecoder, decode, closeDecoder};

}  // namespace

extern "C" const QJSTextDecoders *qjs_intl_text_decoders(void) {
  return &kDecoders;
}
