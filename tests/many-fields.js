import { assert } from "./assert.js";
import { gc } from "qjs:std";

/* Objects have their fields in their own block up to 63 of them, with room for 31, 47 or 63. */
const N = 140, names = Array.from({ length: N }, (_, i) => "f" + i);

function check(o, n, base) {
    let k = 0;
    for (const key in o) {
        assert(key, names[k]);
        assert(o[key], base + k);
        k++;
    }
    assert(k, n);
}

/* one field after the other, by a name that changes */
for (let turn = 0; turn < 3; turn++)
    for (let n = 1; n < N; n++) {
        const o = {};
        for (let i = 0; i < n; i++)
            o[names[i]] = turn + i;
        check(o, n, turn);
    }

/* constructors: some fields in runs, some behind a call, and more from outside */
function make(n, more) {
    let s = "";
    for (let i = 0; i < n; i++)
        s += (i % 9 === 8 ? "last = hold(this); " : "") + `this.f${i} = b + ${i}; `;
    let t = "";
    for (let i = n; i < n + more; i++)
        t += `o.f${i} = b + ${i}; `;
    return new Function(`let last; function hold(o) { return o; } class C { constructor(b) { ${s} } }
        return function (b) { const o = new C(b); ${t} return o; }`)();
}
for (const n of [15, 16, 24, 30, 31, 32, 36, 46, 47, 48, 56, 62, 63, 64, 70])
    for (const more of [0, 1, 7]) {
        const f = make(n, more), kept = [];
        for (let i = 0; i < 3000; i++) {
            const o = f(i);
            if (i % 100 === 0)
                kept.push(o);
        }
        gc();
        kept.forEach((o, i) => check(o, n + more, i * 100));
    }

/* literals with many fields, and fields that go again */
const lit = new Function("b", "return {" + names.slice(0, 50).map((k, i) => `${k}: b + ${i}`).join() + "}");
for (let i = 0; i < 3000; i++) {
    const o = lit(i);
    if (i % 500 === 0) {
        check(o, 50, i);
        const c = { ...o, more: 1 };
        assert(Object.keys(c).length, 51);
        delete o.f49;
        check(o, 49, i);
        for (let k = 49; k < 66; k++)
            o[names[k]] = i + k;
        check(o, 66, i);
    }
}

/* objects as fields: they live as long as the object does */
class Holder { constructor() { for (let i = 0; i < 40; i++) this[names[i]] = { i }; } }
let h;
for (let i = 0; i < 2000; i++)
    h = new Holder();
gc();
for (let i = 0; i < 40; i++)
    assert(h[names[i]].i, i);
