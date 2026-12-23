/* A call that goes on in an optimized program at a loop has its `this`, its function and its new.target once: nothing keeps them afterwards. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const refs = [];
const body = "let t = 0; for (let i = 0; i < 5000; i++) { if (i < 0) t += USE; t++; } try { t++; } catch { t = 1; } return t;";
function call(source, how) {
    const f = (0, eval)(source.replace("BODY", body));
    refs.push([source, new WeakRef(f), new WeakRef(how(f))]);
}
for (const use of ["this.g", "new.target", "f", "(() => this)()"]) {
    const src = (s) => s.replace("BODY", body.replace("USE", use));
    call(src("(function f(n) { BODY })"), (f) => { const o = { f }; assert(o.f(0), 5001); return o; });
    call(src("(function f(n) { 'use strict'; BODY })"), (f) => { const o = { f }; assert(o.f(0), 5001); return o; });
    call(src("(function f(n) { this.a = 1; BODY })"), (f) => new f(0));
}
call("({ f(n) { " + body.replace("USE", "super.x") + " } })", (o) => { assert(o.f(0), 5001); return o; });

await null;
for (let i = 0; i < 3; i++) {
    std.gc();
    await null;
}
for (const [source, f, o] of refs) {
    assert(f.deref(), undefined, source);
    assert(o.deref(), undefined, source);
}
