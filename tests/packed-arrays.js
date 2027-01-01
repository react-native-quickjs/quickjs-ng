// Arrays of many numbers may keep them side by side as ints or doubles. Whatever is done to them has to give what an array of values gives.
import { assert } from "./assert.js";

const N = 200;
function ints(n) { const a = []; for (let i = 0; i < n; i++) a.push(i * 7 - 300); return a; }
function doubles(n) { const a = []; for (let i = 0; i < n; i++) a.push(i * 0.25 - 3.5); return a; }
function filled(n) { const a = new Array(n); for (let i = 0; i < n; i++) a[i] = i ^ 5; return a; }
/* the same elements in an array that holds values: one of them was a string once */
function plain(a) { const r = a.slice(); r[0] = "x"; r[0] = a[0]; return r; }

function sum(a) { let s = 0; for (let i = 0; i < a.length; i++) s += a[i]; return s; }
function sumOf(a) { let s = 0; for (const x of a) s += x; return s; }
function put(a, i, v) { a[i] = v; return a[i]; }
function bump(a, d) { for (let i = 0; i < a.length; i++) a[i] = a[i] + d; }
function swap(a, i, j) { const t = a[i]; a[i] = a[j]; a[j] = t; }
function past(a, i) { return a[i]; }
function has(a, i) { return i in a; }
function same(a, b, what) {
    assert(a.length, b.length, what + ": length");
    for (let i = 0; i < b.length; i++)
        if (!Object.is(a[i], b[i]) || (i in a) !== (i in b))
            throw Error(`${what}: [${i}] is ${String(a[i])}, not ${String(b[i])}`);
}

for (let round = 0; round < 300; round++) {
    for (const make of [ints, doubles, filled]) {
        const a = make(N), b = plain(a);

        same(a, b, "as made");
        assert(sum(a), sum(b));
        assert(sumOf(a), sumOf(b));
        bump(a, 1); bump(b, 1);
        same(a, b, "one more");
        swap(a, 3, 90); swap(b, 3, 90);
        same(a, b, "two change places");
        assert(past(a, N), undefined);
        assert(past(a, N - 1), past(b, N - 1));
        assert(has(a, 5) && !has(a, N), true);
        a.push(5); b.push(5);
        assert(a.pop(), b.pop());
        a.length = 100; b.length = 100;
        same(a, b, "shorter");
        a[100] = 1; b[100] = 1;
        same(a, b, "one added");
    }
}

/* values that an array of ints cannot hold, each to an array of its own */
const odd = [0.5, -0, NaN, 2147483648, -2147483649, Infinity, "s", null, undefined, true, {}, 12n, Symbol.iterator];
for (let round = 0; round < 60; round++) {
    for (const v of odd) {
        for (const make of [ints, doubles]) {
            const a = make(64), b = plain(a);

            assert(Object.is(put(a, 9, v), v), true, "stored: " + String(v));
            put(b, 9, v);
            same(a, b, "with " + String(v));
            put(a, 9, 4); put(b, 9, 4);
            same(a, b, "an int again");
            a.push(v); b.push(v);
            same(a, b, "behind the last " + String(v));
        }
    }
}

/* an element that is taken away, and one of the prototype's in its place */
for (const make of [ints, doubles]) {
    const a = make(64);

    delete a[7];
    assert(past(a, 7), undefined);
    assert(has(a, 7), false);
    Array.prototype[7] = "proto";
    assert(past(a, 7), "proto");
    delete Array.prototype[7];
    a[80] = 3;
    assert(a.length, 81);
    assert(past(a, 70), undefined);
}

/* an array that changes its storage while a loop goes over it */
for (let round = 0; round < 40; round++) {
    const a = ints(64), seen = [];
    let n = 0;

    for (const x of a) {
        seen.push(x);
        if (++n === 10) a[20] = 0.5;
        if (n === 30) a[40] = "text";
    }
    assert(seen[20] === 0.5 && seen[40] === "text" && seen.length === 64, true);
}

