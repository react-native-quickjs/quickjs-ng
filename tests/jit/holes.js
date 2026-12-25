// Copying, walking and searching arrays with holes, arguments, sets and maps gives what the plain steps of the language give.
let bad = 0, n = 0;
const H = {};               // stands for a hole
const show = a => Array.isArray(a) ? "[" + Array.from({length: a.length}, (x, i) => Object.hasOwn(a, i) ? show(a[i]) : "-").join() + "]" + a.length : Object.is(a, -0) ? "-0" : typeof a === "string" ? JSON.stringify(a) : String(a);
const same = (a, b, what) => { n++; a = show(a); b = show(b); if (a !== b && bad++ < 9) print("differs", what, a, b); };
const make = (l, len) => { const a = []; l.forEach((x, i) => { if (x !== H) a[i] = x; }); a.length = len ?? l.length; return a; };
const slow = a => new Proxy(a, {});             // takes the general way
const arrays = [make([1, H, 3]), make([H, H, 3, H]), make([1, 2, 3], 8), make([H, H, H]), make([]), make([1.5, H, "x", {}.a]), make(Array.from({length: 40}, (x, i) => i % 7 ? H : "s" + i), 50), [1, 2, 3], ["a"]];

function each() {
    for (const a of arrays) {
        const p = slow(a);
        for (const [s, e] of [[], [0], [1], [0, 2], [2, 9], [-2], [1, -1], [5, 3], [3, 40]].map(x => x)) same(a.slice(s, e), Array.prototype.slice.call(p, s, e), "slice " + s + " " + e);
        for (const b of arrays) { same(a.concat(b), Array.prototype.concat.call([], ...[a, b].map(slow)), "concat"); same(b.concat(7, a, [], 8), Array.prototype.concat.call([], slow(b), 7, p, [], 8), "concat more"); }
        same([...a], [...p], "spread"); same([0, ...a, 9, ...a], [0, ...p, 9, ...p], "spread twice"); same(Array.from(a), Array.from(p), "from");
        const w = [], v = []; for (const x of a) w.push(x); for (const x of p) v.push(x); same(w, v, "for-of");
        for (const m of ["map", "filter", "forEach", "some", "every", "find", "findIndex", "findLast", "findLastIndex"]) {
            const l1 = [], l2 = [];
            same(a[m]((x, i) => { l1.push(i, x); return m === "every" || i === 3; }), Array.prototype[m].call(p, (x, i) => { l2.push(i, x); return m === "every" || i === 3; }), m); same(l1, l2, m + " calls");
        }
        same(a.reduceRight((s, x, i) => s + "," + i + x, ""), Array.prototype.reduceRight.call(p, (s, x, i) => s + "," + i + x, ""), "reduceRight");
        for (let i = -1; i < 12; i++) same(i in a, Reflect.has(p, String(i)), "in " + i);
        same(a.indexOf(3), Array.prototype.indexOf.call(p, 3), "indexOf"); same(a.includes(undefined), Array.prototype.includes.call(p, undefined), "includes");
        same(a.slice().reverse(), Array.prototype.reverse.call(slow(a.slice())), "reverse"); same(a.join(), Array.prototype.join.call(p), "join");
        const c = a.slice(), d = a.slice(); same(c.splice(1, 2, "n"), Array.prototype.splice.call(slow(d), 1, 2, "n"), "splice"); same(c, d, "splice rest");
        c.push(5); d[d.length] = 5; same(c, d, "push after"); if (c.length > 1) { c[0] = 1; d[0] = 1; delete c[1]; delete d[1]; same(c, d, "fill"); }
    }
}
for (let i = 0; i < 60; i++) each();

const [plain, shared, inside] = new Function(`
function plain() { return Array.prototype.slice.call(arguments, 1); }
function shared(a, b) { a = 10; const r = Array.prototype.slice.call(arguments); arguments[1] = 20; return r.concat(b); }
function inside() { arguments[1] = "w"; delete arguments[0]; arguments.length = 3; return [0 in arguments, 1 in arguments, 9 in arguments, typeof arguments.callee, Object.prototype.toString.call(arguments), [...arguments].length, Array.prototype.slice.call(arguments)]; }
return [plain, shared, inside];`)();       // never strict
function strict() { "use strict"; return Array.prototype.slice.call(arguments, 0, 2); }
for (let i = 0; i < 3000; i++) {
    if (i % 100 !== 0) { plain(1, 2, i); shared(1, 2, 3); inside(1, 2); strict(i, 2, 3); continue; }
    same(plain(1, 2, 3), [2, 3], "arguments"); same(plain(), [], "arguments"); same(shared(1, 2, 3), [10, 2, 3, 20], "mapped"); same(shared(1), [10, undefined], "mapped, one");
    same(inside(1, 2), [false, true, false, "function", "[object Arguments]", 3, make([H, "w", H])], "arguments changed"); same(strict(1, 2, 3), [1, 2], "strict");
}

