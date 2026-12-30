/* Strings that are put together from parts of every short length, at every place of the memory; and builtins that compiled code asks directly. */
function same(a, b, what) {
    if (!Object.is(a, b))
        throw Error(what + ": got " + String(a) + ", expected " + String(b));
}
const letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_$".repeat(5);
/* one character after the other */
const slow = (...parts) => { const l = []; for (const p of parts) for (const c of String(p)) l.push(c); return l.join(""); };
const two = (a, b) => a + b, three = (a, b, c) => `${a}${b}${c}`, five = (a, b, c, d, e) => a + b + c + d + e, cut = (s, a, b) => s.slice(a, b), sub = (s, a, b) => s.substring(a, b);
const grow = (n, s) => { let r = ""; for (let i = 0; i < n; i++) r += s; return r; };
const kept = [];
const lengths = [0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 47, 48, 49, 64, 100, 255, 256, 300];

for (let round = 0; round < 3; round++) {
    for (const n of lengths)
        for (const m of lengths) {
            const a = cut(letters, round, round + n), b = cut(letters, 5 + round, 5 + round + m);
            same(a.length + b.length, n + m, "lengths");
            same(two(a, b), slow(a, b), "two parts " + n + " " + m);
            same(three(a, "/", b), slow(a, "/", b), "three parts " + n + " " + m);
            same(three(b, n - m, a), slow(b, n - m, a), "a number between " + n + " " + m);
            same(sub(two(a, b), n, n + m), b, "the second one again");
            kept.push(two(b, a));
        }
    for (const v of [0, 9, 10, 99, 100, 12345, 99999, 100000, 999999999, 1000000000, 2147483647, -1, -10, -2147483648]) {
        same(two("n", v), slow("n", v), "a text and " + v); same(two(v, "n"), slow(v, "n"), v + " and a text");
        same(three(v, v, v), slow(v, v, v), "three times " + v); same(five(v, "-", v, "-", v), slow(v, "-", v, "-", v), "joined " + v);
    }
    for (const v of [true, false, null, undefined, 1.5, -0.25, 1e21, NaN, -0, 1e-7, "\u4e2d", "\u00e9"])
        same(three("<", v, ">"), slow("<", v, ">"), "with " + String(v)), same(five(v, "a", v, "b", v), slow(v, "a", v, "b", v), "often " + String(v));
    for (const n of [1, 5, 16, 17, 40, 300])
        for (const s of ["x", "xy", "0123456789abcde", "0123456789abcdef", "0123456789abcdefg", "\u00ff"])
            same(grow(n, s), slow(...Array(n).fill(s)), "added " + n + " times"), kept.push(grow(n, s));
}
/* what was made above is as it was */
for (const k of kept)
    same(k, slow(k), "one that was kept");

/* Array.isArray, Boolean, Reflect.apply, Object.getOwnPropertySymbols */
const isArray = v => Array.isArray(v), truth = v => Boolean(v), apply = (f, t, l) => Reflect.apply(f, t, l), applied = (f, t, l) => f.apply(t, l);
const sum = (function () { "use strict"; return function sum(...l) { let s = this === undefined ? 0 : this.base; for (const v of l) s += v; return s; }; })();
function count(a, b) { return arguments.length + ":" + a + b; }
const revoked = Proxy.revocable([], {}); revoked.revoke();
for (let k = 0; k < 400; k++) {
    same([[], [1], {}, null, undefined, 1, "a", new Proxy([], {}), new Proxy({}, {}), new Uint8Array(1), Array.prototype].map(isArray).join(), "true,true,false,false,false,false,false,true,false,false,true", "isArray");
    same([0, 1, -0, NaN, "", "0", null, undefined, {}, [], 0n, 1n, Symbol.iterator, 0.5, false, true].map(truth).join(), "false,true,false,false,false,true,false,false,true,true,false,true,true,true,false,true", "Boolean");
    same(typeof new Boolean(false) + Boolean(new Boolean(false)) + Boolean(), "objecttruefalse", "new Boolean");
    same(apply(sum, { base: 1 }, [2, 3]), 6, "Reflect.apply"); same(applied(sum, { base: 1 }, [2, 3]), 6, "apply"); same(applied(sum, { base: 1 }), 1, "apply without a list");
    same(applied(sum, { base: 1 }, null), 1, "apply with null");
    same(apply(count, null, [1]), "1:1undefined", "fewer arguments"); same(apply(count, null, [1, 2, 3]), "3:12", "more arguments");
    same(apply(count, null, { length: 2, 0: "x" }), "2:xundefined", "a list that is no array"); same(apply(count, null, [, 5]), "2:undefined5", "a hole");
    same(apply(Math.max, null, [1, 5, 3]), 5, "a builtin"); same(apply(sum.bind({ base: 7 }, 1), null, [2]), 10, "a bound function");
    const many = Array.from({ length: 200 }, (_, j) => j); same(apply(sum, undefined, many), 19900, "many arguments");
    if (k % 100 === 99) {
        for (const [f, what] of [[() => isArray(revoked.proxy), "a revoked proxy"], [() => apply(sum, null), "no list"], [() => apply({}, null, []), "no function"], [() => apply(sum, null, 5), "a number as the list"]]) {
            let e; try { f(); } catch (x) { e = x; }
            same(e instanceof TypeError, true, what);
        }
    }
}
const s1 = Symbol("one"), plain = { a: 1, b: 2 }, marked = { a: 1, [s1]: 2 }, list = [1];
same(Object.getOwnPropertySymbols(plain).length, 0, "no symbols"); same(Object.getOwnPropertySymbols(marked)[0], s1, "a symbol"); same(Object.getOwnPropertySymbols(list).length, 0, "an array");
list[s1] = 1; same(Object.getOwnPropertySymbols(list)[0], s1, "an array with one"); delete marked[s1]; same(Object.getOwnPropertySymbols(marked).length, 0, "deleted");
same(Object.getOwnPropertySymbols("text").length + Object.getOwnPropertySymbols(new Proxy(marked, {})).length, 0, "others");
class P { #x = 1; static has(o) { return #x in o; } } same(Object.getOwnPropertySymbols(new P()).length, 0, "a private name");
