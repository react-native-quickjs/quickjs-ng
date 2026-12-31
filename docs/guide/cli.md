# Command line tools

TurboJS has two command line tools:

- `qjs` runs JavaScript, has an interactive prompt, records profiles, and packs a script into a program of its own.
- `qjsc` compiles JavaScript to bytecode or to a C file.

## `qjs`: run JavaScript

```bash
qjs                       # interactive prompt
qjs app.js one two        # run a file; the rest goes to scriptArgs
qjs -e "console.log(1+1)" # evaluate text
```

Files named `.mjs` run as ES modules. For other files `qjs` looks at the code: a file with `import` or `export` runs as a module, any other as a classic script. `-m` and `-C` choose it for you.

### Options

| Option | Description |
|---|---|
| `-h`, `--help` | List the options |
| `-v`, `--version` | Print the version |
| `-e`, `--eval EXPR` | Evaluate `EXPR` as a module. Add `-C` to evaluate it as a classic script |
| `-i`, `--interactive` | Go to the interactive prompt after the file or expression |
| `-C`, `--script` | Load as a classic script |
| `-m`, `--module` | Load as an ES module |
| `-I`, `--include FILE` | Run a classic script before the main file. Can be used up to 32 times |
| `--std` | Make `std`, `os` and `bjson` global variables |
| `-T`, `--trace` | Print every memory allocation |
| `-d`, `--dump` | Print memory statistics at the end |
| `-D`, `--dump-flags FLAGS` | Print what the engine does, see [below](#debug-dump-flags-d-qjs-dump-flags) |
| `-c`, `--compile FILE` | Make a [standalone executable](#building-standalone-executables) of `FILE`. Needs `-o` |
| `-o`, `--out FILE` | Where to write the executable |
| `--exe PATH` | The `qjs` program to copy for `-c`. Default: the running one |
| `--seed N` | Start value for `Math.random()`, to get the same numbers in every run |
| `--memory-limit N` | Memory limit in KB |
| `--memory-target N` | [Memory target](../performance/memory#a-memory-target-js_setmemorytarget) in KB |
| `--large-store N` | Near the memory target, strings of `N` bytes and more leave the engine's memory for memory of the shell. This is for tests of [a store for large strings](../performance/memory#a-store-for-large-strings-js_setlargestore) |
| `--stack-size N` | Stack limit in KB |
| `--cpu-prof FILE` | Record a CPU profile (`.cpuprofile`) |
| `--cpu-prof-interval N` | Time between two samples in microseconds. Default: `1000` |
| `--heap-prof FILE` | Record where memory is allocated (`.heapprofile`) |
| `--heap-snapshot FILE` | Write a heap snapshot at the end (`.heapsnapshot`) |
| `-q`, `--quit` | Create the runtime and exit. With `-d` it also prints how long that took |

- Long options also take their value after `=`, as in `--memory-limit=64m`.
- Sizes can have the suffix `b`, `k`, `m` or `g`. Without one, `qjs` counts in KB.
- `--` ends the options of `qjs`.

### Exit status

`qjs` returns `0` when the script finished, and `1` after an exception that nobody caught or a rejected promise that nobody handled. A script chooses another status with [`std.exit()`](../reference/stdlib#exit-code).

### What scripts can use

Besides the language itself, scripts have `console.log()`, `print()`, `scriptArgs` and [a few other globals](../reference/stdlib#cli-globals), and can import `qjs:std`, `qjs:os` and `qjs:bjson`. Timers such as `setTimeout()` are in `qjs:os`; they are not global.

In builds with `QJS_INTL` or `QJS_BUILD_TEXT_ENCODING`, `Intl`, `TextEncoder` and `TextDecoder` are there too.

### Native modules

`import` also loads modules written in C. A file that ends in `.so` (Linux, macOS) or `.dll` (Windows) is loaded as a shared library, and its function `js_init_module` creates the module. See [Native ES modules](../embedding/c-api#native-es-modules).

### Profiling from the command line

All three profiling flags work across interpreted code, JIT-compiled code, and AOT code, and produce standard JSON files you can drop directly into Chrome DevTools (**Performance** and **Memory** panels):

```bash
# Sample CPU stacks every 500 microseconds
qjs --cpu-prof run.cpuprofile --cpu-prof-interval 500 app.js

# Record where allocations happen
qjs --heap-prof run.heapprofile app.js

# Inspect everything still retained when the script finishes
qjs --heap-snapshot end.heapsnapshot app.js
```

The files are written when the script ends, also when it ends with an error. They are not written when the script calls `std.exit()`. [Debugging and profiling](../embedding/debugging) shows how to record the same profiles from C.

### Debug dump flags (`-D` / `QJS_DUMP_FLAGS`) {#debug-dump-flags-d-qjs-dump-flags}

`-D` prints what the engine does inside: bytecode, garbage collection, module loading or leaks. It takes a **hexadecimal** number. Add the values of the flags you want:

```bash
qjs -D 1 app.js       # final bytecode
qjs -D 4400 app.js    # garbage collections (0x400) and leaks (0x4000)
```

::: info Needs a special build
Most of these texts are compiled in only with `-DQJS_ENABLE_DUMPS`, see [C definitions](./building#c-definitions). The environment variable `QJS_DUMP_FLAGS` does the same as `-D` and is read only in builds with `-DQJS_ENV_VARS=ON`.
:::

C programs set the same flags with [`JS_SetDumpFlags()`](../api/runtime#JS_SetDumpFlags).

| Flag | Value | What it prints |
|---|---:|---|
| [`JS_DUMP_BYTECODE_FINAL`](../api/runtime#JS_DUMP) | `0x01` | Final bytecode after pass 3 |
| `JS_DUMP_BYTECODE_PASS2` | `0x02` | Intermediate bytecode after pass 2 |
| `JS_DUMP_BYTECODE_PASS1` | `0x04` | Raw bytecode after pass 1 |
| `JS_DUMP_BYTECODE_HEX` | `0x10` | Hexadecimal bytecode dump |
| `JS_DUMP_BYTECODE_PC2LINE` | `0x20` | PC-to-line/column debug table |
| `JS_DUMP_BYTECODE_STACK` | `0x40` | Stack-size calculation trace |
| `JS_DUMP_BYTECODE_STEP` | `0x80` | Each bytecode instruction as it executes |
| `JS_DUMP_READ_OBJECT` | `0x100` | Deserialized bytecode/object details at load time |
| `JS_DUMP_FREE` | `0x200` | Every freed object |
| `JS_DUMP_GC` | `0x400` | Automatic GC runs |
| `JS_DUMP_GC_FREE` | `0x800` | Objects reclaimed by GC |
| `JS_DUMP_MODULE_RESOLVE` | `0x1000` | ES module resolution steps |
| `JS_DUMP_PROMISE` | `0x2000` | Promise lifecycle steps |
| `JS_DUMP_LEAKS` | `0x4000` | Leaked objects/strings at [`JS_FreeRuntime`](../api/runtime#JS_FreeRuntime) |
| `JS_DUMP_ATOM_LEAKS` | `0x8000` | Leaked atoms at `JS_FreeRuntime` |
| `JS_DUMP_MEM` | `0x10000` | Memory usage breakdown at `JS_FreeRuntime` |
| `JS_DUMP_OBJECTS` | `0x20000` | All live objects at `JS_FreeRuntime` |
| `JS_DUMP_ATOMS` | `0x40000` | All live atoms at `JS_FreeRuntime` |
| `JS_DUMP_SHAPES` | `0x80000` | All live object shapes at `JS_FreeRuntime` |

### Building standalone executables

`qjs -c` compiles a JavaScript file and adds the bytecode to a copy of the `qjs` program. The result runs on a computer without TurboJS:

```bash
qjs -c app.js -o my-app
./my-app one two
```

- The file is always compiled as an **ES module**.
- The bytecode has no source text in it, so `Function.prototype.toString()` does not show the code.
- The new program does not read the options of `qjs`. All arguments go to the script.
- This does not work on WASI or Emscripten.

To make a program for another platform, name the `qjs` of that platform. It has to be the same version of TurboJS with the same VM:

```bash
qjs -c app.js -o my-app --exe path/to/other/qjs
```

`qjs -c` takes one file and does not collect the files it imports. If your program has several modules, make one file of them first, for example with `esbuild`. Leave the built-in `qjs:*` modules out:

```bash
npx esbuild src/index.js \
  --bundle \
  --outfile=dist/app.js \
  --external:qjs:* \
  --minify \
  --target=es2023 \
  --platform=neutral \
  --format=esm \
  --main-fields=main,module

qjs -c dist/app.js -o my-app
```

## `qjsc`: compile to bytecode or C

`qjsc` compiles scripts and modules beforehand, so that your program does not have to parse them. It writes one of three things:

| Command | Output |
|---|---|
| `qjsc -o app.h app.js` | C source with the bytecode in an array, to use in your program |
| `qjsc -e -o app.c app.js` | A complete C program with `main()` |
| `qjsc -b -o app.bin app.js` | Only the bytecode |

### Options

| Option | Description |
|---|---|
| `-b` | Write bytecode instead of C |
| `-e` | Write a C file with `main()` |
| `-o FILE` | The output file. Default: `out.c`, also with `-b` |
| `-n NAME` | The script name shown in stack traces |
| `-N CNAME` | The name of the C array |
| `-C` | Compile as a classic script |
| `-m` | Compile as an ES module |
| `-D MODULE` | Also compile a module that is loaded at run time, by `import()` or a worker |
| `-M MODULE[,CNAME]` | Add the start code of a C module |
| `-p PREFIX` | Put `PREFIX` in front of the C names |
| `-P` | Leave out the modules `std`, `os` and `bjson` |
| `-s` | Leave out the source text. `-ss` leaves out line numbers as well |
| `-S N` | Stack limit in bytes, or with the suffix `k`, `m` or `g` |

You can pass several input files.

### Compiling a script into a C program

The surest way to build the C file is CMake, because the generated program needs the same definitions as the library:

```bash
./build/qjsc -e -o hello.c examples/hello.js
```

```cmake
add_executable(hello hello.c)
target_link_libraries(hello PRIVATE qjs-libc qjs)
```

With the [portable build](./building#portable-interpreter-build) you can also call the compiler yourself:

```bash
cc hello.c -I. build/libqjs-libc.a build/libqjs.a -lm -ldl -lpthread -o hello
./hello
```

### Running bytecode in your program

[`js_std_eval_binary()`](../api/libc#js_std_eval_binary) runs an array made by `qjsc` and prints errors. Without the standard library, use [`JS_ReadObject()`](../api/eval#JS_ReadObject) and [`JS_EvalFunction()`](../api/eval#JS_EvalFunction); [the C API guide](../embedding/c-api#running-precompiled-bytecode) has an example.

::: warning Bytecode fits one build
Bytecode works only with the same version of TurboJS and the same VM. Use the `qjsc` that was built together with the library you link. Never load bytecode from a source you don't trust.
:::
