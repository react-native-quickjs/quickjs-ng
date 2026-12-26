/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * TextEncoder and TextDecoder of WHATWG Encoding, over quickjs.h alone.
 */

#ifndef QUICKJS_TEXT_ENCODING_H
#define QUICKJS_TEXT_ENCODING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "quickjs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Puts TextEncoder and TextDecoder on the global object. -1: an exception is
   pending. */
int qjs_text_encoding_install(JSContext *ctx);

/* TextDecoder knows UTF-8, UTF-16 and windows-1252 (Latin-1) by itself. Any other label is offered to these, if the host has them; they serve all
   runtimes of the process, on any thread, and are set before the first TextDecoder is made. modules/intl has them for the old encodings, from ICU's
   data. */
typedef struct QJSTextDecoders {
  /* `label` is in lower case and without spaces around it. NULL if there is no such encoding. *name: what TextDecoder.encoding says, at most 23
     characters. */
  void *(*open)(const char *label, const char **name);
  /* Gives what `in` decodes to in pieces. `last`: no more follows, and the decoder starts anew. False: `fatal`, and the input is not valid; it starts
     anew then, too. */
  bool (*decode)(void *decoder, const uint8_t *in, size_t len, bool fatal,
                 bool last,
                 void (*emit)(void *to, const uint16_t *units, size_t n),
                 void *to);
  void (*close)(void *decoder);
} QJSTextDecoders;
void qjs_text_encoding_set_decoders(const QJSTextDecoders *decoders);

#ifdef __cplusplus
}
#endif

#endif /* QUICKJS_TEXT_ENCODING_H */
