---
layout: home
title: TurboJS
titleTemplate: JavaScript engine for C programs
---

<script setup>
const memory = [
  ['Linked list, 40k nodes', 899, 45, '+46%'],
  ['Linked list, 1.2M nodes', 995, 244, '+96%'],
  ['TypeScript compiler', 306, 265, '+4%'],
  ['JavaScript parser', 263, 179, '+12%'],
  ['MobX store', 199, 58, '+10%'],
];
const sizes = [
  ['Default', 4.4, 'baseline'],
  ['Small', 3.05, '5% slower'],
  ['Small, with a profile', 3.25, 'same speed'],
];
</script>

<div class="hero">
<div class="hero-text">

<img src="/turbojs-icon.svg" alt="" width="104" height="104">

# TurboJS

A JavaScript engine in C that you build into your own program. It is based on QuickJS and adds a JIT compiler, ahead-of-time compilation and WebAssembly.

<p class="actions"><a class="button" href="./guide/getting-started.html">Get started</a> <a href="./api/">API reference</a></p>

</div>
<div>

```c
#include <stdio.h>
#include <string.h>
#include "quickjs.h"

int main(void) {
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);

    const char *src = "[1, 2, 3].reduce((a, b) => a + b)";
    JSValue val = JS_Eval(ctx, src, strlen(src),
                          "<eval>", JS_EVAL_TYPE_GLOBAL);
    int32_t sum;
    JS_ToInt32(ctx, &sum, val);
    printf("%d\n", sum); /* 6 */

    JS_FreeValue(ctx, val);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}
```

</div>
</div>

<section class="row">
<div>

## Connect it to your program

Give scripts your own C functions, read C structs from JavaScript, and decide how much memory and time a script gets.

[C API guide](/embedding/c-api)

</div>
<div>

::: code-group

```c [Add a function]
static JSValue js_add(JSContext *ctx, JSValueConst this_val,
                      int argc, JSValueConst *argv) {
    double a, b;
    if (JS_ToFloat64(ctx, &a, argv[0]) || JS_ToFloat64(ctx, &b, argv[1]))
        return JS_EXCEPTION;
    return JS_NewFloat64(ctx, a + b);
}

JSValue global = JS_GetGlobalObject(ctx);
JS_SetPropertyStr(ctx, global, "add",
                  JS_NewCFunction(ctx, js_add, "add", 2));
JS_FreeValue(ctx, global);
```

```c [Limit a script]
static int on_interrupt(JSContext *ctx, void *opaque) {
    return time(NULL) > *(time_t *)opaque; /* nonzero stops the script */
}

time_t deadline = time(NULL) + 2;
JS_SetInterruptHandler(rt, on_interrupt, &deadline);
JS_SetMemoryLimit(rt, 64 * 1024 * 1024);
```

```js [Run WebAssembly]
import * as std from "qjs:std";

const bytes = std.loadFile("add.wasm", { binary: true });
const { instance } = await WebAssembly.instantiate(bytes, {
  env: { log: (x) => console.log(x) },
});
console.log(instance.exports.add(40, 2));
```

```bash [Find slow code]
# Open the files in Chrome DevTools
qjs --cpu-prof app.cpuprofile app.js
qjs --heap-prof app.heapprofile app.js
qjs --heap-snapshot app.heapsnapshot app.js
```

:::

</div>
</section>

<section class="row">
<div>

## Machine code, also on iOS

Code starts in an interpreter, and the JIT compiles the functions that run often.

Where apps cannot generate code, compile your JavaScript and WebAssembly before you ship. The result is linked and signed like the rest of your program.

[JIT and ahead-of-time compilation](/performance/jit)

</div>
<div>

| 64-bit system | Interpreter | JIT | Ahead of time |
|---|:---:|:---:|:---:|
| Linux, Android | Yes | Yes | Yes |
| macOS | Yes | Yes | Yes |
| Windows | Yes | x86-64 | Linking only |
| iOS | Yes | Simulator | Yes |
| FreeBSD, OpenBSD, NetBSD | Yes | Yes | Yes |
| WASI, Emscripten | Yes | No | No |

