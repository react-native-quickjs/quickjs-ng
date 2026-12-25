/* An array pattern whose targets are properties does not step an iterator
   again after it has reported its end. */
import { assert } from "./assert.js";

function iter(n) {
    let i = 0;
    const o = { steps: 0, closed: 0, [Symbol.iterator]() { return this; },
                next() { o.steps++; return i < n ? { done: false, value: ++i } : { done: true, value: 9 }; },
                return() { o.closed++; return {}; } };
    return o;
}
const o = {};
const forms = [
    (i) => { [o.a, o.b, o.c] = i; return [o.a, o.b, o.c]; },
    (i) => { [o["a"], o[String("b")], o.c] = i; return [o.a, o.b, o.c]; },
    (i) => { [o.a, o.b, ...o.c] = i; return [o.a, o.b, o.c[0]]; },
    (i) => { for ([o.a, o.b, o.c] of [i]); return [o.a, o.b, o.c]; },
    (i) => { let x; [x, o.b, o.c = undefined] = i; return [x, o.b, o.c]; },
    (i) => { try { throw i; } catch (e) { [o.a, o.b, o.c] = e; } return [o.a, o.b, o.c]; },
];
for (let round = 0; round < 4; round++) {
    forms.forEach((f, k) => {
        for (let n = 0; n < 6; n++) {
            const it = iter(n), rest = k === 2;
            assert(f(it).join(), [1, 2, 3].map((v) => v <= n ? v : undefined).join());
            assert(it.steps, rest ? n + 1 : Math.min(n + 1, 3));
            assert(it.closed, !rest && n >= 3 ? 1 : 0);
        }
    });
}
/* an array that grows after its end was seen */
const a = [1], t = { set p(v) { a.push(7); } };
[o.a, t.p, o.b] = a;
assert(o.a, 1);
assert(o.b, undefined);
