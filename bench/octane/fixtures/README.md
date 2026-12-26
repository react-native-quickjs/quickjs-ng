# Octane 2.0 — vendored benchmark corpus

Third-party source, unmodified. **Copyright the V8 project authors**, released
under the three-clause BSD licence reproduced at the top of every file. Nothing
in this directory is our code and nothing in it should be edited; if a file here
differs from upstream Octane, that is a defect.

## Why it is vendored

10 MB, so that a number can be reproduced from this repository alone.

## What is here

The 20 raw source files, in the order in which they are loaded:

| group | files |
| --- | --- |
| harness | `base.js` |
| richards | `richards.js` |
| deltablue | `deltablue.js` |
| crypto | `crypto.js` |
| raytrace | `raytrace.js` |
| earleyboyer | `earley-boyer.js` |
| regexp | `regexp.js` |
| splay | `splay.js` |
| navierstokes | `navier-stokes.js` |
| pdfjs | `pdfjs.js` |
| mandreel | `mandreel.js` |
| gbemu | `gbemu-part1.js`, `gbemu-part2.js` |
| codeload | `code-load.js` |
| box2d | `box2d.js` |
| zlib | `zlib.js`, `zlib-data.js` |
| typescript | `typescript.js`, `typescript-input.js`, `typescript-compiler.js` |

These are the **raw** sources. They are not runnable on `qjs-bench` as they
stand, because the stock drivers call `load()`. `../build-octane.mjs` writes
files that run by themselves; `bench.mjs octane` does that and runs them.

## Two things to know before quoting a number from this corpus

**`zlib` returns `NaN` on both QuickJS and Hermes.** That is a corpus defect,
not an engine result. Exclude it rather than counting it as a tie.

**`crypto`'s dispatch count is not bit-deterministic** even in deterministic
mode — three base runs spanned 6.2 M dispatches (MEASURED 2026-07-30). Do not
read a small crypto delta as signal.

`codeload` is deliberately excluded from this project's Octane geomean: it
measures parse-and-compile throughput, and React Native ships precompiled
lazily-loaded bytecode, so the row does not correspond to anything the product
pays.
