// Whole buffers through a DataView in a loop, with a byte order that is known only when it runs; the smaller and larger of two numbers, chosen in loops.
const S = [["Int8", 1], ["Uint8", 1], ["Int16", 2], ["Uint16", 2], ["Int32", 4], ["Uint32", 4], ["Float32", 4], ["Float64", 8]], out = [];
const fill = S.map(([n, b]) => new Function("v", "size", "o", `for (var i = 0; i < size; ++i) v.set${n}(i * 14 + ${b}, i * i, o);`));
const sum = S.map(([n, b]) => new Function("v", "size", "o", `var s = 0, x = 0; for (var i = 0; i < size; ++i) { var y = v.get${n}(i * 14 + ${b}, o); s += y; x ^= y; } return s + "," + x;`));
function note(s) { if (s !== out[out.length - 1]) out.push(s); }
for (let k = 0; k < 400; k++) {
    const v = new DataView(new ArrayBuffer(14 * 101)), o = k % 50 < 25;
    note(S.map((_, i) => { fill[i](v, 100, o); return sum[i](v, 100, o) + "/" + sum[i](v, 100, !o); }).join());
}
function low(a, b) { let s = 0; for (let i = 0; i < a.length; i++) { const x = Math.min(a[i], b[i]), y = Math.max(a[i], 7); s += x * 2 + y; if (x === y) s++; } return s; }
function clamp(a, lo, hi) { let r = 0; for (let i = 0; i < a.length; i++) { const x = a[i] < lo ? lo : a[i] > hi ? hi : a[i]; r = r * 3 + x | 0; } return r; }
function bothWays(a) { let n = 0, s = 0; for (let i = 1; i < a.length; i++) { const less = a[i] < a[i - 1], m = less ? a[i] : a[i - 1]; s += m; if (less) n++; } return s + "," + n; }
const A = Array.from({ length: 200 }, (_, i) => i * 7919 % 211 - 100), B = Array.from({ length: 200 }, (_, i) => i * 104729 % 199 - 90);
const I = [Int32Array.from(A), Int32Array.from(B)], D = [A.map((x) => x + 0.5), B.map((x, i) => i === 77 ? NaN : i === 78 ? -0 : x + 0.25)];
for (let k = 0; k < 600; k++) for (const [a, b] of k < 300 ? [[A, B]] : [[A, B], I, D]) note([low(a, b), clamp(a, -20, 30), bothWays(a), clamp(b, 0, 9)].join());
(typeof print === "function" ? print : console.log)(out.join("\n"));
