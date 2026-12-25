// Allocations and calls that saved code does by a routine the file has once: arrays, objects with their fields, homes of captured variables, C functions
// of each kind, and functions known only when they are called; with exceptions, too few and too many arguments, and values that live long.
let sum = 0, n = 0;
function add(v) { n++; sum = (sum * 31 + (typeof v === "number" ? v | 0 : String(v).length + String(v).charCodeAt(0))) | 0; }

const kept = [];
function arrays(i, a) {
    const p = [i], q = [i, a], r = [a, i, null], s = [1, 2, 3, i], t = [i, i, a, a, 5], u = [a, 1.5, i, q, r, s], v = [1, 2, 3, 4, 5, 6, i], w = [p, q, r, s, t, u, v, a];
    if (i % 37 === 0) kept.push(w);
    q.push(i);
    r[2] = p;
    return p.length + q.length + r[1] + s[3] + t.length + u[4][1] + v[6] + w[5][3][1].x + w.length;
}
class Point { constructor(x, y) { this.x = x; this.y = y; } }
function objects(i) {
    const a = { x: i }, b = { x: i, y: a }, c = { a, b, c: i + 0.5, d: "d" + (i & 7) }, d = { a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: i, h: a, i: b, j: c }, e = new Point(i, d);
    if (i % 41 === 0) kept.push(e);
    a.x++;
    b.z = d;
    return a.x + b.y.x + c.c + c.d.length + d.g + d.j.b.z.g + e.y.i.x;
}
function cells(i) {
    let c = i, d = { v: i };
    const up = () => ++c, get = () => c + d.v;
    up(); up();
    d = { v: 7 };
    if (i % 43 === 0) kept.push(get);
    return get() + up();
}
const re = /b(\d+)/g, m = new Map([[1, "one"], ["k", 2]]), str = "ab12b3";
function natives(i) {
    let r = Math.max(i, 3) + Math.min(i, 2, 1) + Math.hypot(3, 4) + Math.atan2(0, i + 1);
    r += str.indexOf("b", 2) + str.lastIndexOf("b") + m.size + (m.get(1) || "").length + (m.get("k") | 0) + parseInt("12px", 10);
    re.lastIndex = 0;
    r += re.exec(str)[1].length + re.lastIndex + Object.keys({ a: 1, b: i }).length + String.fromCharCode(65 + i % 26).length;
    m.set("k", 2);
    r += new Array(i % 5).length + new Date(5).getTime() + Number("7") + Reflect.ownKeys({ z: 1 }).length + Symbol.prototype.toString.call(Symbol("q")).length;
    re.lastIndex = i & 3;
    return r + re.lastIndex;
}
const fns = [
    a => a, (a, b) => a + (b === undefined ? 100 : b), (a, b, c) => a + b + (c === undefined ? 1 : c), function () { return arguments.length; }, (...r) => r.length + r[0], Math.abs, Math.max,
    function (a) { return this === undefined || typeof this === "object" ? a : -1; }, ((x, y) => x * 2).bind(null, 4), new Proxy(a => a + 1, {}), class { static f() {} }.f || Math.min, a => { if (a % 16 === 9) throw new RangeError("r" + a); return a; },
];
function direct(f, a) { return f(a, 2); }
function direct1(f, a) { return f(a); }
function direct0(f) { return f(); }
function direct5(f, a) { return f(a, 1, 2, 3, 4); }
function direct_this(o, a) { return o.g(a, 3); }
const holders = fns.map(g => ({ g, k: 1 }));
function calls(i) {
    let r = 0;
    for (let k = 0; k < fns.length; k++) {
        try {
            const v = [direct(fns[k], i), direct1(fns[k], i), direct0(fns[k]), direct5(fns[k], i), direct_this(holders[k], i)];
            for (const x of v) r += x === undefined || x !== x ? 13 : Number(x);
        } catch (e) { r += e.message.length; }
    }
    return r;
}
function thrown(i) {
    let r = 0;
    for (const f of [() => null(), () => JSON.parse("{" + i), () => new Array(-1), () => "x".repeat(-1), () => i(), () => new Uint8Array(4).set([1, 2, 3, 4, 5]), () => Reflect.construct(1), () => decodeURIComponent("%"), () => [i, i].reduce(0)])
        try { r += f(); } catch (e) { r += e instanceof TypeError ? 1 : e instanceof RangeError ? 2 : e instanceof SyntaxError ? 3 : 4; }
    return r;
}
for (let i = 0; i < 9000; i++) {
    const a = { x: i & 255 };
    add(arrays(i, a));
    add(objects(i));
    add(cells(i));
    add(natives(i));
    if (i % 3 === 0) add(calls(i));
    if (i % 5 === 0) add(thrown(i));
}
let live = 0;
for (const k of kept)
    live += typeof k === "function" ? k() : Array.isArray(k) ? k[7].x + k[6][6] + k[1][2] + k[5][3][0] : k.x + k.y.j.c + k.y.i.y.x;
print("ok " + sum + " " + n + " " + live);
