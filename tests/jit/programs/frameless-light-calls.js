// Compiled code without a frame of its own names the interpreter's frame below it as its caller. The small functions that it calls get
// their frames above every activation that is still alive, not where the callees of that frame start.
function leaf(a, b) { try { return a.x + b; } finally { a.n++; } }          // stays in the interpreter for its first calls
function make(i) { return new Function("a", "b", "var c = a.x + b, d = c * 2, e = d - c; return e + " + i + " - " + i + ";"); }
function inner(o, f, k) { return f(o, k) + f(o, k + 1); }
function outer(o, f, g, k) { var p = o.x + k, q = inner(o, f, k), r = inner(o, g, p); return p + q + r + f(o, q) + g(o, r); }
function run(fs, n) {
    var o = { x: 1, n: 0 }, s = 0;
    for (var i = 0; i < n; i++) {
        var f = fs[i % fs.length], g = fs[(i * 7 + 3) % fs.length];
        s = (s + f(o, i) + outer(o, f, g, i & 15) + g(o, s & 7)) % 1000003;
    }
    return s;
}
function expect(fs, n) {
    var s = 0, h = (b) => 1 + b;
    for (var i = 0; i < n; i++) {
        var k = i & 15, p = 1 + k, q = h(k) + h(k + 1), r = h(p) + h(p + 1);
        s = (s + h(i) + p + q + r + h(q) + h(r) + h(s & 7)) % 1000003;
    }
    return s;
}
var fs = [], bad = 0;
for (var i = 0; i < 300; i++) fs.push(make(i));
fs.push(leaf);
// called by a function of the engine, so that `run` is entered from C
[2000, 3000, 20000, 500].forEach(function (n) { var a = run(fs, n), b = expect(fs, n); if (a !== b) { bad++; print("run", n, a, b); } });
print(bad === 0 ? "ok" : "FAIL");
