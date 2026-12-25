/* obj[key] with keys that are made at run time: of a property, of none, numbers as text, names of accessors and of what the engine makes late. */
const o = { alpha: 1, beta: 2, 7: "seven", get g() { return this.alpha + 40; } }, big = {};
for (let i = 0; i < 300; i++) big["key" + i] = i;
class K { m() { } static s() { } } const inst = Object.create(Object.create(o)); inst.own = 5;
const arr = [1, 2, 3]; arr.extra = 9;
const str = "hello", prox = new Proxy({}, { get: (t, k) => "p" + String(k) }), args = (function () { return arguments; })(4, 5), ta = new Uint8Array(4);
const cut = (s, i) => (s + "|" + i).split("|")[0];
function read(x, k) { return x[k]; }
const keys = ["alpha", "beta", "7", "g", "own", "key17", "key299", "key300", "nothing here", "", "length", "0", "-0", "1.5", "NaN", "Infinity", "extra", "toString", "constructor", "__proto__", "\u1234x"];
const all = { o, big, inst, arr, str, prox, args, ta, K, fn: read };
let h = 0;
for (const n in all) {
    const out = [];
    for (let i = 0; i < 2500; i++) {
        const v = read(all[n], cut(keys[i % keys.length], i));
        if (i < keys.length) out.push(typeof v === "object" || typeof v === "function" ? typeof v : String(v));
        h = (h * 31 + String(typeof v === "function" || typeof v === "object" ? typeof v : v).length) | 0;
    }
    print(n, out.join());
}
let late = 0;
for (let i = 0; i < 6000; i++) { if (i === 3000) o[cut("appears", i)] = 3; if (i === 4500) delete o[cut("appears", i)]; late += read(inst, cut("appears", i)) || 0; }
print(h, late);
