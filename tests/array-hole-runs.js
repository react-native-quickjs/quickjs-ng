// runs of holes are stepped over by the array methods, and read as what the prototypes have by the loops
function assert(a, b, m) { if (!Object.is(a, b)) throw Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }
var a = [1, , , 4, , 6, , ,], b = Array(100), i, log;
b[0] = 7; b[50] = 8; b[98] = 9;
function all(x) {
    var r = [], n;
    x.forEach((v, i, o) => { r.push(i + ":" + v); if (o !== x) throw 1; });
    n = x.map((v) => v + 1); r.push(n.length, Object.keys(n).join());
    r.push(x.filter(() => true).join(), x.every((v) => v !== undefined), x.some((v) => v === undefined), x.reduce((p, v, i) => p + "," + i + v), x.reduceRight((p, v, i) => p + "," + i + v), x.reduce((p, v, i) => p + i, ""));
    n = ""; for (var v of x) n += v + ";"; r.push(n);
    return r.join(" ");
}
var ea = all(a), eb = all(b);
assert(ea, "0:1 3:4 5:6 8 0,3,5 1,4,6 true false 1,34,56 6,34,01 035 1;undefined;undefined;4;undefined;6;undefined;undefined;");
for (i = 0; i < 200; i++) { assert(all(a), ea); assert(all(b), eb); }
for (var e of [[, ,], Array(5)]) { try { e.reduce(() => 1); assert(0, 1); } catch (x) { assert(x instanceof TypeError, true); } assert(all2(e), "0 "); }
function all2(x) { var n = 0; x.forEach(() => n++); return n + " " + x.filter(() => 1).join(); }
// the callback fills holes behind and ahead, cuts the array and makes it longer
log = []; var c = [1, , , , 5, , , 8]; c.forEach((v, i) => { log.push(i); if (i === 0) { c[2] = 3; c[9] = 1; } if (i === 4) { c[1] = 1; c.length = 6; } }); assert(log.join(), "0,2,4");
log = []; c = [1, , , 4]; for (var v of c) { log.push(v); if (log.length === 2) c[2] = "x"; if (log.length === 4) c.push(undefined); } assert(log.join(), "1,,x,4,");
// what the prototypes have shows through
Array.prototype[2] = "p"; assert(all(a).slice(0, 15), "0:1 2:p 3:4 5:6"); log = ""; for (v of a) log += v; assert(log, "1undefinedp4undefined6undefinedundefined"); delete Array.prototype[2];
Object.prototype[7] = "q"; assert(all(a).slice(0, 15), "0:1 3:4 5:6 7:q"); delete Object.prototype[7];
class S extends Array {} var s = S.from([1, 2, 3]); delete s[1]; S.prototype[1] = "s"; assert(all(s).slice(0, 11), "0:1 1:s 2:3"); delete S.prototype[1]; assert(all(s).slice(0, 7), "0:1 2:3");
var big = []; big[2 ** 31 + 5] = 1; big.length = 3; big[1] = 4; assert(all2(big), "1 4");
