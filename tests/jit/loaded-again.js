// the same program evaluated many times: its functions are new ones each time, and give the same results however late they are compiled
var text = `(function (seed) {
    function add(a, b) { return a + b; }
    function sum(list, f) { var s = 0; for (var i = 0; i < list.length; i++) s = f(s, list[i]); return s; }
    class Box { constructor(v) { this.v = v; } get twice() { return this.v * 2; } }
    var list = [], out = 0;
    for (var i = 0; i < 200; i++) list.push(new Box(i + seed).twice);
    for (var r = 0; r < 60; r++) out = add(out, sum(list, add));
    return out;
})`;
for (var n = 0; n < 40; n++) {
    var got = (0, eval)(text)(n), want = 60 * (200 * 199 + 400 * n);
    if (got !== want) throw Error("load " + n + ": " + got + " for " + want);
}
// one that stays hot after it waited
var last = (0, eval)(text), t = 0;
for (n = 0; n < 300; n++) t += last(n);
if (t !== 60 * (300 * 200 * 199 + 400 * 299 * 150)) throw Error("last " + t);
print("loaded-again ok");
