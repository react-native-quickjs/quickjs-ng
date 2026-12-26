# text-encoding

`TextEncoder` and `TextDecoder` of [WHATWG Encoding](https://encoding.spec.whatwg.org/), over `quickjs.h` alone.

```c
#include "quickjs-text-encoding.h"
qjs_text_encoding_install(ctx);
```

Build it with `-DQJS_BUILD_TEXT_ENCODING=ON` and link `qjs_text_encoding`.

- `TextDecoder` knows UTF-8, UTF-16 (both byte orders) and windows-1252, which is what the labels `latin1` and `ascii` mean, each with `fatal`,
  `ignoreBOM` and `stream`. Any other label is a `RangeError`, unless the host adds decoders (`qjs_text_encoding_set_decoders`). `modules/intl` has
  them in the flavor `compressed`.
- An unpaired surrogate is encoded as U+FFFD; it is no error.
- `encodeInto` stops in front of a character for which there is no room.

In React Native this is the package `@react-native-quickjs/text-encoding`.
