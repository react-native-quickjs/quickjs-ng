import { assert } from "./assert.js";

// A builtin called in the ordinary way answers as it does through Reflect.apply, which always takes the general call.
function outcome(f) {
    let r;
    try { r = f(); } catch (e) { return e.name + ":" + e.message; }
    return typeof r + ":" + (typeof r === "symbol" ? "" : Object.is(r, -0) ? "-0" : String(r));
}
class Num { valueOf() { return 2; } toString() { return "2"; } }
const rope = "ab".repeat(3000) + "q" + "xy".repeat(3000), wide = "a\u1234\ud83d\ude00z";
const args = [undefined, 0, 1, -1, 1.5, NaN, Infinity, "1", "o", null, true, new Num(), 2n, Symbol.iterator, 2 ** 40];

function test_string_methods() {
    for (const m of ["at", "charAt", "charCodeAt", "codePointAt", "substring", "substr", "slice", "indexOf", "includes", "trim", "toLowerCase", "localeCompare"]) {
        const f = String.prototype[m];
        for (const s of ["", "a", "hello world", "  trim\t", wide, rope, new String("boxed"), "\xe9", "e\u0301"])
            for (const a of args) for (const b of [undefined, 3, -2]) {
                assert(outcome(() => s[m](a, b)), outcome(() => Reflect.apply(f, s, [a, b])));
                assert(outcome(() => s[m](a)), outcome(() => Reflect.apply(f, s, [a])));
                assert(outcome(() => s[m]()), outcome(() => Reflect.apply(f, s, [])));
            }
    }
    for (const [x, y, r] of [["a", "b", -1], ["b", "a", 1], ["a", "a", 0], ["ab", "a", 1], ["a", "ab", -1], ["\xe9", "e\u0301", 0], ["\xff", "\u0100", -1], ["", "", 0]])
        assert(x.localeCompare(y), r);
}

function test_number_functions() {
    for (const v of args) {
        for (const m of ["sqrt", "floor", "abs", "clz32", "min", "max", "sin"])
            assert(outcome(() => Math[m](v)), outcome(() => Reflect.apply(Math[m], Math, [v])));
        for (const w of args) for (const m of ["pow", "atan2", "min", "max", "imul"])
            assert(outcome(() => Math[m](v, w)), outcome(() => Reflect.apply(Math[m], Math, [v, w])));
        assert(outcome(() => isNaN(v)), outcome(() => Reflect.apply(isNaN, undefined, [v])));
        assert(outcome(() => parseInt(v)), outcome(() => Reflect.apply(parseInt, undefined, [v])));
        assert(outcome(() => String.fromCharCode(v)), outcome(() => Reflect.apply(String.fromCharCode, String, [v])));
    }
    assert(Math.max(), -Infinity);
    assert(Math.sqrt(), NaN);
}

function test_array_ends() {
    const make = {
        plain: () => [1, 2, 3], empty: () => [], holes: () => [1, , 3], short: () => { const a = [1, 2, 3]; a.length = 5; return a; },
        frozen: () => Object.freeze([1, 2]), sealed: () => Object.seal([1, 2]), closed: () => Object.preventExtensions([1, 2]),
        fixed: () => Object.defineProperty([1, 2], "length", { writable: false }), sub: () => { class A extends Array {} return A.from([1, 2]); },
        like: () => ({ length: 2, 0: 7, 1: 8, push: [].push, pop: [].pop }), getter: () => Object.defineProperty([1, 2], 1, { get() { return "g"; }, configurable: true }),
        named: () => { const a = [1, 2]; a.x = 5; return a; }, doubles: () => [1.5, 2.5], huge: () => { const a = []; a.length = 2 ** 32 - 1; return a; },
    };
    for (const k in make) {
        const a = make[k](), b = make[k]();
        for (let i = 0; i < 40; i++) {
            if (i % 7 < 4) assert(outcome(() => a.push(i)), outcome(() => Reflect.apply(Array.prototype.push, b, [i])));
            else assert(outcome(() => a.pop()), outcome(() => Reflect.apply(Array.prototype.pop, b, [])));
            assert(a.length, b.length);
            if (a.length < 100) assert(Array.prototype.join.call(a), Array.prototype.join.call(b));
        }
    }
    for (const v of [[], {}, 5, undefined, new Proxy([], {}), new Proxy({}, {}), Object.create([])])
        assert(Array.isArray(v), Reflect.apply(Array.isArray, Array, [v]));
    const { proxy, revoke } = Proxy.revocable([], {});
    revoke();
    assert(outcome(() => Array.isArray(proxy)).startsWith("TypeError"));
    // a setter on the prototype sees the store of a push past the elements
    let seen = 0;
    Object.defineProperty(Array.prototype, 0, { set() { seen++; }, configurable: true });
    const c = [];
    c.push(1);
    delete Array.prototype[0];
    const d = [];
    Object.defineProperty(Array.prototype, 0, { set() { seen += 10; }, configurable: true });
    Reflect.apply(Array.prototype.push, d, [1]);
    delete Array.prototype[0];
    assert(seen === 0 || seen === 11);
}

