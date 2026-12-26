/* Empty arrays that builtins return: made short-lived, and filled, kept and grown afterwards. */
const o = {}, h = Object.create({ inherited: 1 }), kept = [];
Object.defineProperty(h, 'hidden', { value: 1 });
let n = 0;
for (let i = 0; i < 60000; i++) {
    const a = Object.keys(o), b = Object.values(o), c = Object.entries(o), d = Object.keys([]), e = Object.keys(h);
    n += a.length + b.length + c.length + d.length + e.length;
    a.push(i); a.push(i + 1, i + 2);
    b[0] = { i };
    c.unshift(a);
    d.length = 3;
    n += a[2] - a[0] + c[0].length + d.length + (0 in d) + b.length;
    if (i % 500 === 0) kept.push(a, b, c, d, e);
}
let s = 0;
for (const k of kept) s = (s * 31 + JSON.stringify(k).length) | 0;
(globalThis.print || console.log)(n, s, kept.length, kept[1][0].i, Array.isArray(kept[4]), kept[4].concat(1).join());
