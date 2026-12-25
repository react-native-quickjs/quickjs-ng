// element accesses that meet plain arrays and one kind of typed array, then others too
function sum(a, n) { let s = 0; for (let i = 0; i < n; i++) s += a[i]; return s; }
function mix(a) { let d = 0; for (let c = 0; c < 64; c++) d = a[c & 15] = (a[(c + 1) & 15] >>> 3 ^ a[(c + 9) & 15] + d) | 0; return d; }
function set(a, i, v) { a[i] = v; return a[i]; }
const kinds = [Uint32Array, Int32Array, Float64Array, Uint8Array, Int16Array, Uint8ClampedArray, Float32Array];
const from = i => (i * 2654435761) | 0;
for (const T of kinds) {
    const g = new Function("sum", "mix", "set", "return [" + sum + "," + mix + "," + set + "]")();
    const want = [], got = [];
    for (let r = 0; r < 400; r++) {
        const p = Array.from({ length: 16 }, (_, i) => from(i + r)), t = new T(p), q = Array.from(t);
        const a = r & 1 ? t : q;
        got.push(g[0](a, 16), g[2](a, r & 15, r * 1.5), g[2](a, 3, -7));
        if (T === Int32Array || T === Uint32Array) got.push(g[1](a) | 0);
        const c = Array.from(r & 1 ? new T(p) : q0(new T(p)));
        want.push(c.reduce((x, y) => x + y, 0), put(r & 1 ? new T(1) : [0], 0, r * 1.5), put(r & 1 ? new T(1) : [0], 0, -7));
        if (T === Int32Array || T === Uint32Array) want.push(ref(r & 1 ? new T(p) : Array.from(new T(p)), r));
    }
    for (let i = 0; i < want.length; i++) if (!Object.is(want[i], got[i])) throw new Error(T.name + " at " + i + ": " + got[i] + " not " + want[i]);
}
function q0(t) { return Array.from(t); }
function put(a, i, v) { a.fill(v); return a[i]; }
function ref(a, r) {
    a.fill(r * 1.5, r & 15, (r & 15) + 1); a.fill(-7, 3, 4);
    let d = 0;
    for (let c = 0; c < 64; c++) { const x = a.at((c + 1) & 15) >>> 3 ^ a.at((c + 9) & 15) + d; d = x | 0; a.fill(d, c & 15, (c & 15) + 1); }
    return d | 0;
}
// now a third kind, an object, a string, and places that are not there
const odd = [new Int8Array([1, 2, 3]), { 0: 1, 1: 2, 2: 3 }, "123", [1, , 3], new Uint32Array([4294967295, 1, 2])];
let text = "";
for (let r = 0; r < 300; r++) for (const o of [new Uint32Array([r, 1, 2]), [r, 1, 2]]) sum(o, 3);
for (let r = 0; r < 60; r++) for (const o of odd) text = String(sum(o, 3)) + ":" + String(sum(o, 4)) + " " + text.slice(0, 80);
console.log(text);
