// Where an error is thrown in a method of an object that compiled code never made, its stack is the same as before the code was compiled.
function lines(f) {
    const seen = new Set();
    for (let i = 0; i < 12000; i++) try { f(i); } catch (e) { seen.add(e.stack.split("\n").slice(e.stack.startsWith("RangeError") ? 1 : 0)[0].replace(/\(.*[\\/]/, "(").trim()); }
    return [...seen].join(" | ");
}
class B { run(i) { if (i >= 0) throw new RangeError("run"); return i; } }
class F { constructor(x) { this.x = x; this.y = 1; } run(i) { if (this.x >= 0) throw new RangeError("run"); return this.y; } }
class Q { constructor(i) { this.i = i; this.init(i); } init() { } }
class S extends Q { f = 1; init(i) { if (i >= 0) throw new RangeError("init"); } }
function P(x) { this.x = x; }
P.prototype.get = function get(i) { if (i >= 0) throw new RangeError("get"); return this.x; };
print("no field:", lines(i => { new B().run(i); }));
print("fields:", lines(i => { new F(i).run(i); }));
print("two objects:", lines(i => { const o = { a: i, b: 2 }, f = new F(o.a); f.run(o.b); return o.a; }));
print("in its constructor:", lines(i => { new S(i); }));
print("a function's:", lines(i => { new P(i).get(i); }));
print("a literal's:", lines(i => { ({ x: i, run(k) { if (k >= 0) throw new RangeError("literal"); return this.x; } }).run(i); }));
print("a native's:", lines(i => { new class C { at(k) { return "x".repeat(-1 - k); } }().at(i); }));