The JIT and ahead-of-time code need x86-64 or arm64. Windows can link ahead-of-time code but not record it. The interpreter also runs on other processors, with any C11 compiler. [All platforms](/reference/platforms)

</div>
</section>

<section class="row">
<div>

## Trade speed for memory

By default the garbage collector is set for speed. One call, [`JS_SetGCBound()`](/api/memory#JS_SetGCBound), puts a limit on the garbage that waits to be collected.

Programs that draw frames can split a collection into [short pieces](/performance/memory#incremental-time-sliced-gc-js-setgcpieces-js-rungcpieces) instead.

[Memory and garbage collection](/performance/memory)

</div>
<div>

<table class="bars">
<caption>Peak memory in MB, measured on a desktop CPU <span class="key"><i></i>Default</span> <span class="key"><i class="on"></i>With the limit</span></caption>
<thead><tr><th scope="col">Program</th><th scope="col">Memory</th><th scope="col">Time</th></tr></thead>
<tbody>
<tr v-for="[name, before, after, time] in memory">
<th scope="row">{{ name }}</th>
<td><span class="bar"><i :style="{ width: before / 11.5 + '%' }"></i>{{ before }}</span><span class="bar"><i class="on" :style="{ width: after / 11.5 + '%' }"></i>{{ after }}</span></td>
<td>{{ time }}</td>
</tr>
</tbody>
</table>

</div>
</section>

<section class="row">
<div>

## Choose the size

The whole engine with JIT and WebAssembly takes 3 to 4.4 MB. A profile of your own scripts gives you a small build at full speed.

[Building for size](/guide/building#optimizing-for-binary-size)

</div>
<div>

<table class="bars">
<caption>Size of <code>qjs</code> in MB, stripped, on x86-64 Linux</caption>
<thead><tr><th scope="col">Build</th><th scope="col">Size</th><th scope="col">Speed</th></tr></thead>
<tbody>
<tr v-for="[name, size, speed] in sizes">
<th scope="row">{{ name }}</th>
<td><span class="bar"><i class="on" :style="{ width: size * 18 + '%' }"></i>{{ size.toFixed(2) }}</span></td>
<td>{{ speed }}</td>
</tr>
</tbody>
</table>

</div>
</section>

<section class="row">
<div>

## Add what you need

These parts stay out of your program until you turn them on.

[Modules](/modules/)

</div>
<div>

<dl class="parts">
<div><dt><a href="./modules/intl.html">Intl</a></dt><dd>Dates, numbers and sorting for every language, with the data of the system or its own.</dd></div>
<div><dt><a href="./modules/cdp.html">Chrome DevTools</a></dt><dd>Breakpoints, stepping and heap snapshots in a running program.</dd></div>
<div><dt><a href="./modules/napi.html">Node-API</a></dt><dd>Link native addons written for Node.js.</dd></div>
<div><dt><a href="./modules/text-encoding.html">Text encoding</a></dt><dd><code>TextEncoder</code> and <code>TextDecoder</code>.</dd></div>
<div><dt><a href="./embedding/deep-embedding.html">Deep embedding</a></dt><dd>For hosts with their own object model, such as a browser.</dd></div>
</dl>

</div>
</section>

<section class="row">
<div>

## Try it

You need CMake and Clang 19.1 or a recent Xcode.

If you use QuickJS today, most of your C code compiles without a change. [What to check](/guide/from-quickjs)

</div>
<div>

```bash
git clone https://github.com/streetwriters/turbojs.git
cd turbojs
cmake -B build -DCMAKE_C_COMPILER=clang -DQJS_JIT=ON -DQJS_WASM=ON
cmake --build build
./build/qjs examples/hello.js
```

</div>
</section>