/* the methods, each against the same array of values */
const cmp = (x, y) => x - y;
for (const make of [ints, doubles, filled]) {
    const big = make(N);
    const calls = {
        sort: a => a.sort(), sortBy: a => a.sort(cmp), sortDown: a => a.sort((x, y) => y - x), reverse: a => a.reverse(), fill: a => a.fill(3, 5, 60),
        fillHalf: a => a.fill(0.5, 5, 60), fillText: a => a.fill("t", 5, 60), slice: a => a.slice(3, 77), sliceEnd: a => a.slice(-9), concat: a => a.concat(a, 5, [1.5]),
        splice: a => a.splice(4, 9, 1, 2.5), map: a => a.map(x => x * 2), filter: a => a.filter(x => x > 0), copyWithin: a => a.copyWithin(3, 50, 99),
        toSorted: a => a.toSorted(), toSortedBy: a => a.toSorted(cmp), toReversed: a => a.toReversed(), with: a => a.with(3, 0.5), from: a => Array.from(a),
        spread: a => [...a], toSpliced: a => a.toSpliced(2, 3, 9), flat: a => [a, a].flat(), keys: a => Object.keys(a), values: a => Object.values(a),
        entries: a => Object.entries(a).flat(), shift: a => [a.shift(), ...a], unshift: a => [a.unshift(1, 2), ...a],
    };
    for (const [name, f] of Object.entries(calls)) {
        const a = big.slice(), b = plain(big);

        same(f(a), f(b), name);
        same(a, b, name + " leaves");
    }
    const a = big.slice(), b = plain(big);
    for (const x of [a[0], a[77], a[N - 1], 0, -0, NaN, 1e9, 0.25, "0", undefined]) {
        assert(a.indexOf(x), b.indexOf(x));
        assert(a.lastIndexOf(x), b.lastIndexOf(x));
        assert(a.includes(x), b.includes(x));
        assert(a.indexOf(x, 40), b.indexOf(x, 40));
        assert(a.includes(x, -40), b.includes(x, -40));
    }
    assert(a.join(), b.join());
    assert(JSON.stringify(a), JSON.stringify(b));
    assert(Math.max(...a), Math.max(...b));
    assert(a.reduce((s, x) => s + x), b.reduce((s, x) => s + x));
    assert(a.every(x => x < 1e9) && a.some(x => x === b[9]) && a.find(x => x > 0) === b.find(x => x > 0), true);
    assert(a.at(-1), b.at(-1));
    assert(new Float64Array(a).join(), new Float64Array(b).join());
    const f = Object.freeze(big.slice());
    assert(past(f, 9), b[9]);
    let threw = 0;
    try { put(f, 9, 1); } catch { threw = 1; }
    assert(threw, 1);
}

/* sorts of every length, against the order that a comparing function gives */
const up = (x, y) => (x < y ? -1 : x > y ? 1 : 0), text = (x, y) => up(String(x), String(y));
let seed = 1;
function rand(n) { seed = (seed * 48271) % 2147483647; return seed % n; }
const make = {
    few: () => rand(7) - 3, many: () => (rand(2) ? 1 : -1) * rand(2147483647), edge: () => [2147483647, -2147483648, 0, -1][rand(4)],
    half: () => rand(1000) / 2 - 250, huge: () => (rand(3) - 1) * 1e300 * rand(9), zeros: () => [0, -0, 1, -1.5][rand(4)], odd: () => [NaN, 1, 0.5, Infinity][rand(4)],
};
for (const [name, one] of Object.entries(make)) {
    for (const n of [0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 33, 63, 64, 65, 100, 129, 511, 512, 513, 1000]) {
        const a = [], b = [];

        for (let i = 0; i < n; i++) a.push(one());
        for (const x of a) b.push(x);
        b[0] = "x"; if (n) b[0] = a[0]; else b.length = 0;
        if (name !== "odd") {
            same(a.slice().sort((x, y) => x - y), b.slice().sort(up), name + " up " + n);
            same(a.slice().sort((x, y) => y - x), b.slice().sort((x, y) => up(y, x)), name + " down " + n);
            same(a.toSorted((x, y) => x - y), b.toSorted(up), name + " copy " + n);
        }
        same(a.slice().sort(), b.slice().sort(text), name + " as text " + n);
        same(a.toSorted(), b.toSorted(text), name + " copy as text " + n);
        same(a.toReversed(), b.toReversed(), name + " turned " + n);
        same(a.slice().reverse(), b.slice().reverse(), name + " turned in place " + n);
        assert(a.join("-"), b.join("-"));
        for (const x of [a[n >> 1], a[n - 1], 0, NaN]) {
            assert(a.indexOf(x), b.indexOf(x));
            assert(a.lastIndexOf(x), b.lastIndexOf(x));
            assert(a.includes(x), b.includes(x));
        }
    }
}

