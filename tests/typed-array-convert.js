// A typed array made from, or set from, one of another kind takes each number as a single store would.
var log = typeof print === "function" ? print : console.log, T = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array], bad = 0, h = 0;
if (typeof Float16Array === "function") T.push(Float16Array);
var src = [0, 1, -1, 127, 128, 255, 256, -129, 32768, 65535, 65536, -2147483648, 2147483647, 4294967295, 4294967296, 0.5, 1.5, 2.5, -0.5, 254.5, 1e10, -1e10, 1e18, 9.3e18, -9.3e18, 1e25, NaN, Infinity, -Infinity, -0, 2 ** 53, 1e-320, 3.999999999];
for (var n = 0; n < 40; n++) src.push((n * 7919.37 - 1e5) * (n & 1 ? 1 : 1e7));
for (var S of T) for (var D of T) {
  var a = new S(src), one = new D(a.length); for (var i = 0; i < a.length; i++) one[i] = a[i];
  var sub = a.subarray(3, 41), b = new D(a), c = new D(a.length + 2), d = new D(sub); c.set(a, 1);
  for (i = 0; i < a.length; i++) { if (!Object.is(b[i], one[i]) || !Object.is(c[i + 1], one[i])) bad++; if (i < d.length && !Object.is(d[i], one[i + 3])) bad++; h = (h * 31 + (one[i] | 0)) | 0; }
  if (c[0] !== 0 || c[a.length + 1] !== 0 || d.length !== 38) bad++;
  var buf = new ArrayBuffer(256), x = new S(buf, 0, 16), y = new D(buf, 8, 16); for (i = 0; i < 16; i++) x[i] = i * 3 - 7; var want = Array.from(x); y.set(x); var w2 = new D(want); for (i = 0; i < 16; i++) if (!Object.is(y[i], w2[i])) bad++;
}
for (var p of [[BigInt64Array, Int32Array], [Float64Array, BigUint64Array]]) try { new p[0](new p[1](2)); log("no error"); } catch (e) { log(e.name); }
log(new Uint32Array(new Uint8Array(0)).length, new Float32Array(new Int16Array([1, -2])).join(), new Uint8Array(new Uint8ClampedArray([300, -5])).join(), bad, h);
