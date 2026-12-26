// the empty string added on either side: a string stays itself, everything else is converted, and what is appended later changes nobody else's text
function assert(a, b) { if (a !== b) throw Error("got " + String(a) + ", expected " + String(b)); }
function left(v) { return "" + v; }
function right(v) { return v + ""; }
function grow(v) { var s = "" + v; s += "!"; s += "?"; return s + "|" + v; }
function strings(v) { return "" + v; }
var o = { valueOf: function () { return 7; }, toString: function () { return "t"; } }, log = 0, long = "0123456789".repeat(40), rope = long + long.slice(1), sym = 0;
var vals = ["", "a", "abc\u4e2d", 1, -0, 1.5, true, null, undefined, o, 12n, long, rope], want = vals.map(function (v) { return `${typeof v === "object" && v ? 7 : v}`; });
for (var i = 0; i < 3000; i++) {
    var k = i % vals.length;
    assert(left(vals[k]), want[k]); assert(right(vals[k]), want[k]);
    if (typeof vals[k] === "string") { assert(grow(vals[k]), want[k] + "!?|" + want[k]); assert(strings(vals[k]), want[k]); }
    if (i % 500 === 0) { try { left(Symbol("x")); } catch (e) { sym += e instanceof TypeError; } }
}
assert(sym, 6); assert(rope.length, 799); assert(strings(5), "5");
