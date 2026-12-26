// for-in: loops over small objects one after another, inside each other, left early, and over objects that change; the object is let go afterwards
function assert(a, b) { if (a !== b) throw Error("got " + String(a) + ", expected " + String(b)); }
function keys(o) { var s = ""; for (var k in o) s += k + "=" + o[k] + ";"; return s; }
function copy(o) { var t = {}, e; for (e in o) Object.prototype.hasOwnProperty.call(o, e) && e !== "key" && (t[e] = o[e]); return t; }
function first(o) { for (var k in o) return k; return "none"; }
function nested(a, b) { var s = ""; for (var k in a) { s += k; for (var j in b) s += j + b[j]; s += a[k]; } return s; }
function drop(o) { var s = ""; for (var k in o) { s += k; if (k === "b") delete o.c; if (k === "a") o.z = 1; } return s; }
function none(o) { var n = 0; for (var k in o) n++; return n; }
var shapes = [{ a: 1, b: 2 }, { key: 1 }, {}, { x: "s", key: 2, y: null }, { a: 1 }, { c: 3, b: 2, a: 1, d: 4 }];
for (var i = 0; i < 4000; i++) {
    assert(keys(shapes[0]), "a=1;b=2;"); assert(keys(shapes[2]), ""); assert(keys(shapes[i % 2]), i % 2 ? "key=1;" : "a=1;b=2;");
    assert(keys(copy(shapes[3])), "x=s;y=null;"); assert(keys(copy({ key: i, v: i })), "v=" + i + ";");
    assert(first(shapes[5]), "c"); assert(first(shapes[2]), "none"); assert(first({ q: 1 }), "q");
    assert(nested(shapes[0], shapes[3]), "axskey2ynull1bxskey2ynull2"); assert(nested(shapes[0], shapes[0]), "aa1b21ba1b22"); assert(nested(shapes[4], shapes[2]), "a1");
    assert(drop({ a: 1, b: 2, c: 3 }), "ab"); assert(none(null), 0); assert(none([1, 2, 3]), 3); assert(none("ab"), 2);
}
Object.prototype.inherited = 1; assert(keys({ a: 1 }), "a=1;inherited=1;"); assert(none({}), 1); delete Object.prototype.inherited; assert(keys({ a: 1 }), "a=1;"); assert(none({}), 0);
function deep(a, b, c) { var s = ""; for (var i in a) { for (var j in b) { for (var k in c) s += i + j + k; for (var l in a) s += l; } if (!Object.prototype.hasOwnProperty.call(a, i) || Object.prototype.hasOwnProperty.call(b, i)) s += "!"; } return s; }
for (i = 0; i < 3000; i++) { assert(deep({ a: 1, b: 2 }, { x: 1, y: 2 }, { p: 1 }), "axpabaypabbxpabbypab"); assert(deep({ a: 1 }, { a: 1 }, { p: 1 }), "aapa!"); }
