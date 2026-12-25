// Methods read from objects of several shapes and called at once, and tests whose truth value several ways lead to.
function Base(n) { this.n = n; this.hits = 0; }
Base.prototype.step = function (x) { this.hits++; return this.n + x; };
Base.prototype.odd = function () { return (this.n & 1) != 0 || this.n == 4; };
function Double(n) { this.n = n; this.hits = 0; this.two = 2; }
Double.prototype = Object.create(Base.prototype);
Double.prototype.step = function (x) { this.hits++; return this.n * this.two + x; };
function Same(n) { this.zero = 0; this.n = n; this.hits = 0; }      // Base's own method, another shape
Same.prototype = Object.create(Base.prototype);
function Thrower(n) { this.n = n; this.a = 1; this.hits = 0; }
Thrower.prototype = Object.create(Base.prototype);
Thrower.prototype.step = function (x) { this.hits++; if (x % 97 == 96) throw new Error("t" + x); return -x; };
function Holder(t) { this.t = t; this.last = null; }
Holder.prototype.run = function (x) { return this.t.step(x); };                     // a tail call
Holder.prototype.run2 = function (x) { var r = this.t.step(x); this.last = r; return r + 1; };
Holder.prototype.isOdd = function () { return this.t.odd(); };

function all(hs, turns) {
    var s = 0, caught = 0, odd = 0;
    for (var i = 0; i < turns; i++) {
        var h = hs[i % hs.length];
        try {
            s = (s + h.run(i) + h.run2(i)) | 0;
        } catch (e) {
            caught++;
            s ^= e.message.length;
        }
        if (h.isOdd()) odd++;
        else if (!h.isOdd() && i % 5 == 0) odd += 2;
    }
    return [s, caught, odd].join();
}
var hs = [new Holder(new Base(3)), new Holder(new Double(4)), new Holder(new Same(6)), new Holder(new Thrower(7))];
console.log(all(hs, 30000));
console.log(hs.map(function (h) { return h.t.hits + ":" + h.last; }).join(" "));
// a fifth shape, then another method in place of one that was built in
hs.push(new Holder({ n: 1, step: function (x) { return x & 3; }, odd: function () { return 0; } }));
console.log(all(hs, 5000));
Double.prototype.step = function (x) { return 1000 + x; };
console.log(all(hs, 5000));
Object.defineProperty(Same.prototype, "step", { get: function () { return function () { return 5; }; } });
console.log(all(hs, 5000));

// the object changes its shape, or the method, while the callee runs
function A() { this.k = 1; }
A.prototype.go = function (o) { if (o.at == 9000) this.extra = 5; return this.k + (this.extra | 0); };
function B() { this.j = 0; this.k = 2; }
B.prototype.go = function (o) { if (o.at == 12000) A.prototype.go = function () { return -1; }; return this.k; };
function swap(a, b, n) {
    var s = 0, o = { at: 0 };
    for (var i = 0; i < n; i++) { o.at = i; var q = i & 1 ? a : b; s += q.go(o); s += q.k; }
    return s;
}
console.log(swap(new A(), new B(), 20000));

// loops with a call: what is known of `this` at both ends of the loop
function List() { this.cur = null; this.count = 0; }
List.prototype.walk = function (h) {
    this.cur = h;
    while (this.cur != null) { this.count++; this.cur = this.cur.go2(this); if (this.count == 5000) this.late = this.count; }
    return this.count;
};
function N1(next) { this.next = next; } N1.prototype.go2 = function (l) { l.count += 1; return this.next; };
function N2(next) { this.x = 1; this.next = next; } N2.prototype.go2 = function (l) { if (l.count % 1000 == 7) l["p" + l.count] = 1; return this.next; };
var h = null;
for (var i = 0; i < 40; i++) h = i % 3 ? new N1(h) : new N2(h);
var l = new List(), t = 0;
for (i = 0; i < 300; i++) t += l.walk(h);
console.log(t, l.late, Object.keys(l).length);

// truth values
function kinds(v, w, C) {
    var r = 0;
    if (v instanceof C) r += 1; else r += 2;
    if (!(w instanceof C)) r += 4;
    if (typeof v == "number") r += 8;
    if (typeof v != "string") r += 16;
    if (typeof w == "undefined") r += 32;
    if (typeof w === "object") r += 64;
    if (typeof v == "function") r += 128;
    if (v === w) r += 256;
    if (v !== w) r += 512; else r += 1024;
    if ((v === w || v instanceof C) && !(typeof w == "boolean")) r += 2048;
    return r;
}
function both(a, b) { return a === b || a < b; }
function neither(a, b) { return !(both(a, b) || both(b, a)); }
var vals = [new Map(), /x/, new Proxy({}, {}), new Proxy(function () {}, {}), kinds.bind(null), class {}, Math.max, function* () {}, 1, 1.5, NaN, "a", "ab", "a" + String.fromCharCode(98), null, undefined, true, false, {}, [], new Base(1), new Double(2), kinds, Symbol.iterator, 10n, 10n, -0, 0,
    "a long text that is no name " + vals, "a long text that is no name " + vals];
var out = [];
for (i = 0; i < 40; i++) {
    out = [];
    for (var a of vals) for (var b of vals) {
        var m = kinds(a, b, Base), k = 0;
        if (i == 0 && typeof a != "symbol" && typeof b != "symbol" && (typeof a != "object" || a == null) && typeof b != "object") { if (neither(a, b)) k = 1; if (both(a, b)) k += 2; }
        out.push(m * 4 + k);
    }
}
var hash = 0;
for (i = 0; i < out.length; i++) hash = (hash * 31 + out[i]) | 0;
console.log(hash, out.length, out.slice(0, 44).join());
