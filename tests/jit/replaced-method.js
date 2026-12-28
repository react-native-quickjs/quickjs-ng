// Methods, getters and setters that a class inherits over several steps, replaced while compiled code calls them.
class A {
    constructor(v) { this.v = v; }
    m(a) { return this.v + a; }
    get g() { return this.v; }
    set s(x) { this.got = x; }
}
class B extends A { }
class C extends B { }
class D extends C { }
const call = (o, a) => o.m(a), get = (o) => o.g, set = (o, x) => { o.s = x; };
const all = [new D(3), new C(4), new B(5), new A(6)];
function run(list, m, g, s, what) {
    for (const o of list)
        for (let i = 0; i < 1500; i++) {
            const r = call(o, i), q = get(o);
            set(o, i);
            if (r !== m(o, i) || q !== g(o) || o.got !== s(i))
                throw new Error(what + " " + i + ": " + r + " " + q + " " + o.got);
        }
}
const plus = (o, i) => o.v + i, minus = (o, i) => o.v - i, times = (o, i) => o.v * i;
const own = (o) => o.v, twice = (o) => 2 * o.v, same = (x) => x, next = (x) => x + 1;

run(all, plus, own, same, "at first");
A.prototype.m = function (a) { return this.v - a; };
run(all, minus, own, same, "another method");
Object.defineProperty(A.prototype, "g", { get() { return 2 * this.v; }, configurable: true });
run(all, minus, twice, same, "another getter");
Object.defineProperty(A.prototype, "s", { set(x) { this.got = x + 1; }, configurable: true });
run(all, minus, twice, next, "another setter");
C.prototype.m = function (a) { return this.v * a; };
run(all.slice(0, 2), times, twice, next, "a method nearer to the object");
run(all.slice(2), minus, twice, next, "the others keep theirs");
delete C.prototype.m;
run(all, minus, twice, next, "without it");
Object.defineProperty(A.prototype, "m", { get() { return (a) => this.v + a; }, configurable: true });
run(all, plus, twice, next, "a getter that makes the method");
Object.defineProperty(A.prototype, "m", { value: function (a) { return this.v * a; }, writable: true, configurable: true });
run(all, times, twice, next, "a method again");
for (let k = 0; k < 40; k++) {
    A.prototype.m = k & 1 ? function (a) { return this.v + a; } : function (a) { return this.v - a; };
    run(all, k & 1 ? plus : minus, twice, next, "replaced again and again");
}
A.prototype.m = 1;
let thrown = 0;
for (let i = 0; i < 100; i++) try { call(all[0], i); } catch (e) { thrown += e instanceof TypeError; }
console.log(thrown === 100 ? "ok" : "no error: " + thrown);
