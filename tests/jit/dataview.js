// The methods of DataView with known and unknown byte orders, at the ends of the view, of every kind of number, and on buffers that go away.
var log = typeof console !== "undefined" ? console.log : print;
var buf = new ArrayBuffer(64), v = new DataView(buf, 3, 40), u = new Uint8Array(buf), res = [], h = 0;
function add(x) { var s = Object.is(x, -0) ? "-0" : String(x); for (var i = 0; i < s.length; i++) h = (Math.imul(h, 31) + s.charCodeAt(i)) | 0; }
for (var i = 0; i < 64; i++) u[i] = i * 37 + 11;
function get1(d, i) { return [d.getInt8(i), d.getUint8(i)]; }
function get2(d, i) { return [d.getInt16(i), d.getInt16(i, true), d.getUint16(i, false), d.getUint16(i, true)]; }
function get4(d, i) { return [d.getInt32(i), d.getInt32(i, true), d.getUint32(i, undefined), d.getUint32(i, true), d.getFloat32(i), d.getFloat32(i, true)]; }
function get8(d, i) { return [d.getFloat64(i), d.getFloat64(i, true)]; }
function order(d, i, le) { return [d.getInt16(i, le), d.getInt32(i, le), d.getInt32(i, 1), d.getInt32(i, 0)]; }
function put(d, i, x) { d.setInt8(i, x); d.setUint8(i + 1, x); d.setInt16(i + 2, x); d.setUint16(i + 4, x, true); d.setInt32(i + 6, x, true); d.setUint32(i + 10, x, false); return d.setFloat32(i + 14, x); }
function putf(d, i, x) { d.setFloat64(i, x); d.setFloat64(i + 8, x, true); d.setFloat32(i + 16, x, true); return d.getFloat32(i + 16, true); }
function clz(x) { return Math.clz32(x) + 31 - Math.clz32(x | 1); }
function sum(d, n) { var s = 0; for (var i = 0; i < n; i++) { s += d.getUint8(i); s ^= d.getUint16(i & 31, true); } return s; }
function fill(d, n) { for (var i = 0; i < n; i++) d.setInt16(i, i * 3, true); return d.getInt16(n - 1, true); }
var vals = [0, 1, -1, 1.5, -2.75, 255, 256, 65535, 1e9, -1e9, 4294967295, 1e300, -0, NaN, Infinity, 2147483648];
function tryit(f, ...a) { try { add(f(...a)); } catch (e) { add(e.name); } }
for (var q = 0; q < 200; q++) {
    for (var i = 0; i < 32; i++) { get1(v, i).forEach(add); get2(v, i).forEach(add); get4(v, i).forEach(add); get8(v, i).forEach(add); order(v, i, i & 1).forEach(add); }
    for (var x of vals) { add(put(v, 5, x)); add(putf(v, 7, x)); add(clz(x)); for (var i = 0; i < 64; i++) add(u[i]); }
    add(sum(v, 40)); add(fill(v, 38));
    if (q > 100) {
        for (var i of [-1, 39, 40, 41, 1.5, "3", undefined, 2147483647, NaN]) { tryit(get1, v, i); tryit(get2, v, i); tryit(get4, v, i); tryit(get8, v, i); tryit(put, v, i, 7); tryit(putf, v, i, 7); }
        tryit(get1, u, 0); tryit(put, v, 5, "12"); tryit(put, v, 5, {}); tryit(sum, v, 41); tryit(fill, v, 40);
    }
}
// a buffer of another size, one that is empty, and one that was given away
for (var n of [8, 0, 100]) { var w = new DataView(new ArrayBuffer(n)); tryit(sum, w, n); tryit(sum, w, n + 1); tryit(get8, w, 0); }
if (ArrayBuffer.prototype.resize) { var rb = new ArrayBuffer(16, { maxByteLength: 64 }), rv = new DataView(rb); tryit(sum, rv, 16); rb.resize(4); tryit(sum, rv, 16); rb.resize(64); tryit(sum, rv, 40); }
if (ArrayBuffer.prototype.transfer) { var tb = new ArrayBuffer(40), tv = new DataView(tb); tryit(sum, tv, 38); tb.transfer(); tryit(sum, tv, 1); tryit(put, tv, 0, 1); }
log(h);
