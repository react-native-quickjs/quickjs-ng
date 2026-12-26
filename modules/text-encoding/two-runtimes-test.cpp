/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * Two runtimes that make their classes in a different order: the class of the host in the second one has the id that TextEncoder has in the first. A
 * module that keeps one id for the whole process takes the host's object for a TextEncoder, or gets no class at all.
 */

#include <cstdio>
#include <cstring>

#include "quickjs-text-encoding.h"

static bool check(JSContext *ctx, const char *source) {
  JSValue v = JS_Eval(ctx, source, strlen(source), "test.js", 0);
  const bool ok = JS_IsBool(v) && JS_ToBool(ctx, v);
  if (JS_IsException(v)) JS_FreeValue(ctx, JS_GetException(ctx));
  JS_FreeValue(ctx, v);
  if (!ok) printf("FAIL %s\n", source);
  return ok;
}

static bool run(bool hostFirst) {
  static const JSClassDef hostClass = {
      "Host", nullptr, nullptr, nullptr, nullptr};
  JSRuntime *rt = JS_NewRuntime();
  JSContext *ctx = JS_NewContext(rt);
  JSClassID host = 0;
  bool ok = true;
  if (hostFirst) {
    JS_NewClassID(rt, &host);
    ok &= JS_NewClass(rt, host, &hostClass) == 0;
  }
  ok &= qjs_text_encoding_install(ctx) == 0;
  if (!hostFirst) {
    JS_NewClassID(rt, &host);
    ok &= JS_NewClass(rt, host, &hostClass) == 0;
  }
  JSValue global = JS_GetGlobalObject(ctx);
  JS_SetPropertyStr(ctx, global, "host", JS_NewObjectClass(ctx, host));
  JS_FreeValue(ctx, global);
  ok &= check(
      ctx, "new TextDecoder().decode(new TextEncoder().encode('é')) === 'é'");
  ok &= check(
      ctx,
      "Object.prototype.toString.call(new TextEncoder()) === '[object "
      "TextEncoder]'");
  ok &= check(
      ctx,
      "try { TextEncoder.prototype.encode.call(host, 'a'); false } catch (e) { "
      "e instanceof TypeError }");
  ok &= check(
      ctx,
      "try { TextDecoder.prototype.decode.call(host); false } catch (e) { e "
      "instanceof TypeError }");
  JS_FreeContext(ctx);
  JS_FreeRuntime(rt);
  return ok;
}

int main() {
  bool ok = true;
  for (int i = 0; i < 4; i++) ok &= run(i % 2 != 0);
  printf("%s\n", ok ? "ok" : "FAILED");
  return ok ? 0 : 1;
}
