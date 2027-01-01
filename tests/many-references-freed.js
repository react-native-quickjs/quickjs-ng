// A value that had more references than a count of 16 bits holds is freed like any other when they are gone: by counting, as part of a cycle, and when only the
// search of the whole heap finds it.
import * as std from "qjs:std";
import * as os from "qjs:os";

function check(ok, what) { if (!ok) throw Error(what); }

function many(make, n) {
    const o = make(), ref = new WeakRef(o), list = [];
    for (let i = 0; i < n; i++) list.push(o);
    return [ref, list];
}
function cycle(make, n) {
    const [ref, list] = many(make, n);
    ref.deref().list = list;
    return ref;
}
const kinds = {
    object: () => ({ a: 1 }),
    array: () => [1, 2, 3],
    function: () => { let v = 0; return () => ++v; },
    map: () => new Map([[1, {}]]),
};
const refs = [];
function one(k, n) {
    let [ref, list] = many(kinds[k], n);
    for (let i = 0; i < n; i++) list[i] = null;
    refs.push([k + " " + n, ref]);
    [ref, list] = many(kinds[k], n);
    list.length = n >> 1;
    for (let i = 0; i < n; i++) list[i] = ref.deref();
    refs.push([k + " again " + n, ref]);
    refs.push([k + " cycle " + n, cycle(kinds[k], n)]);
}
function all() {
    for (const n of [20000, 32767, 32768, 33000, 49152, 70000, 200000]) for (const k in kinds) one(k, n);
}
all();
await new Promise((r) => os.setTimeout(r, 0));
std.gc();
await new Promise((r) => os.setTimeout(r, 0));
std.gc();
const left = refs.filter(([, r]) => r.deref() !== undefined).map(([name]) => name);
check(left.length === 0, "not freed: " + left.join(", "));
