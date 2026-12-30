/* What a suspended function has used and can not read again does not stay alive with it: the arguments of a call that is over, for one.
   Only in a build for hosts (QJS_EMBED), and for functions that the interpreter runs. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const refs = {}, keep = [], never = new Promise(() => {});
const note = (name, o) => { (refs[name] ??= []).push(new WeakRef(o)); return o; };
const use = (o) => o.i;
const pause = () => new Promise((ok) => ok()).then(() => {});

function* gen(i) { use(note("generator", { i })); yield 1; yield 2; }
function* reads(i) { const o = note("read later", { i }); yield 1; yield o.i; }
function* caught(i) { const o = note("read by a handler", { i }); try { yield 1; } catch { yield o.i; } }
function* finals(i) { const o = note("read by finally", { i }); try { yield 1; } finally { keep.push(o.i); } }
function* loops(i) { const o = note("read by the next turn", { i }); for (let n = 0; n < 3; n++) { if (n) use(o); yield o === null; } }
function* closes(i) { const o = note("read by a closure", { i }); yield () => o.i; }
async function later(i, p) { use(note("async function", { i })); await p; return 1; }
async function* both(i) { use(note("async generator", { i })); yield 1; yield 2; }

const kept = [];
(function () {
    for (let i = 0; i < 20; i++) {
        const all = [gen, reads, caught, finals, loops, closes].map((f) => f(i));

        kept.push([all, all.map((g) => g.next().value)]);
        keep.push(later(i, never));
        const a = both(i);

        a.next();
        keep.push(a);
    }
})();
await pause();
std.gc();
await pause();
std.gc();
const alive = (name) => refs[name].filter((r) => r.deref() !== undefined).length;
for (const name of ["read later", "read by a handler", "read by finally", "read by the next turn", "read by a closure"])
    assert(alive(name), 20, name);
// a test of leaks, where the build has the repair
if (globalThis.scriptArgs?.[1] === "host") {
    for (const name of ["generator", "async function", "async generator"])
        assert(alive(name), 0, name);
}
(function () {
    kept.forEach(([[g, r, c, f, l, z], first], i) => {
        assert(g.next().value, 2);
        assert(r.next().value, i);
        assert(c.throw(1).value, i);
        f.return();
        assert(keep.at(-1), i);
        l.next();
        assert(l.next().value, false);
        assert(first[5](), i);
    });
})();
