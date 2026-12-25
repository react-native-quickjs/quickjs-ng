// Loops over typed arrays that are done several elements at a time: every kind of element with every other, all short lengths, starts and offsets
// that are not known before, arrays that overlap, values that do not fit, and sums that overflow.
const print = globalThis.print ?? console.log;
const kinds = [Uint8ClampedArray, Int8Array, Uint8Array, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array];
const odd = [0, -0, 1, -1, 0.5, 1.5, 2.5, -0.5, 127, 128, 255, 256, -129, 32767, 32768, 65535, 65536, 2 ** 31 - 1, 2 ** 31, -(2 ** 31), -(2 ** 31) - 1, 2 ** 32, 2 ** 53, 1e300, -1e300, Infinity, -Infinity, NaN, 254.5, 255.5, 3.7, -3.7];
let hash = 0;
const f8 = new Float64Array(1), i8 = new Int32Array(f8.buffer);
const mix = x => { f8[0] = x !== x ? NaN : x; if (x !== x) hash = (hash * 31 + 7) | 0; else hash = (hash * 31 + i8[0] * 17 + i8[1]) | 0; };
const all = a => { for (let i = 0; i < a.length; i++) mix(a[i]); };
const fill = (K, n, wide) => { const a = new K(n); for (let i = 0; i < n; i++) a[i] = wide ? odd[i % odd.length] : (i * 37 + 11) % 251 - (K === Int8Array || K === Int16Array || K === Int32Array ? 100 : 0); return a; };
const L = 48, warm = 60;
// each body gets its own function, so that it sees one kind of array only
const run = (name, body, D, S, wide, k = 3) => {
  const f = new Function("d", "s", "n", "k", "o", "let t = 0;\n" + body + "\nreturn t;"), d = new D(L * 2), s = fill(S, L * 2, wide), before = hash;
  for (let r = 0; r < warm; r++) f(d, s, 40, k, 0);
  for (let n = 0; n <= 40; n++) { d.fill(0); mix(f(d, s, n, k, 0)); all(d); mix(f(d, s, n, k, 5)); all(d); }
  mix(f(d, s, 33, -k, 7)); all(d);
  if (globalThis.SHOW) print(name, D.name, S.name, hash);
  return before !== hash;
};
for (const D of kinds) for (const S of kinds) for (const wide of [false, true]) {
  run("copy", "for (let i = 0; i < n; i++) d[i] = s[i];", D, S, wide);
  run("sum", "for (let i = 0; i < n; i++) d[i] = s[i] + k;", D, S, wide);
  run("half", "for (let i = 0; i < n; i++) d[i] = s[i] * 0.5 + 1;", D, S, wide);
}
print("kinds", hash);
const ints = [Int8Array, Uint8Array, Int16Array, Uint16Array, Int32Array];
for (const D of [Int32Array, Uint8Array, Uint8ClampedArray, Int16Array]) for (const S of ints) for (const wide of [false, true]) {
  run("scale", "for (let i = 0; i < n; i++) d[i] = (s[i] * 3 + 128) >> 2;", D, S, wide);
  run("bits", "for (let i = 0; i < n; i++) d[i] = ((s[i] ^ 255) & 0x7f7f) | (s[i] << 3);", D, S, wide);
  run("shift", "for (let i = 0; i < n; i++) d[i] = (s[i] >>> 1) - (s[i] >> 3);", D, S, wide);
  run("inplace", "for (let i = 0; i < n; i++) d[i] = d[i] + s[i];", D, S, wide);
  run("place", "for (let i = 0; i < n; i++) d[o + i] = s[i + o] ^ k;", D, S, wide);
  run("ahead", "for (let i = 0; i < n; i++) d[i] = s[i + 1] - s[i];", D, S, wide);
  run("start", "for (let i = o; i < n; i++) d[i] = s[i] + 1;", D, S, wide);
  run("two", "for (let i = 0, j = o; i < n; i++, j++) d[i] = s[j]; ", D, S, wide);
  run("down", "let j = 9; for (let i = 0; i < n; i++) { d[i] = s[i]; j += 3; } t = j;", D, S, wide);
}
print("ints", hash);
for (const S of ints) for (const wide of [false, true]) {
  run("add", "for (let i = 0; i < n; i++) t += s[i];", Int32Array, S, wide);
  run("wrap", "for (let i = 0; i < n; i++) t = (t + s[i]) | 0;", Int32Array, S, wide);
  run("xor", "for (let i = 0; i < n; i++) t ^= s[i];", Int32Array, S, wide);
  run("and", "t = -1; for (let i = 0; i < n; i++) t &= s[i] | k;", Int32Array, S, wide);
  run("both", "let u = k; for (let i = 0; i < n; i++) { t += s[i] & 15; u |= s[i]; } t = t * 7 + u;", Int32Array, S, wide);
  run("near", "t = 2147483600; for (let i = 0; i < n; i++) t += s[i];", Int32Array, S, wide);
}
print("sums", hash);
for (const D of [Float64Array, Float32Array, Int32Array, Uint8Array, Uint8ClampedArray, Int16Array]) for (const S of [Float64Array, Float32Array, Uint8Array, Int32Array]) for (const wide of [false, true]) {
  run("cut", "for (let i = 0; i < n; i++) d[i] = (s[i] * 0.299 + 0.5) | 0;", D, S, wide);
  run("saxpy", "for (let i = 0; i < n; i++) d[i] = d[i] + k * s[i];", D, S, wide, 1.25);
  run("root", "for (let i = 0; i < n; i++) d[i] = Math.sqrt(Math.abs(s[i])) / -k;", D, S, wide, 1.5);
  run("round", "for (let i = 0; i < n; i++) d[i] = Math.floor(s[i] * 0.7) - Math.ceil(s[i] * 0.3) + Math.trunc(s[i] * 1.1);", D, S, wide);
  run("minus", "for (let i = 0; i < n; i++) d[i] = -(s[i] * 1.5);", D, S, wide);
}
print("doubles", hash);
// the same memory under two names
const over = (body, A, B, gap) => {
  const f = new Function("d", "s", "n", body), g = new Function("d", "s", "n", body), a = new Float64Array(64), b = new Float64Array(64);
  for (let r = 0; r < warm; r++) f(new A(a.buffer, 0, 32), new B(b.buffer, 0, 32), 32);
  for (let i = 0; i < 64; i++) a[i] = i * 1.25 - 7;
  const x = new A(a.buffer, 64 + gap * A.BYTES_PER_ELEMENT, 24), y = new B(a.buffer, 64, 24); f(x, y, 24); f(y, x, 23);
  const c = new Float64Array(64); for (let i = 0; i < 64; i++) c[i] = i * 1.25 - 7;
  g(new A(c.buffer, 64 + gap * A.BYTES_PER_ELEMENT, 24), new B(c.buffer, 64, 24), 24); g(new B(c.buffer, 64, 24), new A(c.buffer, 64 + gap * A.BYTES_PER_ELEMENT, 24), 23);
  if (A !== Float32Array) all(new Uint8Array(a.buffer));     // the bits of a NaN are not fixed
  let bad = 0; const p = new Uint8Array(a.buffer), q = new Uint8Array(c.buffer); const P = new Float64Array(a.buffer), Q = new Float64Array(c.buffer);
  for (let i = 0; i < p.length; i++) bad += p[i] !== q[i] && !(A === Float32Array && P[i >> 3] !== P[i >> 3] && Q[i >> 3] !== Q[i >> 3]); return bad;
};
let bad = 0;
for (const [A, B] of [[Float64Array, Float64Array], [Int32Array, Int32Array], [Uint8Array, Uint8Array], [Uint8Array, Int32Array], [Int16Array, Uint8Array], [Float32Array, Float64Array]])
  for (let gap = -8; gap <= 9; gap++) { bad += over("for (let i = 0; i < n; i++) d[i] = s[i] + 1;", A, B, gap); bad += over("for (let i = 1; i < n; i++) d[i] = d[i - 1] + s[i];", A, B, gap); }
print("overlap", hash, bad);
