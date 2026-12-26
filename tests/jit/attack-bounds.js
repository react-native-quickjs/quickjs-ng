// Bounds checks: indices that overflow, are no integers or go past an end that moves while a loop runs.
const out = [];
function show(v) {
    if (typeof v === "number") return Object.is(v, -0) ? "-0" : String(v);
    if (typeof v === "string") return JSON.stringify(v);
    if (Array.isArray(v)) return "[" + Array.from({ length: Math.min(v.length, 40) }, (_, i) => i in v ? show(v[i]) : "").join() + "]" + v.length;
    if (ArrayBuffer.isView(v)) return v.constructor.name + "[" + Array.from({ length: v.length ?? 0 }, (_, i) => show(v[i])).join() + "]";
    if (v && typeof v === "object") return "{" + Object.keys(v).map((k) => k + ":" + show(v[k])).join() + "}";
    return String(v);
}
// Warms a new copy of the function with ordinary arguments, then gives it each of the others, and ordinary ones again in between.
function attack(name, make, warm, others) {
    for (let i = 0; i < others.length; i++) {
        const f = make();
        for (let k = 0; k < 120; k++) f(...warm());
        const res = [];
        for (let k = 0; k < 3; k++) {
            for (const args of [others[i](), warm()]) {
                try { res.push(show(f(...args)), show(args[0])); } catch (e) { res.push(e.name); }
            }
        }
        out.push(name + "#" + i + " " + res.join(" "));
    }
}
// a new function each time, with code of its own
const fresh = (f) => () => (0, eval)("(" + f + ")");

const edge = [-1, -0, 0.5, NaN, 7, 8, 9, 2147483647, -2147483648, 4294967295, 4294967296, 1e300, -Infinity, "1", "x", null, undefined, true, false, "", 1n];
const plain = () => [1, 2, 3, 4, 5, 6, 7, 8], typed = () => Int32Array.of(1, 2, 3, 4, 5, 6, 7, 8), floats = () => Float64Array.of(1, 2, 3, 4, 5, 6, 7, 8);
for (const [n, a] of [["array", plain], ["ints", typed], ["floats", floats], ["text", () => "abcdefgh"]]) {
    attack(n + " read", fresh((a, i) => a[i]), () => [a(), 3], edge.map((e) => () => [a(), e]));
    attack(n + " read+c", fresh((a, i) => [a[i + 1], a[i - 1], a[i + 2147483647], a[(i + 1) | 0], a[i >>> 0], a[i & 7], a[~i]]), () => [a(), 3], edge.map((e) => () => [a(), typeof e === "bigint" ? 0 : e]));
    attack(n + " loop to n", fresh((a, n) => { let s = 0; for (let i = 0; i < n; i++) s += a[i]; return s; }), () => [a(), 8], [9, 12, -1, NaN, "9", 8.5, null].map((e) => () => [a(), e]));
    attack(n + " loop down", fresh((a, i) => { let s = 0; for (; i >= -2; i--) s += a[i] === undefined ? 100 : 1; return s; }), () => [a(), 3], [9, 2.5, -1].map((e) => () => [a(), e]));
    attack(n + " step", fresh((a, i, d) => { let s = ""; for (let k = 0; k < 4; k++, i += d) s += a[i] + ","; return s; }), () => [a(), 0, 1], [[2147483646, 1], [-2147483647, -1], [0, 0.25], [7, 1], [0, -1]].map((e) => () => [a(), ...e]));
}
for (const [n, a] of [["array", plain], ["ints", typed], ["floats", floats]]) {
    attack(n + " write", fresh((a, i, v) => { a[i] = v; return a.length; }), () => [a(), 3, 1], edge.filter((e) => e !== 2147483647 && e !== 4294967295).map((e) => () => [a(), e, 5]));
    attack(n + " write value", fresh((a, i, v) => { a[i] = v; a[i + 1] += v; return a[i]; }), () => [a(), 3, 1], [1.5, NaN, -0, 2147483648, 4294967297, "7", null, undefined, true].map((e) => () => [a(), 2, e]));
    attack(n + " callback in loop", fresh((a, f) => { let s = ""; for (let i = 0; i < a.length; i++) { s += a[i] + ","; f(a, i); s += a[i] + ";"; } return s; }), () => [a(), () => {}],
        [(a, i) => { if (i === 3) a.length = 4; }, (a, i) => { if (i === 2) a.length = 0; }, (a, i) => { if (Array.isArray(a) && a.length < 12) a.push(i); }, (a, i) => { if (i === 1) a[i] = { valueOf: () => 1 }; },
         (a, i) => { if (!Array.isArray(a) && i === 3) structuredCloneDetach(a); }, (a, i) => { if (i === 0 && Array.isArray(a)) { delete a[5]; a[1] = 0.5; } }].map((f) => () => [a(), f]));
    attack(n + " cached length", fresh((a, f) => { let s = 0; for (let i = 0, n = a.length; i < n; i++) { if (i === 4) f(a); s += a[i] === undefined ? 1000 : +a[i]; a[i] = i; } return s; }), () => [a(), () => {}],
        [(a) => { a.length = 5; }, (a) => { a.length = 0; }, structuredCloneDetach].map((f) => () => [a(), f]));
}
function structuredCloneDetach(a) { if (ArrayBuffer.isView(a)) a.buffer.transfer(); else a.splice(2); }
// buffers that change size under a view
const grown = (n) => { const b = new ArrayBuffer(n, { maxByteLength: 256 }); const v = new Int32Array(b); for (let i = 0; i < v.length; i++) v[i] = i + 1; return v; };
attack("resizable", fresh((v, f) => { let s = ""; for (let i = 0; i < 12; i++) { s += v[i] + ","; if (i === 2) f(v); v[i] = 9; } return s + v.length; }), () => [grown(32), () => {}],
    [(v) => v.buffer.resize(8), (v) => v.buffer.resize(0), (v) => v.buffer.resize(64), (v) => v.buffer.transfer(), (v) => v.buffer.resize(13)].map((f) => () => [grown(32), f]));