// what the array methods, loops and copies do with arrays of numbers, called often enough to be compiled, in turn with other arrays
{
    const make = [
        n => Array.from({ length: n }, (_, i) => i - 3), n => Array.from({ length: n }, (_, i) => i / 4 - 3), n => Array.from({ length: n }, (_, i) => "v" + i),
        n => Array.from({ length: n }, (_, i) => i % 7 ? i : { valueOf: () => i }),
    ];
    const each = a => { let s = ""; a.forEach((x, i) => { s += Number(x) + i + ","; }); return s; };
    const use = {
        each, map: a => a.map(x => x + 1).join(), filter: a => a.filter(x => x > 5).join(), reduce: a => a.reduce((p, x) => p + "|" + x), some: a => a.some(x => x == 40),
        reduceRight: a => a.reduceRight((p, x) => p + "|" + x), every: a => a.every((x, i) => i < 39), find: a => String(a.find(x => x > 20)), last: a => String(a.findLast(x => x > 20)),
        of: a => { let s = ""; for (const x of a) s += x; return s; }, at: a => a.at(3) + "," + a.at(-1) + "," + a.at(99), spread: a => [...a, 1].join() + [0, ...a].length,
        pushpop: a => { const b = a.slice(); let s = ""; for (let i = 0; i < 50; i++) { b.push(i); s += b.pop(); } b.push(0.5, -0); return s + b.join() + Object.is(b.pop(), -0) + b.pop(); },
        drain: a => { const b = [...a]; let n = 0; while (b.length) { b.pop(); n++; } return n + "," + b.pop() + b.length; },
        grow: a => { const b = []; for (const x of a) b.push(x); for (let i = 0; i < 9; i++) b[b.length] = i; b.push(1e10); b.push("end"); return b.join(); },
        json: a => JSON.stringify(a), typed: a => new Float64Array(a).join(), bytes: a => new Uint8Array(a).join(), floats: a => Float32Array.from(a).join(),
    };
    // the same elements in an array that cannot be one of numbers
    const plain = a => { const b = a.slice(); b.push({}); b.length = a.length; return b; };
    const want = {}, lists = make.map(f => f(40)), others = lists.map(plain);
    for (const k in use) want[k] = others.map(a => use[k](a));
    for (const mode of [[0], [1], [0, 1], [0, 1, 2], [3, 1]])
        for (const k in use) {
            const f = new Function("use", "return function " + k + "(a){return (" + use[k] + ")(a)}")(use);
            for (let r = 0; r < 300; r++) {
                const i = mode[r % mode.length];
                if (f(lists[i]) !== want[k][i]) throw Error(k + " of list " + i + " is wrong in run " + r);
            }
        }
    // the array changes while a method goes over it
    for (const change of [(a, i) => { if (i === 20) a[25] = "x"; }, (a, i) => { if (i === 20) a.length = 30; }, (a, i) => { if (i === 20) a[25] = 0.5; }, (a, i) => { if (i === 20) delete a[25]; },
                          (a, i) => { if (i < 100) a.push(i); }])
        for (const k of ["forEach", "map", "filter", "every", "find", "findLast", "reduce"]) {
            const run = a => { const seen = []; const cb = k === "reduce" ? (p, x, i, l) => { seen.push(x); change(l, i); return p; } : (x, i, l) => { seen.push(x); change(l, i); return k === "every"; };
                               const r = k === "reduce" ? a.reduce(cb, 0) : a[k](cb); return seen.map(String).join() + "/" + String(r) + "/" + a.length + "/" + (25 in a); };
            const good = run(plain(make[0](40)));
            for (let r = 0; r < 60; r++) if (run(make[0](40)) !== good) throw Error(k + " with a change is wrong in run " + r);
        }
}

// fill makes the elements of an array that has only a length
for (const [v, w] of [[7, 7], [0.5, 0.5], [-0, -0], ["x", "x"], [NaN, NaN]])
    for (const n of [10, 40, 5000]) {
        const a = new Array(n).fill(v), b = new Array(n);
        b.fill(v, 0, 5); b.fill(w, 5); b.length += 2;
        if (a.length !== n || a.some(x => !Object.is(x, v)) || Object.keys(a).length !== n || b.length !== n + 2 || n in b || !Object.is(b[n - 1], w) || b.join("") !== a.join("")) throw Error("fill " + n);
        const c = new Array(n).fill(1, 3);
        if (0 in c || !(3 in c) || c[n - 1] !== 1) throw Error("fill from 3");
    }

