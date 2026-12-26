// A DataView whose buffer was given away reads and writes nothing: neither the bytes that are another buffer's now, nor those that were freed.
function sum(d, n) { var s = 0; for (var i = 0; i < n; i++) s += d.getUint8(i); return s; }
function sum4(d, n) { var s = 0; for (var i = 0; i < n; i += 4) s += d.getInt32(i, true); return s; }
function fill(d, n, x) { for (var i = 0; i < n; i++) d.setUint8(i, x); return n; }
var ways = [(b) => b.transfer(), (b) => b.transferToFixedLength(), (b) => b.transfer(24), (b) => b.transfer(0)], out = [];
function once(way) {
    var b = new ArrayBuffer(40), d = new DataView(b, 4, 32), r = [];
    fill(d, 32, 7); r.push(sum(d, 32), sum4(d, 32));
    var c = way(b);
    try { r.push(sum(d, 32)); } catch (e) { r.push(e.name); }
    try { r.push(sum4(d, 32)); } catch (e) { r.push(e.name); }
    try { r.push(fill(d, 32, 9)); } catch (e) { r.push(e.name); }
    r.push(c.byteLength, new Uint8Array(c).join(""));
    return r.join();
}
var keep = new DataView(new ArrayBuffer(400));
for (var i = 0; i < 400; i++) { fill(keep, 400, i & 63); sum(keep, 400); sum4(keep, 400); }
for (var k = 0; k < 50; k++) for (var way of ways) { var r = once(way); if (k === 0) out.push(r); else if (out.indexOf(r) < 0) out.push("later: " + r); }
console.log(out.join("\n"));