function test_function_call() {
    function strict(a, b) { "use strict"; return [typeof this, String(this), a, b, arguments.length].join(); }
    const sloppy = Function("a", "return [typeof this, this === globalThis, a, arguments.length].join();"); // a module's own functions are strict
    const arrow = (a, b) => a + b;
    class C { constructor() { this.v = 1; } m(a) { return this.v + a; } }
    function* gen(a) { yield a; yield this.v; }
    for (let i = 0; i < 3; i++) {
        assert(strict.call(), "undefined,undefined,,,0");
        assert(strict.call(1), "number,1,,,0");
        assert(strict.call(null, 1, 2, 3), "object,null,1,2,3");
        assert(sloppy.call(), "object,true,,0");
        assert(sloppy.call(5, 1), "object,false,1,1");
        assert(sloppy.call("s", 1, 2), "object,false,1,2");
        assert(arrow.call(null, 1, 2), 3);
        assert(C.prototype.m.call({ v: 3 }, 4), 7);
        assert([...gen.call({ v: 8 }, 7)].join(), "7,8");
        assert(strict.bind(4, 5).call(6, 7), "number,4,5,7,2");
        assert(Math.max.call(null, 1, 5, 2), 5);
        assert(outcome(() => C.call({})).startsWith("TypeError"));
        assert(outcome(() => ({ call: Function.prototype.call }).call(1)).startsWith("TypeError"));
        assert(outcome(() => (function () { throw new RangeError("x"); }).call(1)), "RangeError:x");
    }
    function depth(n) { return n === 0 ? 0 : 1 + depth.call(this, n - 1); }
    assert(depth.call(null, 200), 200);
}

function test_maps_and_properties() {
    const m = new Map(), s = new Set(), keys = [1, "1", 1n, NaN, -0, null, undefined, m, wide, 2n ** 70n, 2n ** 40n];
    for (const k of keys) { m.set(k, k); s.add(k); }
    for (const k of keys) {
        assert(Object.is(m.get(k), k));
        assert(s.has(k) && m.has(k) && !m.has({}));
    }
    assert(m.get(), undefined);
    assert(outcome(() => Map.prototype.get.call(s, 1)).startsWith("TypeError"));
    const traps = [];
    const p = new Proxy({ a: 1 }, { getOwnPropertyDescriptor(t, k) { traps.push(k); return Reflect.getOwnPropertyDescriptor(t, k); } });
    for (const o of [{ a: 1, 2: 3 }, [1, 2], p, Object.create({ a: 1 })]) for (const k of ["a", 2, "2", 1.5, null, new Num()])
        assert(o.hasOwnProperty(k), Reflect.apply(Object.prototype.hasOwnProperty, o, [k]));
    assert(traps.length, 12);
}

function test_instanceof_cache() {
    function A() {}
    function B() {}
    B.prototype = new A();
    const is = (x, F) => x instanceof F;
    let a, b;
    for (let i = 0; i < 5; i++) {
        a = new A(); b = new B();
        assert(is(a, A) && !is(a, B) && is(b, A) && is(b, B) && !is(5, A) && !is({}, A));
    }
    A.prototype = {};
    assert(!is(a, A) && is(new A(), A));
    A.extra = 1;
    assert(is(new A(), A) && !is(a, A));
    Object.defineProperty(A, Symbol.hasInstance, { value: () => true, configurable: true });
    assert(is(1, A));
    delete A[Symbol.hasInstance];
    assert(!is(1, A) && is(new A(), A));
    A.prototype = 5;
    assert(outcome(() => is({}, A)).startsWith("TypeError"));
    assert(is(1, A), false);
    Object.setPrototypeOf(B, { [Symbol.hasInstance]() { return "yes"; } });
    assert(is(1, B), true);
}

test_string_methods();
test_number_functions();
test_array_ends();
test_function_call();
test_maps_and_properties();
test_instanceof_cache();
