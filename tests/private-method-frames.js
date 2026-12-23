// Functions that call private methods: the brand test in a called function, its failure caught in a caller, and the line of the error.
function assert(a, b, m) { if (a !== b) throw Error((m || "") + ": got " + a + ", expected " + b); }

class V {
    #x; #y;
    constructor(x, y) { this.#x = x; this.#y = y; }
    #len() { return Math.sqrt(this.#x * this.#x + this.#y * this.#y); }
    #deep(n) { return n === 0 ? this.#len() : this.#deep(n - 1); }
    norm() { const m = this.#len(); return new V(this.#x / m, this.#y / m); }
    len() { return this.#len(); }
    deep(n) { return this.#deep(n); }
    static on(o) { if (o === V) throw Error(); return o.#len(); }
    static try(o) { try { return o.#len(); } catch (e) { return e.constructor.name; } }
    args() { return this.#len() + arguments.length; }
    later() { return () => this.#len(); }
    *gen() { yield this.#len(); yield this.#deep(2); }
}

const v = new V(3, 4);
let s = 0;
for (let i = 0; i < 2000; i++) s += v.norm().len();
assert(Math.round(s), 2000, "norm in a loop");
assert(v.deep(50), 5, "private recursion");
assert(v.args(1, 2), 7, "arguments");
assert(v.later()(), 5, "arrow");
assert([...v.gen()].join(), "5,5", "generator");
for (const bad of [{}, null, undefined, 1, "s", Object.create(v), new Proxy(v, {})]) {
    for (let i = 0; i < 20; i++) {
        assert(V.try(bad), "TypeError", "caught in the same function");
        let n = "none";
        try { V.on(bad); } catch (e) { n = e.constructor.name; }
        assert(n, "TypeError", "caught in the caller");
    }
}
// the object is still usable, and its frames are gone, after the failures
assert(V.on(v), 5, "after failures");

function at(f) { try { f(); } catch (e) { return /\bon \(.*?:(\d+):\d+/.exec(e.stack)[1]; } }
assert(at(() => V.on({})), at(() => V.on(V)), "line of the failed brand test");

// a subclass has the brand; a class made twice has two brands
class W extends V { constructor() { super(6, 8); } }
assert(V.on(new W()), 10, "subclass");
function mk() { return class { #m() { return 1; } static on(o) { return o.#m(); } }; }
const A = mk(), B = mk();
assert(A.on(new A()), 1, "own class");
let crossed = "none";
try { A.on(new B()); } catch (e) { crossed = e.constructor.name; }
assert(crossed, "TypeError", "other class of the same source");