// JSON text of arrays of numbers, and stores by index at and behind the end
{
    const edge = [0, -1, 2147483647, -2147483648, 7];
    for (const n of [1, 31, 32, 63, 64, 65, 128, 129, 1000]) {
        const a = [], d = [];
        for (let i = 0; i < n; i++) { a[i] = edge[i % 5]; d[i] = i % 3 ? i / 4 : -i; }
        const text = x => "[" + x.map(String).join(",") + "]";
        if (JSON.stringify(a) !== text(a) || JSON.stringify(d) !== text(d) || JSON.stringify({ a }) !== '{"a":' + text(a) + "}") throw Error("json " + n);
        if (JSON.stringify(a, null, 1) !== "[\n " + a.map(String).join(",\n ") + "\n]") throw Error("json gap " + n);
        if (JSON.stringify(a, (k, v) => typeof v === "number" ? 1 : v) !== text(a.map(() => 1))) throw Error("json replacer " + n);
    }
    const a = Array.from({ length: 100 }, (x, i) => i * 0.5);
    a[3] = NaN; a[4] = Infinity;
    if (!JSON.stringify(a).startsWith("[0,0.5,1,null,null,2.5")) throw Error("json nan");
    a[100] = 1; a[102] = 2;
    if (a.length !== 103 || 101 in a || a[100] !== 1) throw Error("store behind the end");
    const f = Array.from({ length: 100 }, (x, i) => i);
    Object.defineProperty(f, "length", { writable: false });
    f[5] = 50;
    let threw = false;
    try { (function () { "use strict"; f[100] = 1; })(); } catch (e) { threw = e instanceof TypeError; }
    if (!threw || f.length !== 100 || 100 in f || f[5] !== 50) throw Error("length that cannot be written");
    const e = Object.preventExtensions(Array.from({ length: 100 }, (x, i) => i));
    try { (function () { "use strict"; e[100] = 1; })(); threw = false; } catch (x) { threw = x instanceof TypeError; }
    if (!threw || e.length !== 100) throw Error("array that cannot grow");
}

// an array of numbers that is longer than its elements: what it lacks stays absent, and comes from the prototype where that has it
for (const n of [1, 40]) for (const extra of [1, 3, 200]) {
    const a = Array.from({ length: n }, (x, i) => i), full = a.slice(), len = n + extra;
    a.length = len;
    const same = (x, what) => { if (x.length !== len || Object.keys(x).length !== n || n in x || x[n - 1] !== n - 1) throw Error(what + " " + n + " " + extra); };
    same(a.concat(), "concat"); same(a.slice(), "slice"); same(a.map(x => x), "map");
    const two = full.concat(a, full);
    if (two.length !== 2 * n + len || 2 * n in two || two[n + len] !== 0 || Object.keys(two).length !== 3 * n) throw Error("concat of three");
    if ([...a].length !== len || !(n in [...a]) || [...a][n] !== undefined) throw Error("spread");
    if (a.join().length !== full.join().length + extra || a.includes(undefined) !== true || a.indexOf(undefined) !== -1 || a.at(-1) !== undefined) throw Error("read");
    if (JSON.stringify(a) !== "[" + full.join() + ",null".repeat(extra) + "]") throw Error("text");
    const s = a.slice().sort((x, y) => y - x);
    if (s.length !== len || s[0] !== n - 1 || n in s) throw Error("sort");
    const r = a.slice().reverse();
    if (r.length !== len || 0 in r || r[len - 1] !== 0) throw Error("reverse");
    if (a.toSorted().length !== len || a.toReversed()[0] !== undefined || a.with(0, 5)[0] !== 5 || a.with(0, 5).length !== len) throw Error("copies");
    if (new Float64Array(a).length !== len || !Number.isNaN(new Float64Array(a)[n])) throw Error("typed");
    const p = a.slice(); p.push(7);
    if (p.length !== len + 1 || n in p || p[len] !== 7 || p.pop() !== 7 || p.pop() !== undefined || p.length !== len - 1) throw Error("push");
    const u = a.slice(); u.unshift(9);
    if (u.length !== len + 1 || u[0] !== 9 || n + 1 in u || u.shift() !== 9 || u.length !== len) throw Error("unshift");
    const c = a.slice(); c.splice(0, 1);
    if (c.length !== len - 1 || Object.keys(c).length !== n - 1) throw Error("splice");
    let seen = 0;
    for (const x of a) seen += x === undefined;
    a.forEach(() => seen++);
    if (seen !== extra + n) throw Error("walk");
    Array.prototype[n] = 5;
    try { const b = a.concat(); if (!b.hasOwnProperty(n) || b[n] !== 5 || a[n] !== 5 || a.hasOwnProperty(n)) throw Error("prototype"); } finally { delete Array.prototype[n]; }
}
