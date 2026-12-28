# The tests of the inspector

- `cdp_test.cpp`: unit tests of the agent, built as `cdp-test`.
- `inspector-test.c`: runs one of V8's inspector tests with our agent.
- `v8-tests.py`: runs V8's `test/inspector` with it and compares the output:

```
v8-tests.py --v8 CHECKOUT --test build/inspector-test -j 4 --out DIR [NAME...]
```

A NAME is a part of a test's path, such as `debugger/es6`.

## Expected outputs that we do not imitate

These tests fail on purpose; a name without a folder is one of `debugger/`. Each checks something that only V8
has, or an answer of V8 that is not better than ours. Tests that are not here
and fail show a fault or something that is missing.

| Test | Reason |
| --- | --- |
| `breakpoint-after-side-effect-check-optimized`, `debug-compile-optimized`, `debug-evaluate-repl-mode-optimized`, `debug-optimize`, `loop-interrupt-check` | They print whether V8's optimizing compiler has compiled a function. |
| `debug-breakpoints`, `debug-break-class-fields` | They ask V8 for its own list of break places (`%GetBreakLocations`). |
| `function-source` | It compares with `%FunctionGetScriptSource`. |
| `debug-evaluate-store-over-leaked-tdz-hole` | It makes a value of V8's heap visible to the program (`%LeakHole`). |
| `deserialize-script-id`, `script-on-after-compile-snapshot` | They check what V8 restores from its code cache and its startup snapshot. |
| `set-breakpoint-after-gc` | V8 finds no place as it has thrown the code of the script away. We still find it. |
| `set-variable-value-unallocated` | V8 has not kept the variable and answers "Internal error". We change it. |
| `set-breakpoint-ignore-hint-when-no-location` | V8 lists only one of two scripts, as the other one has no code at the line. A breakpoint by URL has to take hold in each script of that URL. |
| `context-set-unassigned-optimized` | V8 lets `setVariableValue` change a `const`. We answer with an error. |
| `stepping-with-skiplist` | V8 passes over `return x;` when its bytecode has no load for `x`, and stops only at the end. We stop at the statement each time. |
| `es6/debug-scope-default-param-with-eval`, `for-let-hidden-scope-visibility` | They show scopes that V8 makes for itself: one around a parameter with `eval` in it, one for the home object of a method. |
| `scope-chain-outer-scopes` | V8 keeps every variable of evaluated code. We keep those that a function in it uses; the others are unavailable once a function in it is all that is left. |
| `scope-context-sync` | V8 calls the `then` of a returned object, and disposes of `using` variables, while the function is on the stack. It also has left the scope of a class when its static blocks run. |
| `set-breakpoint-on-function-call` | A breakpoint on a function of the engine, such as `Array.prototype.push`. |
| `evaluate-on-call-frame-in-module` | V8 no longer has the values of some variables. We show them. |
| `terminate-execution-on-pause` | V8 forgets that the program is to be ended when an evaluation follows in the same pause. We end it. |
| `eval-without-codegen` | It needs an embedder that forbids `eval` for a context. |
| `es6/debug-promises/reject-with-invalid-reject`, `reject-with-undefined-reject`, `reject-with-throw-in-reject` | V8 calls the constructor of the subclass once more than the specification says. Node 24 prints what we print. |
| `regress/regress-576665616` | It waits for the third time that `console.table(err)` reads `err.name`. V8 reads it for the texts of its previews; the specification asks for one read in `Error.prototype.toString`, and we do no more. |
| `break-on-exception-compiler-errors` | V8 reports syntax errors as caught that nothing catches. |
