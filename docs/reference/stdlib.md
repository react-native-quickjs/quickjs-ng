---
outline: [2, 3]
---

# Standard library

The standard library gives scripts files, processes, timers and worker threads. It has three modules:

| Module | Contents |
|---|---|
| [`qjs:std`](#qjs-std-module) | Files with buffers, evaluating scripts, environment variables |
| [`qjs:os`](#qjs-os-module) | File descriptors, folders, processes, signals, timers, workers |
| [`qjs:bjson`](#qjs-bjson-module) | Values to bytes and back |

```js
import * as std from "qjs:std";
import * as os from "qjs:os";
import * as bjson from "qjs:bjson";
```

Scripts run by `qjs` can use them at once. With `qjs --std` they are also the global variables `std`, `os` and `bjson`, for classic scripts that cannot `import`.

## Use it in a C program

The library is not part of the engine. It is in `quickjs-libc.c`, which CMake builds as the target `qjs-libc`. With `-DQJS_BUILD_LIBC=ON` it becomes part of `libqjs`.

A program that runs a module with the standard library and an event loop looks like this:

```c
#include "quickjs.h"
#include "quickjs-libc.h"

int main(int argc, char **argv) {
    JSRuntime *rt = JS_NewRuntime();
    js_std_init_handlers(rt);      /* before the first context */
    JS_SetModuleLoaderFunc2(rt, NULL, js_module_loader,
                            js_module_check_attributes, NULL);
    /* print rejected promises that nobody handles, and exit */
    JS_SetHostPromiseRejectionTracker(rt, js_std_promise_rejection_tracker, NULL);

    JSContext *ctx = JS_NewContext(rt);
    js_init_module_std(ctx, "qjs:std");
    js_init_module_os(ctx, "qjs:os");
    js_init_module_bjson(ctx, "qjs:bjson");
    js_std_add_helpers(ctx, argc, argv);   /* console, print, scriptArgs */

    static const char src[] =
        "import * as os from 'qjs:os';"
        "os.setTimeout(() => console.log('done'), 100);";
    JSValue val = JS_Eval(ctx, src, sizeof(src) - 1, "main.js", JS_EVAL_TYPE_MODULE);
    int failed = JS_IsException(val);
    JS_FreeValue(ctx, val);

    if (!failed)
        failed = js_std_loop(ctx);         /* until there is nothing left to do */
    if (failed)
        js_std_dump_error(ctx);

    js_std_free_handlers(rt);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return failed;
}
```

All C functions of the library are in the [API reference](../api/libc).

## CLI globals

[`js_std_add_helpers()`](../api/libc#js_std_add_helpers) adds `console.log()`, `print()` and `scriptArgs` to a context. The others exist only in the program `qjs`.

### `print(...args)`
Writes the arguments to `stdout`, separated by spaces, with a newline at the end. Every argument is converted to a string, so an object prints as `[object Object]`. Use `JSON.stringify()` to see its content.

### `console.log(...args)`
The same as `print()`. `console` has no other methods.

### `scriptArgs`
Array with the arguments of the script. `scriptArgs[0]` is the name of the script.

### `execArgv`
Array with all arguments of the process, including the options of `qjs`.

### `argv0`
The name with which `qjs` was started.

### `navigator.userAgent`
The text `quickjs-ng/<version>`. The name is kept for existing scripts.

### `gc()`
Runs the cycle collector now, like [`std.gc()`](#gc-1).

### `import.meta`
In modules, `import.meta.url` is the `file://` URL of the module, and `import.meta.main` is `true` in the file that was started.

## `qjs:std` module

### Scripts and process

#### `exit(code)`
Ends the process at once with status `code`.

#### `gc()`
Runs the cycle collector now.

#### `evalScript(str[, options])`
Evaluates `str` as a classic script in the global scope and returns its value.

| Option | Default | Description |
|---|---|---|
| `async` | `false` | Allow `await` at the top level. Returns a promise for `{ value }` |
| `backtrace_barrier` | `false` | Leave the callers of `evalScript()` out of stack traces |
| `compile_only` | `false` | Compile without running. Returns a value for `eval_function` or `eval_module` |
| `compile_module` | `false` | Treat `str` as a module |
| `eval_function` | `false` | `str` is a script that `compile_only` returned. Run it |
| `eval_module` | `false` | `str` is a module that `compile_only` returned. Run it |

#### `loadScript(filename)`
Reads a file and evaluates it as a classic script. Throws a `ReferenceError` if the file cannot be read.

### Whole files

#### `loadFile(filename[, options])`
Returns the content of a file as a string, or `null` if it cannot be read. With `{ binary: true }` it returns a `Uint8Array`.

#### `writeFile(filename, data)`
Creates or replaces a file. `data` is a string, an `ArrayBuffer` or a typed array. Throws an error if the file cannot be written.

::: warning Two things to know
- For a typed array it writes the **whole buffer** under it, not only the part that the array shows. Pass `array.slice()` if the array is a part of a larger buffer.
- With empty data the file is created, but the function still throws an error.
:::

### Opening a stream

These functions return a [`FILE` object](#file-objects), or `null` on error. If you pass an object as `errorObj`, its property `errno` is set to the error number, or to `0`.

#### `open(filename, flags[, errorObj])`
Opens a file, like `fopen()` in C. `flags` can contain the characters `r`, `w`, `a`, `+`, `b` and `x`. Anything else throws a `TypeError`.

#### `popen(command, flags[, errorObj])`
Starts a shell command and connects a stream to it. `flags` is `"r"` to read what the command prints, or `"w"` to write to its input. Not on WASI.

```js
const p = std.popen("ls", "r");
console.log(p.readAsString());
p.close();
```

#### `fdopen(fd, flags[, errorObj])`
Makes a stream from a file descriptor of `qjs:os`.

#### `tmpfile([errorObj])`
Opens a temporary file that is deleted when it is closed. Not on WASI.

#### `in`, `out`, `err`
The streams `stdin`, `stdout` and `stderr`. They cannot be closed.

### Printing

#### `puts(...args)`
Writes the arguments to `std.out`, without spaces and without a newline.

#### `printf(fmt, ...args)`
Writes formatted text to `std.out`, as in C. `%d` and the other integer formats cut a number to 32 bits; `%ld` cuts it to 64 bits.

#### `sprintf(fmt, ...args)`
Returns the formatted text as a string.

### `FILE` objects

#### `close()`
Closes the stream. Returns `0` or `-errno`; for a stream of `popen()`, the exit status as `pclose()` gives it. Throws a `TypeError` for `std.in`, `std.out` and `std.err`.

#### `puts(...args)` {#file-puts}
Writes the arguments as UTF-8, without spaces or a newline.

#### `printf(fmt, ...args)` {#file-printf}
Writes formatted text.

#### `flush()`
Writes out what is still in the buffer.

#### `read(buffer[, position[, length]])` {#file-read}
Reads bytes into an `ArrayBuffer`, starting at byte `position`. Returns how many bytes were read, `0` at the end of the file. `position` is `0` by default, and `length` is the rest of the buffer. A `length` that is too large is cut.

#### `write(buffer[, position[, length]])` {#file-write}
Writes bytes from an `ArrayBuffer` or a string. Returns how many bytes were written. `position` and `length` work as in `read()`.

#### `getline()`
Returns the next line without its newline, or `null` at the end of the file.

#### `readAsString([max_size])`
Reads up to `max_size` bytes, or all the rest, as a UTF-8 string.

#### `readAsArrayBuffer([max_size])`
The same as an `ArrayBuffer`.

#### `getByte()`
Reads one byte. Returns `-1` at the end of the file.

#### `putByte(c)`
Writes one byte. Returns it, or `-1` on error.

#### `seek(offset, whence)`
Moves to another position. `whence` is `std.SEEK_SET` (from the start), `std.SEEK_CUR` (from here) or `std.SEEK_END` (from the end). `offset` is a number or a `BigInt`. Returns `0` or `-errno`.

#### `tell()` / `tello()`
Return the position, as a number or as a `BigInt`.

#### `eof()`
Returns `true` after a read reached the end of the file.

#### `error()` / `clearerr()`
`error()` returns `true` if a read or write failed. `clearerr()` clears that mark and the one for the end of the file.

#### `fileno()`
Returns the file descriptor.

### Errors and environment

#### `Error`
Object with error numbers: `EINVAL`, `EIO`, `EACCES`, `EEXIST`, `ENOSPC`, `ENOSYS`, `EBUSY`, `ENOENT`, `EPERM`, `EPIPE`, `EBADF`.

```js
const [st, err] = os.stat("config.json");
if (err === std.Error.ENOENT)
  console.log("no such file");
else if (err)
  console.log(std.strerror(err));
```

#### `strerror(errno)`
Returns the text for an error number. Pass a positive number: for a function that returns `-errno`, use `std.strerror(-ret)`.

#### `getenv(name)`
Returns an environment variable, or `undefined`.

#### `setenv(name, value)`
Sets an environment variable.

#### `unsetenv(name)`
Removes an environment variable.

#### `getenviron()`
Returns an object with all environment variables.

### HTTP

#### `urlGet(url[, options])`
Downloads `url` with the program `curl`, which has to be installed. The script waits until it is done. Not on WASI.

| Option | Default | Description |
|---|---|---|
| `binary` | `false` | Return an `ArrayBuffer` instead of a string |
| `full` | `false` | Return `{ response, responseHeaders, status }` |

Without `full`, the result is the content for a status from 200 to 299, and `null` for any other. With `full`, `response` is `null` if the server could not be reached; the other two properties are missing then.

## `qjs:os` module

Error numbers come back in one of two ways:

- Functions that return one number return a **negative** error number: `-errno`.
- Functions that return a pair return `[value, err]`, where `err` is `0` or a **positive** error number. Exceptions are `mkdtemp()`, `mkstemp()` and `waitpid()`, as described there.

### Files

#### `open(filename, flags[, mode])`
Opens a file and returns a file descriptor, or `-errno`. `mode` has the permissions of a new file, `0o666` by default.

`flags` combines `O_RDONLY`, `O_WRONLY`, `O_RDWR`, `O_APPEND`, `O_CREAT`, `O_EXCL` and `O_TRUNC`. On Windows there are also `O_BINARY`, which is the default, and `O_TEXT`.

```js
const fd = os.open("log.txt", os.O_WRONLY | os.O_CREAT | os.O_APPEND);
```

#### `close(fd)`
Closes a file descriptor. Returns `0` or `-errno`.

#### `read(fd, buffer, offset, length)`
Reads up to `length` bytes into an `ArrayBuffer`, starting at byte `offset`. Returns how many bytes were read, or `-errno`. Throws a `RangeError` if `offset + length` is beyond the buffer.

#### `write(fd, buffer, offset, length)`
Writes up to `length` bytes from an `ArrayBuffer`. Returns how many bytes were written, or `-errno`. Throws a `RangeError` like `read()`.

#### `seek(fd, offset, whence)` {#os-seek}
Moves the position of a file. `whence` is `std.SEEK_SET`, `std.SEEK_CUR` or `std.SEEK_END`. Returns the new position, as a `BigInt` if `offset` is one.

#### `dup(fd)` / `dup2(oldfd, newfd)`
Copy a file descriptor, as in C. [Unix only](#availability).

#### `pipe()`
Creates a pipe. Returns `[read_fd, write_fd]`, or `null` on error. [Unix only](#availability).

### Folders and paths

#### `stat(path)` / `lstat(path)`
Return `[info, err]`. For a symbolic link, `lstat()` describes the link and `stat()` the file it points to. `lstat()` is [Unix only](#availability).

`info` has the fields `dev`, `ino`, `mode`, `nlink`, `uid`, `gid`, `rdev`, `size`, `blocks` (not on Windows), `atime`, `mtime` and `ctime`. Times are in milliseconds since 1970. `info` is `null` on error.

To find out what a path is, compare `mode & os.S_IFMT` with one of `S_IFREG` (file), `S_IFDIR` (folder), `S_IFCHR`, `S_IFBLK`, `S_IFIFO`, `S_IFSOCK` and `S_IFLNK`. The bits `S_ISUID` and `S_ISGID` exist too. The last four of these constants are missing on Windows.

```js
const [info, err] = os.stat("src");
const isFolder = !err && (info.mode & os.S_IFMT) === os.S_IFDIR;
```

#### `readdir(path)`
Returns `[names, err]`. `names` is an array with the names in a folder, including `"."` and `".."` where the system lists them.

#### `mkdir(path[, mode])`
Creates a folder. `mode` is `0o777` by default and has no effect on Windows. Returns `0` or `-errno`.

#### `remove(filename)`
Deletes a file or an empty folder. Returns `0` or `-errno`.

#### `rename(oldname, newname)`
Renames or moves a file. Returns `0` or `-errno`.

#### `realpath(path)`
Returns `[path, err]` with the full path, without symbolic links. Not on WASI.

#### `getcwd()`
Returns `[path, err]` with the current folder.

#### `chdir(path)`
Changes the current folder. Returns `0` or `-errno`.

#### `utimes(path, atime, mtime)`
Sets the time of the last access and of the last change, in milliseconds since 1970. Returns `0` or `-errno`.

#### `symlink(target, linkpath)`
Creates a symbolic link. Returns `0` or `-errno`. [Unix only](#availability).

#### `readlink(path)`
Returns `[target, err]`. [Unix only](#availability).

#### `mkdtemp([pattern])`
Creates a folder with a unique name that only the current user can open. The letters `XXXXXX` at the end of `pattern` are replaced; if they are missing, they are added. The default is `"tmpXXXXXX"`. Returns `[path, err]`, where `err` is `0` or `-errno`. Not on Windows or WASI.

#### `mkstemp([pattern])`
Creates and opens a file with a unique name. Returns `[path, fd]`, where `fd` is `-errno` on error. The file stays after it is closed. Not on Windows or WASI.

#### `exePath()`
Returns the path of the running program, or `undefined` if the system does not tell.

### Terminal

#### `isatty(fd)`
Returns `true` if `fd` is a terminal.

#### `ttyGetWinSize(fd)`
Returns `[width, height]`, or `null` if `fd` is not a terminal. Not on WASI.

#### `ttySetRaw(fd)`
Switches the terminal to raw mode: keys arrive one by one and are not shown. Not on WASI.

### Timers and time

#### `setTimeout(func, delay)`
Calls `func` once after `delay` milliseconds, at least 1. Returns an id.

#### `setInterval(func, delay)`
Calls `func` again and again, every `delay` milliseconds. Returns an id.

#### `clearTimeout(id)` / `clearInterval(id)`
Cancel a timer. Both work for either kind.

#### `sleepAsync(delay)`
Returns a promise that is fulfilled after `delay` milliseconds:

```js
await os.sleepAsync(500);
```

#### `sleep(delay)`
Stops the whole thread for `delay` milliseconds. Timers and promises wait as well. Returns `0` or `-errno`.

#### `now()`
Returns a time in **microseconds** that only goes forward. Use it to measure how long something takes; it is not the time of day.

#### `cputime()`
Returns the processor time the process has used, in microseconds. Not on Windows or WASI.

### Waiting for files and signals

#### `setReadHandler(fd, func)` / `setWriteHandler(fd, func)`
Call `func` whenever `fd` can be read or written. Each `fd` has one handler of each kind. Pass `null` to remove it.

#### `signal(sig, func)`
Calls `func` when the process receives the signal `sig`. Pass `null` for the default action of the system, or `undefined` to ignore the signal. Only in the main thread.

On all systems: `SIGINT`, `SIGABRT`, `SIGFPE`, `SIGILL`, `SIGSEGV`, `SIGTERM`. Not on Windows or WASI: `SIGQUIT`, `SIGPIPE`, `SIGALRM`, `SIGUSR1`, `SIGUSR2`, `SIGCHLD`, `SIGCONT`, `SIGSTOP`, `SIGTSTP`, `SIGTTIN`, `SIGTTOU`.

#### `kill(pid, sig)`
Sends a signal to a process. Returns `0` or `-errno`. [Unix only](#availability).

### Processes

#### `exec(args[, options])`
Starts a program. `args` is an array with its name and arguments. [Unix only](#availability).

| Option | Default | Description |
|---|---|---|
| `block` | `true` | Wait for the program and return its exit status, or `-signal` if a signal ended it. With `false`, return the process id at once |
| `usePath` | `true` | Look for the program in `PATH` |
| `file` | `args[0]` | The program to start |
| `cwd` | current folder | The folder it runs in |
| `stdin`, `stdout`, `stderr` | those of the script | File descriptors to use |
| `env` | that of the script | Object with the environment variables |
| `uid`, `gid` | unchanged | User and group to run as |
| `groups` | unchanged | Array of further group ids, at most 64 |

If the program cannot be started, the exit status is `127`.

```js
const status = os.exec(["git", "status", "--short"], { cwd: "/tmp/repo" });
```

#### `waitpid(pid, options)`
Waits for a process, as in C. Returns `[ret, status]`: `ret` is the process id or `-errno`, and `status` is the number as the system gives it. With `os.WNOHANG` it does not wait, and `ret` is `0` while the process runs. [Unix only](#availability).

#### `getpid()`
Returns the id of the current process. [Unix only](#availability).

#### `platform`
The name of the system: `"linux"`, `"darwin"`, `"win32"`, `"cygwin"`, `"freebsd"`, `"openbsd"`, `"netbsd"`, `"hurd"`, `"wasi"`, `"js"` (Emscripten) or `"unknown"`.

### Worker threads

#### `new Worker(filename)`
Runs a module in another thread. `filename` is relative to the script that calls it. The worker has its own runtime and shares no objects with the caller: messages are copied, and only a `SharedArrayBuffer` is really shared. A worker cannot start another worker. `Worker` exists only on systems with threads.

```js
// main.js
import * as os from "qjs:os";

const worker = new os.Worker("./sum.js");
worker.onmessage = (e) => {
  console.log("sum:", e.data);
  worker.onmessage = null;   // lets the program end
};
worker.postMessage([1, 2, 3]);
```

```js
// sum.js
import * as os from "qjs:os";

const parent = os.Worker.parent;
parent.onmessage = (e) => {
  parent.postMessage(e.data.reduce((a, b) => a + b, 0));
  parent.onmessage = null;
};
```

#### `worker.postMessage(msg)`
Sends a copy of `msg` to the other side.

#### `worker.onmessage`
The function that receives messages as `{ data }`. A thread stays alive as long as it has such a function. Set it to `null` to stop listening.

#### `Worker.parent`
In a worker: the object to talk to the thread that started it. In the main thread it does not exist.

### Availability

The functions marked *Unix only* are missing on Windows, WASI, tvOS and watchOS: `lstat`, `symlink`, `readlink`, `exec`, `getpid`, `waitpid`, `pipe`, `kill`, `dup`, `dup2` and the constant `WNOHANG`. Test for one before you use it:

```js
if (os.exec) os.exec(["ls"]);
```

## `qjs:bjson` module

Turns values into bytes and back, in the format that the engine uses for bytecode. It corresponds to [`JS_WriteObject()`](../api/eval#JS_WriteObject) and [`JS_ReadObject()`](../api/eval#JS_ReadObject) in C.

```js
const buf = bjson.write({ name: "box", size: [2, 3] });
const copy = bjson.read(buf, 0, buf.byteLength);
```

::: warning Only for data you trust
`bjson.read()` finds damaged data, but it is not made to withstand data from an attacker, least of all with `READ_OBJ_BYTECODE`. The format can change with every version of the engine, so don't use it for files you want to keep.
:::

### `write(obj[, flags])` {#bjson-write}
Returns an `ArrayBuffer`.

| Flag | Description |
|---|---|
| `bjson.WRITE_OBJ_BYTECODE` | Allow functions and modules |
| `bjson.WRITE_OBJ_REFERENCE` | Allow objects that occur more than once or contain themselves |
| `bjson.WRITE_OBJ_STRIP_SOURCE` | Leave out the source text of functions |
| `bjson.WRITE_OBJ_STRIP_DEBUG` | Leave out line numbers and other debug data |

### `read(buf, pos, len[, flags])` {#bjson-read}
Reads the value in the `len` bytes that start at `pos` of an `ArrayBuffer`. Always pass `len`: without it, it is `0` and reading fails. Throws a `RangeError` if the range is beyond the buffer.

| Flag | Description |
|---|---|
| `bjson.READ_OBJ_BYTECODE` | Allow functions and modules |
| `bjson.READ_OBJ_REFERENCE` | Needed for data written with `WRITE_OBJ_REFERENCE` |

A `SharedArrayBuffer` cannot be written or read.