attack("fixed view of resizable", fresh((v, f) => { let s = ""; for (let i = 0; i < 6; i++) { if (i === 2) f(v); s += v[i] + ","; } return s + v.length + v.byteOffset; }),
    () => [new Int32Array(new ArrayBuffer(32, { maxByteLength: 64 }), 8, 4), () => {}], [(v) => v.buffer.resize(16), (v) => { v.buffer.resize(16); v.buffer.resize(32); }].map((f) => () => [new Int32Array(new ArrayBuffer(32, { maxByteLength: 64 }), 8, 4), f]));
const views = () => new DataView(new ArrayBuffer(16));
for (const kind of ["Int8", "Uint8", "Int16", "Uint16", "Int32", "Uint32", "Float32", "Float64"])
    attack("view " + kind, fresh((0, eval)(`(v, i, le) => { v.set${kind}(i, 77, le); return v.get${kind}(i, le); }`)), () => [views(), 4, true],
        [[-1, 1], [16, 1], [15, 0], [13, null], [9, undefined], [2147483647, 1], [-2147483648, 0], [4294967296, 1], [NaN, 1], [0.9, ""], ["3", 1], [8, 0], [null, true], [undefined, 0]].map((e) => () => [views(), ...e]));
attack("view, offset runs code", fresh((v, o) => v.getInt32(o)), () => [views(), 4], [() => { const v = views(); return [v, { valueOf() { v.buffer.transfer(); return 0; } }]; }]);
attack("typed store runs code", fresh((v, o) => { v[1] = o; return v.length; }), () => [typed(), 4], [() => { const v = typed(); return [v, { valueOf() { v.buffer.transfer(); return 5; } }]; }]);
attack("charCodeAt", fresh((s, i) => [s.charCodeAt(i), s.charAt(i), s.at(i), s.codePointAt(i), s[i]]), () => ["abcdefgh", 3], edge.filter((e) => typeof e !== "bigint").flatMap((e) => [() => ["abcdefgh", e], () => ["\ud83d\ude00x", e]]));
attack("arguments", fresh(function (i) { return [arguments[i], arguments[i + 1], arguments.length]; }), () => [0, 1], edge.filter((e) => typeof e !== "bigint").map((e) => () => [e, 5]));
attack("push and pop", fresh((a, n) => { for (let i = 0; i < n; i++) a.pop(); a.push(1); return [a[0], a[n], a.length]; }), () => [plain(), 2], [() => [plain(), 20], () => [[], 1], () => [[, , 1], 3]]);
attack("fill, copyWithin, subarray", fresh((a, i, j) => { a.fill(7, i, j); a.copyWithin(i, j); return (a.subarray ? a.subarray(i, j) : a.slice(i, j)).length; }), () => [typed(), 2, 4], [[-1, 99], [NaN, 4294967296], [5, 2], [-99, -1], [2147483647, -2147483648]].flatMap((e) => [() => [typed(), ...e], () => [plain(), ...e]]));

console.log(out.join("\n"));
