/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "quickjs-text-encoding.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <new>

namespace qjs::textencoding {

namespace {

constexpr uint32_t kReplacementChar = 0xFFFD;

/*
 * Number of UTF-8 bytes a UTF-16 sequence will occupy, following WHATWG
 * Encoding: an unpaired surrogate is not an error, it encodes as U+FFFD.
 *
 * Measured twice rather than encoding into a growable buffer: the sizing pass
 * is a branchy scan with no stores, and it lets the encode pass write into an
 * exactly-sized allocation with no bounds checks and no reallocation. On ASCII
 * — overwhelmingly the common case for JSON and app strings — the first pass
 * costs about as much as a strlen.
 */
size_t utf8Length(const uint16_t *units, size_t count) {
  size_t bytes = 0;
  for (size_t i = 0; i < count; i++) {
    uint32_t c = units[i];
    if (c < 0x80) {
      bytes += 1;
    } else if (c < 0x800) {
      bytes += 2;
    } else if (
        c >= 0xD800 && c <= 0xDBFF && i + 1 < count && units[i + 1] >= 0xDC00 &&
        units[i + 1] <= 0xDFFF) {
      // A well-formed surrogate pair is one astral code point: 4 bytes.
      bytes += 4;
      i++;
    } else {
      // Either a BMP character or a lone surrogate. A lone surrogate becomes
      // U+FFFD, which is itself 3 bytes, so both cases agree.
      bytes += 3;
    }
  }
  return bytes;
}

/// Encodes UTF-16 to UTF-8 into `out`, which must have room for utf8Length().
/// Returns the number of bytes written.
size_t utf8Encode(const uint16_t *units, size_t count, uint8_t *out) {
  uint8_t *p = out;
  for (size_t i = 0; i < count; i++) {
    uint32_t c = units[i];

    if (c < 0x80) {
      *p++ = static_cast<uint8_t>(c);
      continue;
    }

    if (c >= 0xD800 && c <= 0xDBFF) {
      if (i + 1 < count && units[i + 1] >= 0xDC00 && units[i + 1] <= 0xDFFF) {
        c = 0x10000 + ((c - 0xD800) << 10) + (units[i + 1] - 0xDC00);
        i++;
      } else {
        c = kReplacementChar;  // unpaired high surrogate
      }
    } else if (c >= 0xDC00 && c <= 0xDFFF) {
      c = kReplacementChar;  // unpaired low surrogate
    }

    if (c < 0x800) {
      *p++ = static_cast<uint8_t>(0xC0 | (c >> 6));
      *p++ = static_cast<uint8_t>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      *p++ = static_cast<uint8_t>(0xE0 | (c >> 12));
      *p++ = static_cast<uint8_t>(0x80 | ((c >> 6) & 0x3F));
      *p++ = static_cast<uint8_t>(0x80 | (c & 0x3F));
    } else {
      *p++ = static_cast<uint8_t>(0xF0 | (c >> 18));
      *p++ = static_cast<uint8_t>(0x80 | ((c >> 12) & 0x3F));
      *p++ = static_cast<uint8_t>(0x80 | ((c >> 6) & 0x3F));
      *p++ = static_cast<uint8_t>(0x80 | (c & 0x3F));
    }
  }
  return static_cast<size_t>(p - out);
}

/*
 * Encodes into a caller-provided buffer, reporting how much of the input was
 * consumed and how much was written. Stops on a character boundary: a
 * destination with no room for the next character consumes nothing rather than
 * writing a partial sequence, which is what encodeInto is specified to do.
 */
void utf8EncodeInto(
    const uint16_t *units, size_t count, uint8_t *out, size_t outLen,
    size_t &read, size_t &written) {
  read = 0;
  written = 0;

  for (size_t i = 0; i < count; i++) {
    uint32_t c = units[i];
    size_t consumedUnits = 1;

    if (c >= 0xD800 && c <= 0xDBFF) {
      if (i + 1 < count && units[i + 1] >= 0xDC00 && units[i + 1] <= 0xDFFF) {
        c = 0x10000 + ((c - 0xD800) << 10) + (units[i + 1] - 0xDC00);
        consumedUnits = 2;
      } else {
        c = kReplacementChar;
      }
    } else if (c >= 0xDC00 && c <= 0xDFFF) {
      c = kReplacementChar;
    }

    const size_t width = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (written + width > outLen) {
      break;
    }

    if (c < 0x80) {
      out[written] = static_cast<uint8_t>(c);
    } else if (c < 0x800) {
      out[written] = static_cast<uint8_t>(0xC0 | (c >> 6));
      out[written + 1] = static_cast<uint8_t>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      out[written] = static_cast<uint8_t>(0xE0 | (c >> 12));
      out[written + 1] = static_cast<uint8_t>(0x80 | ((c >> 6) & 0x3F));
      out[written + 2] = static_cast<uint8_t>(0x80 | (c & 0x3F));
    } else {
      out[written] = static_cast<uint8_t>(0xF0 | (c >> 18));
      out[written + 1] = static_cast<uint8_t>(0x80 | ((c >> 12) & 0x3F));
      out[written + 2] = static_cast<uint8_t>(0x80 | ((c >> 6) & 0x3F));
      out[written + 3] = static_cast<uint8_t>(0x80 | (c & 0x3F));
    }

    written += width;
    read += consumedUnits;
    i += consumedUnits - 1;
  }
}

/*
 * Decodes UTF-8 to UTF-16 with the error handling of WHATWG Encoding: every maximal part of an ill-formed sequence that could begin a character
 * gives one U+FFFD. What the second byte may be depends on the first: that is what keeps out overlong forms, surrogates and everything above
 * U+10FFFF, and it decides where the next character begins.
 *
 * An incomplete character at the end is left alone if `more` input can follow: *used says how many bytes were decoded.
 *
 * False: `fatal`, and the input is ill-formed.
 */
bool utf8Decode(
    const uint8_t *in, size_t len, bool fatal, bool more, std::u16string &out,
    size_t *used) {
  size_t i = 0;
  out.reserve(len);

  while (i < len) {
    const uint8_t b0 = in[i];

    if (b0 < 0x80) {
      out.push_back(static_cast<char16_t>(b0));
      i++;
      continue;
    }

    int extra = 0;
    uint32_t cp = 0;
    uint8_t low = 0x80, high = 0xBF; /* of the second byte */
    if (b0 >= 0xC2 && b0 <= 0xDF) {
      extra = 1;
      cp = b0 & 0x1F;
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
      extra = 2;
      cp = b0 & 0x0F;
      if (b0 == 0xE0) low = 0xA0;
      if (b0 == 0xED) high = 0x9F;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
      extra = 3;
      cp = b0 & 0x07;
      if (b0 == 0xF0) low = 0x90;
      if (b0 == 0xF4) high = 0x8F;
    }

    int k = 0;
    while (k < extra && i + 1 + k < len && in[i + 1 + k] >= low &&
           in[i + 1 + k] <= high) {
      cp = (cp << 6) | (in[i + 1 + k] & 0x3F);
      low = 0x80;
      high = 0xBF;
      k++;
    }
    if (extra != 0 && k < extra && i + 1 + k == len && more) break;
    if (extra == 0 || k < extra) {
      if (fatal) return false;
      out.push_back(static_cast<char16_t>(kReplacementChar));
      i += 1 + static_cast<size_t>(k);
      continue;
    }

    if (cp < 0x10000) {
      out.push_back(static_cast<char16_t>(cp));
    } else {
      cp -= 0x10000;
      out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
      out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
    }
    i += 1 + static_cast<size_t>(extra);
  }
  *used = i;
  return true;
}

/* The same for UTF-16. */
bool utf16Decode(
    const uint8_t *in, size_t len, bool big, bool fatal, bool more,
    std::u16string &out, size_t *used) {
  size_t i = 0;
  auto unit = [&](size_t at) -> uint32_t {
    return big ? (in[at] << 8) | in[at + 1] : in[at] | (in[at + 1] << 8);
  };

  out.reserve(len / 2 + 1);
  while (i + 1 < len) {
    const uint32_t c = unit(i);
    if (c < 0xD800 || c > 0xDFFF) {
      out.push_back(static_cast<char16_t>(c));
      i += 2;
      continue;
    }
    if (c < 0xDC00) {
      if (i + 3 >= len) {
        if (more) break;
        /* half a pair, with or without the odd byte behind it, is one error */
        if (fatal) return false;
        out.push_back(static_cast<char16_t>(kReplacementChar));
        *used = len;
        return true;
      }
      const uint32_t d = unit(i + 2);
      if (d >= 0xDC00 && d <= 0xDFFF) {
        out.push_back(static_cast<char16_t>(c));
        out.push_back(static_cast<char16_t>(d));
        i += 4;
        continue;
      }
    }
    if (fatal) return false;
    out.push_back(static_cast<char16_t>(kReplacementChar));
    i += 2;
  }
  if (i < len && !more) {
    if (fatal) return false;
    out.push_back(static_cast<char16_t>(kReplacementChar));
    i = len;
  }
  *used = i;
  return true;
}

/* windows-1252, which the labels of Latin-1 and ASCII mean too: 0x80 to 0x9F, the others are their own code points. */
const uint16_t kWindows1252[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

// --- encodings -------------------------------------------------------------

enum class Encoding : uint8_t { Utf8, Utf16le, Utf16be, Windows1252, Other };

struct Label {
  const char *label;
  Encoding encoding;
};
const Label kLabels[] = {
    {"utf-8", Encoding::Utf8},
    {"utf8", Encoding::Utf8},
    {"unicode-1-1-utf-8", Encoding::Utf8},
    {"unicode11utf8", Encoding::Utf8},
    {"unicode20utf8", Encoding::Utf8},
    {"x-unicode20utf8", Encoding::Utf8},
    {"utf-16le", Encoding::Utf16le},
    {"utf-16", Encoding::Utf16le},
    {"csunicode", Encoding::Utf16le},
    {"iso-10646-ucs-2", Encoding::Utf16le},
    {"ucs-2", Encoding::Utf16le},
    {"unicode", Encoding::Utf16le},
    {"unicodefeff", Encoding::Utf16le},
    {"utf-16be", Encoding::Utf16be},
    {"unicodefffe", Encoding::Utf16be},
    {"windows-1252", Encoding::Windows1252},
    {"ansi_x3.4-1968", Encoding::Windows1252},
    {"ascii", Encoding::Windows1252},
    {"cp1252", Encoding::Windows1252},
    {"cp819", Encoding::Windows1252},
    {"csisolatin1", Encoding::Windows1252},
    {"ibm819", Encoding::Windows1252},
    {"iso-8859-1", Encoding::Windows1252},
    {"iso-ir-100", Encoding::Windows1252},
    {"iso8859-1", Encoding::Windows1252},
    {"iso88591", Encoding::Windows1252},
    {"iso_8859-1", Encoding::Windows1252},
    {"iso_8859-1:1987", Encoding::Windows1252},
    {"l1", Encoding::Windows1252},
    {"latin1", Encoding::Windows1252},
    {"us-ascii", Encoding::Windows1252},
    {"x-cp1252", Encoding::Windows1252},
};

const QJSTextDecoders *g_decoders;

// --- reading arguments -----------------------------------------------------

/*
 * The bytes of an ArrayBuffer or of any ArrayBufferView.
 *
 * Asking the engine handles every view uniformly and respects byteOffset and
 * byteLength, which the naive "read .buffer" approach gets wrong for a
 * subarray -- a bug that only shows up once someone passes a slice.
 */
bool readBytes(
    JSContext *ctx, JSValueConst value, const uint8_t *&data, size_t &size) {
  size_t len = 0;

  /*
   * Asked which it is first, rather than trying one and catching the failure.
   * JS_GetArrayBuffer on anything else throws, and building that TypeError --
   * an object with a captured stack -- costs more than the whole decode for a
   * short input. It also leaves the exception pending, to surface later
   * against unrelated code.
   */
  if (JS_IsArrayBuffer(value)) {
    uint8_t *raw = JS_GetArrayBuffer(ctx, &len, value);
    if (raw == nullptr) {
      JS_FreeValue(ctx, JS_GetException(ctx));
      return false;
    }
    data = raw;
    size = len;
    return true;
  }

  if (JS_GetTypedArrayType(value) < 0) {
    return false;
  }

  size_t byteOffset = 0;
  size_t byteLength = 0;
  size_t bytesPerElement = 0;
  JSValue buffer = JS_GetTypedArrayBuffer(
      ctx, value, &byteOffset, &byteLength, &bytesPerElement);
  if (JS_IsException(buffer)) {
    JS_FreeValue(ctx, JS_GetException(ctx));
    return false;
  }

  uint8_t *raw = JS_GetArrayBuffer(ctx, &len, buffer);
  JS_FreeValue(ctx, buffer);
  if (raw == nullptr || byteOffset + byteLength > len) {
    return false;
  }

  data = raw + byteOffset;
  size = byteLength;
  return true;
}

/// The UTF-16 code units of a string, or nullptr with no exception pending.
/// Free with JS_FreeCStringUTF16.
const uint16_t *readUtf16(JSContext *ctx, JSValueConst value, size_t &count) {
  size_t len = 0;
  const uint16_t *units = JS_ToCStringLenUTF16(ctx, &len, value);
  if (units == nullptr) {
    JS_FreeValue(ctx, JS_GetException(ctx));
    return nullptr;
  }
  count = len;
  return units;
}

// --- classes ---------------------------------------------------------------

/*
 * Both classes are real engine classes rather than plain objects: that is what
 * makes `new TextEncoder()` construct, `instanceof` answer correctly, and
 * `class Mine extends TextDecoder {}` work. It is also the brand check -- a
 * method reached with the wrong receiver has to be a TypeError, not a read of
 * whatever that receiver happened to hold.
 *
 * The ids are file-static and allocated once; JS_NewClassID returns the
 * existing id when it already has one, while JS_NewClass registers the class
 * with each runtime that installs the module.
 */
JSClassID encoderClassId;
JSClassID decoderClassId;

/// What a TextDecoder is made with, and what a call with `stream` leaves for the next.
struct DecoderState {
  bool fatal;
  bool ignoreBOM;
  Encoding encoding;
  bool bomSeen;     /* the beginning of the stream has been looked at */
  uint8_t nPending; /* the bytes of an incomplete character or byte order mark */
  uint8_t pending[4];
  char name[24];
  void *other; /* the host's decoder, for Encoding::Other */
};

void decoderFinalizer(JSRuntime *rt, JSValue value) {
  auto *state =
      static_cast<DecoderState *>(JS_GetOpaque(value, decoderClassId));
  if (state != nullptr && state->other != nullptr)
    g_decoders->close(state->other);
  js_free_rt(rt, state);
}

JSClassDef encoderClass = {"TextEncoder", nullptr, nullptr, nullptr, nullptr};
JSClassDef decoderClass = {
    "TextDecoder", decoderFinalizer, nullptr, nullptr, nullptr};

// --- TextEncoder -----------------------------------------------------------

JSValue encoderConstruct(
    JSContext *ctx, JSValueConst newTarget, int argc, JSValueConst *argv) {
  // From new.target rather than the class prototype, so a subclass instance
  // gets the subclass prototype.
  JSValue proto = JS_GetPropertyStr(ctx, newTarget, "prototype");
  if (JS_IsException(proto)) {
    return proto;
  }
  JSValue self = JS_NewObjectProtoClass(ctx, proto, encoderClassId);
  JS_FreeValue(ctx, proto);
  return self;
}

JSValue encoderEncoding(JSContext *ctx, JSValueConst thisVal) {
  if (JS_GetClassID(thisVal) != encoderClassId) {
    return JS_ThrowTypeError(ctx, "not a TextEncoder");
  }
  return JS_NewString(ctx, "utf-8");
}

JSValue encoderEncode(
    JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
  if (JS_GetClassID(thisVal) != encoderClassId) {
    return JS_ThrowTypeError(ctx, "not a TextEncoder");
  }
  if (argc == 0 || JS_IsUndefined(argv[0])) {
    return JS_NewUint8ArrayCopy(ctx, nullptr, 0);
  }

  size_t unitCount = 0;
  const uint16_t *units = readUtf16(ctx, argv[0], unitCount);
  if (units == nullptr) {
    return JS_ThrowTypeError(ctx, "TextEncoder.encode expects a string");
  }

  std::vector<uint8_t> buffer(utf8Length(units, unitCount));
  const size_t written = utf8Encode(units, unitCount, buffer.data());
  JS_FreeCStringUTF16(ctx, units);

  // Allocates the backing store and the view in one call; the portable
  // equivalent would fetch the global Uint8Array and invoke it every encode.
  return JS_NewUint8ArrayCopy(ctx, buffer.data(), written);
}

JSValue encoderEncodeInto(
    JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
  if (JS_GetClassID(thisVal) != encoderClassId) {
    return JS_ThrowTypeError(ctx, "not a TextEncoder");
  }
  if (argc < 2) {
    return JS_ThrowTypeError(ctx, "TextEncoder.encodeInto expects 2 arguments");
  }

  size_t unitCount = 0;
  const uint16_t *units = readUtf16(ctx, argv[0], unitCount);
  if (units == nullptr) {
    return JS_ThrowTypeError(ctx, "TextEncoder.encodeInto expects a string");
  }

  const uint8_t *dest = nullptr;
  size_t destLen = 0;
  if (!readBytes(ctx, argv[1], dest, destLen)) {
    JS_FreeCStringUTF16(ctx, units);
    return JS_ThrowTypeError(
        ctx, "TextEncoder.encodeInto expects a Uint8Array destination");
  }

  size_t read = 0;
  size_t written = 0;
  utf8EncodeInto(
      units, unitCount, const_cast<uint8_t *>(dest), destLen, read, written);
  JS_FreeCStringUTF16(ctx, units);

  JSValue result = JS_NewObject(ctx);
  if (JS_IsException(result)) {
    return result;
  }
  JS_SetPropertyStr(
      ctx, result, "read", JS_NewInt64(ctx, static_cast<int64_t>(read)));
  JS_SetPropertyStr(
      ctx, result, "written", JS_NewInt64(ctx, static_cast<int64_t>(written)));
  return result;
}

// --- TextDecoder -----------------------------------------------------------

JSValue decoderConstruct(
    JSContext *ctx, JSValueConst newTarget, int argc, JSValueConst *argv) {
  Encoding encoding = Encoding::Utf8;
  char name[24] = "utf-8";
  void *other = nullptr;

  if (argc > 0 && !JS_IsUndefined(argv[0])) {
    size_t n = 0;
    const char *text = JS_ToCStringLen(ctx, &n, argv[0]);
    if (text == nullptr) {
      return JS_EXCEPTION;
    }
    auto space = [](char c) {
      return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
    };
    size_t from = 0;
    while (from < n && space(text[from])) from++;
    while (n > from && space(text[n - 1])) n--;
    std::string label(text + from, n - from);
    for (char &c : label)
      if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    JS_FreeCString(ctx, text);

    bool known = false;
    for (const Label &l : kLabels) {
      if (label != l.label) continue;
      known = true;
      encoding = l.encoding;
      strcpy(
          name, encoding == Encoding::Utf8      ? "utf-8"
                : encoding == Encoding::Utf16le ? "utf-16le"
                : encoding == Encoding::Utf16be ? "utf-16be"
                                                : "windows-1252");
    }
    if (!known && g_decoders != nullptr) {
      const char *proper = nullptr;
      other = g_decoders->open(label.c_str(), &proper);
      if (other != nullptr) {
        known = true;
        encoding = Encoding::Other;
        snprintf(name, sizeof(name), "%s", proper);
      }
    }
    if (!known) {
      return JS_ThrowRangeError(
          ctx, "The encoding label provided ('%s') is invalid", label.c_str());
    }
  }
  /* closes the host's decoder on every way out but the last */
  struct Close {
    void *d;
    ~Close() {
      if (d != nullptr) g_decoders->close(d);
    }
  } close{other};

  bool fatal = false;
  bool ignoreBOM = false;
  if (argc > 1 && JS_IsObject(argv[1])) {
    JSValue value = JS_GetPropertyStr(ctx, argv[1], "fatal");
    if (JS_IsException(value)) {
      return value;
    }
    fatal = JS_ToBool(ctx, value) > 0;
    JS_FreeValue(ctx, value);

    value = JS_GetPropertyStr(ctx, argv[1], "ignoreBOM");
    if (JS_IsException(value)) {
      return value;
    }
    ignoreBOM = JS_ToBool(ctx, value) > 0;
    JS_FreeValue(ctx, value);
  }

  JSValue proto = JS_GetPropertyStr(ctx, newTarget, "prototype");
  if (JS_IsException(proto)) {
    return proto;
  }
  JSValue self = JS_NewObjectProtoClass(ctx, proto, decoderClassId);
  JS_FreeValue(ctx, proto);
  if (JS_IsException(self)) {
    return self;
  }

  auto *state =
      static_cast<DecoderState *>(js_malloc(ctx, sizeof(DecoderState)));
  if (state == nullptr) {
    JS_FreeValue(ctx, self);
    return JS_EXCEPTION;
  }
  memset(state, 0, sizeof(*state));
  state->fatal = fatal;
  state->ignoreBOM = ignoreBOM;
  state->encoding = encoding;
  memcpy(state->name, name, sizeof(name));
  state->other = other;
  close.d = nullptr;
  JS_SetOpaque(self, state);
  return self;
}

JSValue decoderEncoding(JSContext *ctx, JSValueConst thisVal) {
  auto *state =
      static_cast<DecoderState *>(JS_GetOpaque2(ctx, thisVal, decoderClassId));
  return state == nullptr ? JS_EXCEPTION : JS_NewString(ctx, state->name);
}

JSValue decoderFatal(JSContext *ctx, JSValueConst thisVal) {
  auto *state =
      static_cast<DecoderState *>(JS_GetOpaque2(ctx, thisVal, decoderClassId));
  return state == nullptr ? JS_EXCEPTION : JS_NewBool(ctx, state->fatal);
}

JSValue decoderIgnoreBOM(JSContext *ctx, JSValueConst thisVal) {
  auto *state =
      static_cast<DecoderState *>(JS_GetOpaque2(ctx, thisVal, decoderClassId));
  return state == nullptr ? JS_EXCEPTION : JS_NewBool(ctx, state->ignoreBOM);
}

JSValue decoderDecode(
    JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
  auto *state =
      static_cast<DecoderState *>(JS_GetOpaque2(ctx, thisVal, decoderClassId));
  if (state == nullptr) {
    return JS_EXCEPTION;
  }

  bool stream = false;
  if (argc > 1 && JS_IsObject(argv[1])) {
    JSValue value = JS_GetPropertyStr(ctx, argv[1], "stream");
    if (JS_IsException(value)) {
      return value;
    }
    stream = JS_ToBool(ctx, value) > 0;
    JS_FreeValue(ctx, value);
  }

  const uint8_t *bytes = nullptr;
  size_t len = 0;
  if (argc > 0 && !JS_IsUndefined(argv[0]) &&
      !readBytes(ctx, argv[0], bytes, len)) {
    return JS_ThrowTypeError(
        ctx, "TextDecoder.decode expects an ArrayBuffer or a view");
  }

  /* What the last call left comes first. */
  std::vector<uint8_t> joined;
  if (state->nPending != 0) {
    joined.reserve(state->nPending + len);
    joined.assign(state->pending, state->pending + state->nPending);
    if (len != 0) joined.insert(joined.end(), bytes, bytes + len);
    bytes = joined.data();
    len = joined.size();
    state->nPending = 0;
  }

  /* A byte order mark at the start of the stream is left out unless ignoreBOM was asked for. */
  if (!state->bomSeen && state->encoding != Encoding::Windows1252 &&
      state->encoding != Encoding::Other) {
    static const uint8_t marks[3][3] = {
        {0xEF, 0xBB, 0xBF}, {0xFF, 0xFE, 0}, {0xFE, 0xFF, 0}};
    const uint8_t *mark = marks[static_cast<int>(state->encoding)];
    const size_t n = state->encoding == Encoding::Utf8 ? 3 : 2;
    if (len < n && stream && (len == 0 || memcmp(bytes, mark, len) == 0)) {
      /* may still become one */
      if (len != 0) memcpy(state->pending, bytes, len);
      state->nPending = static_cast<uint8_t>(len);
      return JS_NewString(ctx, "");
    }
    if (len >= n && memcmp(bytes, mark, n) == 0 && !state->ignoreBOM) {
      bytes += n;
      len -= n;
    }
  }
  state->bomSeen = stream;

  /*
   * ASCII needs no decoding: the bytes are the string, and it is stored in 8 bits for each character. JS_NewStringUTF16 always makes one of 16 bits.
   * Most text and JSON of an app is this case.
   */
  if (state->encoding == Encoding::Utf8 ||
      state->encoding == Encoding::Windows1252) {
    size_t i = 0;
    while (i < len && bytes[i] < 0x80) i++;
    if (i == len) {
      return JS_NewStringLen(ctx, reinterpret_cast<const char *>(bytes), len);
    }
  }

  std::u16string out;
  size_t used = len;
  bool ok = true;
  switch (state->encoding) {
    case Encoding::Utf8:
      ok = utf8Decode(bytes, len, state->fatal, stream, out, &used);
      break;
    case Encoding::Utf16le:
    case Encoding::Utf16be:
      ok = utf16Decode(
          bytes, len, state->encoding == Encoding::Utf16be, state->fatal,
          stream, out, &used);
      break;
    case Encoding::Windows1252:
      out.resize(len);
      for (size_t i = 0; i < len; i++)
        out[i] = static_cast<char16_t>(
            (bytes[i] & 0xE0) == 0x80 ? kWindows1252[bytes[i] & 0x1F]
                                      : bytes[i]);
      break;
    case Encoding::Other:
      ok = g_decoders->decode(
          state->other, bytes, len, state->fatal, !stream,
          [](void *to, const uint16_t *units, size_t n) {
            static_cast<std::u16string *>(to)->append(
                reinterpret_cast<const char16_t *>(units), n);
          },
          &out);
      break;
  }
  if (!ok) {
    state->bomSeen = false;
    return JS_ThrowTypeError(
        ctx, "The encoded data was not valid for encoding %s", state->name);
  }
  if (used < len) {
    state->nPending = static_cast<uint8_t>(len - used);
    memcpy(state->pending, bytes + used, len - used);
  }
  return JS_NewStringUTF16(
      ctx, reinterpret_cast<const uint16_t *>(out.data()), out.size());
}

// --- installation ----------------------------------------------------------

const JSCFunctionListEntry encoderProto[] = {
    JS_CFUNC_DEF("encode", 1, encoderEncode),
    JS_CFUNC_DEF("encodeInto", 2, encoderEncodeInto),
    JS_CGETSET_DEF("encoding", encoderEncoding, nullptr),
    JS_PROP_STRING_DEF(
        "[Symbol.toStringTag]", "TextEncoder", JS_PROP_CONFIGURABLE),
};

const JSCFunctionListEntry decoderProto[] = {
    JS_CFUNC_DEF("decode", 1, decoderDecode),
    JS_CGETSET_DEF("encoding", decoderEncoding, nullptr),
    JS_CGETSET_DEF("fatal", decoderFatal, nullptr),
    JS_CGETSET_DEF("ignoreBOM", decoderIgnoreBOM, nullptr),
    JS_PROP_STRING_DEF(
        "[Symbol.toStringTag]", "TextDecoder", JS_PROP_CONFIGURABLE),
};

/// Registers one class and puts its constructor on the global object, where it is not enumerable. False: an exception is pending.
bool defineClass(
    JSContext *ctx, JSValueConst global, JSClassID classId,
    const JSClassDef &def, JSCFunction *construct, const char *name,
    const JSCFunctionListEntry *proto, size_t protoCount) {
  JSRuntime *rt = JS_GetRuntime(ctx);

  if (!JS_IsRegisteredClass(rt, classId) && JS_NewClass(rt, classId, &def) < 0)
    return false;
  JSValue prototype = JS_NewObject(ctx);
  if (JS_IsException(prototype)) return false;
  JSValue constructor =
      JS_NewCFunction2(ctx, construct, name, 0, JS_CFUNC_constructor, 0);
  if (JS_IsException(constructor) ||
      JS_SetPropertyFunctionList(
          ctx, prototype, proto, static_cast<int>(protoCount)) < 0) {
    JS_FreeValue(ctx, constructor);
    JS_FreeValue(ctx, prototype);
    return false;
  }
  JS_SetConstructor(ctx, constructor, prototype);
  JS_SetClassProto(ctx, classId, prototype);
  return JS_DefinePropertyValueStr(
             ctx, global, name, constructor,
             JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
}

}  // namespace

}  // namespace qjs::textencoding

extern "C" int qjs_text_encoding_install(JSContext *ctx) {
  using namespace qjs::textencoding;

  JS_NewClassID(JS_GetRuntime(ctx), &encoderClassId);
  JS_NewClassID(JS_GetRuntime(ctx), &decoderClassId);

  JSValue global = JS_GetGlobalObject(ctx);
  const bool ok =
      defineClass(
          ctx, global, encoderClassId, encoderClass, encoderConstruct,
          "TextEncoder", encoderProto,
          sizeof(encoderProto) / sizeof(encoderProto[0])) &&
      defineClass(
          ctx, global, decoderClassId, decoderClass, decoderConstruct,
          "TextDecoder", decoderProto,
          sizeof(decoderProto) / sizeof(decoderProto[0]));
  JS_FreeValue(ctx, global);
  return ok ? 0 : -1;
}

extern "C" void qjs_text_encoding_set_decoders(const QJSTextDecoders *d) {
  qjs::textencoding::g_decoders = d;
}
