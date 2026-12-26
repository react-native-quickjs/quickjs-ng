// The length of typed arrays read by compiled code: arrays with a length of their own, of a class of the program, with another prototype, over a
// buffer that shrinks, objects that only inherit from a typed array's prototype, and a getter that is replaced while the code is in use.
function eq(a, b, m) { if (a !== b) throw new Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }
function len(a) { return a.length; }
function count(a) { var n = 0; for (var i = 0; i < a.length; i++) n += a[i]; return n; }
function any(a) { return a.length; }
var f = new Float64Array([1, 2, 3]), k;
for (k = 0; k < 3000; k++) { eq(len(f), 3, "plain"); eq(count(f), 6, "sum"); }
class My extends Float64Array { get length() { return 40; } }
class Plain extends Float64Array { }
var own = new Float64Array(4), other = new Float64Array(5), fake = Object.create(Float64Array.prototype);
Object.defineProperty(own, "length", { value: 77 });
Object.setPrototypeOf(other, { length: "none" });
function fails(o) { try { len(o); } catch (e) { return e instanceof TypeError; } return false; }
for (k = 0; k < 300; k++) {
    eq(len(new My(2)), 40, "class with a getter"); eq(len(new Plain(2)), 2, "class"); eq(len(own), 77, "own"); eq(len(other), "none", "other prototype");
    eq(fails(fake), true, "not a typed array"); eq(len(f), 3, "plain again");
}
var all = [new Int8Array(1), new Uint8Array(2), new Uint8ClampedArray(3), new Int16Array(4), new Uint16Array(5), new Int32Array(6), new Uint32Array(7), new Float32Array(8), new Float64Array(9), [1, 2], "abc"];
for (k = 0; k < 500; k++) { var s = 0; for (var i = 0; i < all.length; i++) s += any(all[i]); eq(s, 50, "all kinds"); }
if (ArrayBuffer.prototype.resize) {
    var buf = new ArrayBuffer(80, { maxByteLength: 160 }), view = new Int32Array(buf), part = new Int32Array(buf, 40, 10);
    function sizes(a, b) { return a.length * 100 + b.length; }
    for (k = 0; k < 3000; k++) {
        if (k % 100 === 99) buf.resize(k % 200 === 99 ? 40 : 80);
        eq(sizes(view, part), buf.byteLength === 80 ? 2010 : 1000 + part.length, "resized");
    }
}
var shrink = new Int32Array(new ArrayBuffer(40)), before = len(shrink);
if (ArrayBuffer.prototype.transfer) { shrink.buffer.transfer(); eq(len(shrink), 0, "without a buffer"); }
function watched(a) { var n = 0; for (var i = 0; i < 5; i++) n += a.length; return n; }
var u = new Uint16Array(6);
for (k = 0; k < 3000; k++) eq(watched(u), 30, "before the change");
var base = Object.getPrototypeOf(Uint16Array.prototype), d = Object.getOwnPropertyDescriptor(base, "length");
Object.defineProperty(base, "length", { get: function () { return 1000; }, configurable: true });
for (k = 0; k < 300; k++) eq(watched(u), 5000, "a getter of the program");
Object.defineProperty(base, "length", d);
for (k = 0; k < 300; k++) eq(watched(u), 30, "put back");
Object.defineProperty(Uint16Array.prototype, "length", { value: 2, configurable: true });
for (k = 0; k < 300; k++) eq(watched(u), 10, "nearer");
delete Uint16Array.prototype.length;
for (k = 0; k < 300; k++) eq(watched(u), 30, "gone again");