const set = new Set([1, "a", 2.5, null]), map = new Map([[1, "x"], ["k", {}.a], [NaN, 3]]);
for (let i = 0; i < 400; i++) {
    set.delete(1); set.add(1); map.delete(1); map.set(1, "y");
    same([...set], ["a", 2.5, null, 1], "set"); same([0, ...set.values(), ...set], [0, "a", 2.5, null, 1, "a", 2.5, null, 1], "set twice"); same([...set.entries()][1], [2.5, 2.5], "set entries");
    same([...map], [["k", undefined], [NaN, 3], [1, "y"]], "map"); same([...map.keys()], ["k", NaN, 1], "keys"); same([...map.values()], [undefined, 3, "y"], "values"); same(Array.from(map.values()), [undefined, 3, "y"], "from values");
    const it = set.values(); it.next(); it.next(); same([...it], [null, 1], "rest"); same([...it], [], "nothing left"); same(it.next().done, true, "over");
    const k = map.keys(); same(Array.from(k), ["k", NaN, 1], "from keys"); map.set("late", 1); same(k.next().done, true, "over for good"); map.delete("late");
    const e = new Set(); same([...e], [], "empty"); same([...new Set([1]).values()], [1], "one");
    const z = new Set([1, 2, 3]).values(); z.next(); same(Array.from(z, x => x * 2), [4, 6], "from with a function");
}
const sparse = []; sparse[100000] = 1; sparse[5] = undefined;
const ta = new Uint8Array(4), low = Object.create({3: 1}, {1: {get() { throw 1; }}});
for (let i = 0; i < 300; i++) {
    same([5 in sparse, 6 in sparse, 100000 in sparse, 100001 in sparse], [true, false, true, false], "sparse"); same([3 in ta, 4 in ta, -1 in ta, "1.5" in ta], [true, false, false, false], "typed");
    same([1 in low, 2 in low, 3 in low, 0 in "x".constructor.prototype, 1 in Object("ab"), 2 in Object("ab")], [true, false, true, false, true, false], "objects");
}
for (const f of ["NFC", "NFD", "NFKC", "NFKD"]) for (let c = 0; c < 0x320; c++) { const s = "a" + String.fromCharCode(c) + "z"; same(s.normalize(f), (s + "\u4e00").normalize(f).slice(0, -1), f + " " + c.toString(16)); }

// `arguments` can have an index behind its elements, which is an ordinary property then
const behind = new Function("const P = { value: 0, writable: false, enumerable: true, configurable: false }; Object.defineProperty(arguments, 0, P); Object.defineProperty(arguments, 3, P); const w = []; for (const k in arguments) w.push(k); return [w.join(), 0 in arguments, 3 in arguments, 4 in arguments].join();");
for (let i = 0; i < 300; i++) same(behind(), "0,3,true,true,false", "behind the elements");
same(Function("Object.defineProperty(arguments, 0, { value: 0, enumerable: true }); let w = ''; for (const k in arguments) w += k; return w;")(), "0", "no elements");

// from here on the prototypes have elements
class Sub extends Array {} const sub = Sub.from([1, , 3]);
same(sub.slice(1) instanceof Sub, true, "species"); same([...make([1, H, 3])], [1, undefined, 3], "before");
Array.prototype[1] = "proto"; const h = make([1, H, 3], 4);
same(h.slice(0, 2), [1, "proto"], "slice, prototype"); same([...h], [1, "proto", 3, undefined], "spread, prototype"); same(h.concat([5]), Object.assign(make([1, "proto", 3, H, 5])), "concat, prototype"); same(1 in h, true, "in, prototype"); same(3 in h, false, "in, prototype");
{ const w = []; for (const x of h) w.push(x); same(w, [1, "proto", 3, undefined], "for-of, prototype"); } same(h.map(x => x), make([1, "proto", 3, H]), "map, prototype"); delete Array.prototype[1];
if (bad) throw new Error(bad + " of " + n + " differ");
print("ok", n);
