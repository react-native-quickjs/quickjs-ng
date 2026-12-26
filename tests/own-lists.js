// Object.keys, values and entries of arrays and plain objects, property descriptors, and async functions that end, throw, wait and are dropped.
var log = typeof console !== "undefined" ? console.log : print, out = [];
var show = x => JSON.stringify(x, (k, v) => v === undefined ? "undef" : typeof v === "symbol" || typeof v === "function" ? String(v) : v);
function all(o) { return show([Object.keys(o), Object.values(o), Object.entries(o)]); }
class K { constructor() { this.b = 1; this.a = "x"; } }
var proto = { inherited: 1 }, big = {}, long = [], hidden = { a: 1, b: 2, c: 3 }, removed = { a: 1, b: 2, c: 3 }, extra = [1, 2], cut = [1, 2, 3, 4], frozen = Object.freeze([1, { a: 2 }]);
for (var i = 0; i < 40; i++) { big["k" + i] = i; long.push(i * 1.5); }
Object.defineProperty(hidden, "b", { enumerable: false }); delete removed.b; extra.name = "n"; cut.length = 2;
var things = [{}, { a: 1 }, { a: 1, b: { c: 2 }, d: null, e: undefined, f: 1.5 }, { z: 1, 3: "three", a: 2, 1: "one" }, new K, Object.create(proto, { own: { value: 5, enumerable: true } }),
    { get g() { return 7; }, h: 8 }, { [Symbol("s")]: 1, t: 2 }, big, long, hidden, removed, extra, cut, frozen, [], [1, , 3], [undefined, null, "s", [1]], "str", 5, function f(a) {}, new Uint8Array(3),
    new Map([[1, 2]]), (function () { return arguments; })(1, 2), new Proxy({ p: 1, q: 2 }, {}), new String("ab"), Object.assign(() => 1, { m: 2 })];
for (var q = 0; q < 40; q++) for (var i = 0; i < things.length; i++) out[i] = all(things[i]);
var e = Object.entries({ a: 1, b: 2 }); e[0][1] = 9; e.push(["c", 3]); e[1].length = 1; out.push(show(e), show(Object.values([[1], [2]]).map(x => x.concat(0))));
function sum(o) { var n = 0; for (var [k, v] of Object.entries(o)) n += v * k.length; for (var v of Object.values(o)) n -= v; return n; }
var held = []; for (var q = 0; q < 3000; q++) { held[q & 63] = Object.entries({ x: { q }, y: [q] }); if (q % 500 === 0) out.push(sum({ aa: q, b: 2 }), show(held[(q + 9) & 63])); }
for (var bad of [null, undefined]) for (var f of [Object.keys, Object.values, Object.entries]) try { f(bad); } catch (x) { out.push(x.name); }
function desc(o, k) { var d = Object.getOwnPropertyDescriptor(o, k); return d && show([Object.keys(d), d]); }
for (var q = 0; q < 3; q++) out.push(desc({ a: 1 }, "a"), desc(hidden, "b"), desc(frozen, 0), desc([1, 2], "length"), desc({ get a() { return 1; } }, "a"), desc({}, "a"), desc("abc", 1), desc(K, "prototype") !== undefined);
var d1 = Object.getOwnPropertyDescriptor({ a: 1 }, "a"), d2 = Object.getOwnPropertyDescriptor({ a: 2 }, "a"); d1.more = 1; delete d1.value; d2.value = "v"; out.push(show([d1, d2]), show(Object.defineProperty({}, "n", d2)));
var wait = v => new Promise(r => r(v)), log2 = [];
async function adds(a, b, ...c) { var s = a; for (var i = 0; i < 5; i++) s += await wait(b + i); return s + c.length; }
async function fails(x) { try { await wait(1); if (x) throw new Error("e" + x); return "fine"; } finally { log2.push("f" + x); } }
async function captures(n) { var fs = []; for (let i = 0; i < n; i++) { await i; fs.push(() => i++ + n); } n += 10; return fs; }
async function wide(n) { var o = [n, n + 1, n + 2]; var [a, b, c] = o, d = a + b, e = b + c, f = await d * e, g = f + a, h = g + b; await null; return a + b + c + d + e + f + g + h; }
async function nothing() { } async function nested(n) { return n ? 1 + await nested(n - 1) : 0; }
async function many(...a) { await 0; return a.length + a[a.length - 1]; }
(async function () {
    for (var q = 0; q < 150; q++) {
        log2.length = 0; var never = adds(1, new Promise(() => { })); (async () => { await new Promise(() => { }); })();
        var r = [await adds(1, 2, 3, 4), await fails(0), await fails(q).catch(e => e.message), (await captures(3)).map(f => f() + f()), await wide(q), await nothing(), await nested(20)];
        r.push(await Promise.all([adds(q, 1), many(...long), many.apply(null, new Array(600).fill(q))]));
    }
    out.push(show(r), show(log2)); log(out.join("\n"));
})();
