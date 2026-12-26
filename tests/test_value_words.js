// Values, property slots and the handler paths that read them in place: each expectation holds for every value format.
import { assert, assertThrows } from "./assert.js";

const bits = new BigUint64Array(1), dbl = new Float64Array(bits.buffer);
function fromBits(b) { bits[0] = b; return dbl[0]; }
function toBits(d) { dbl[0] = d; return bits[0]; }
function add(a, b) { return a + b; }
function sub(a, b) { return a - b; }
function mul(a, b) { return a * b; }
function mulAdd(a, b, c) { return a * b + c; }

function test_double_edges() {
    // positive subnormals of every leading 16-bit pattern up to 0x0010, and their negatives
    for (let top = 0n; top <= 17n; top++) {
        for (const low of [0n, 1n, 0xffffffffffffn, 0x800000000000n]) {
            for (const sign of [0n, 1n << 63n]) {
                const b = sign | (top << 48n) | low, d = fromBits(b);
                const o = { d }, a = [d, d];
                assert(toBits(o.d), b);
                assert(toBits(a[1]), b);
                assert(toBits(add(d, -0)), b);
                assert(toBits(mul(d, 1)), b);
                assert(toBits(sub(d, 0)), b);
                assert(add(d, 1), 1);
                assert(d === fromBits(b), true);
                assert(typeof d, "number");
            }
        }
    }
    assert(Object.is(mul(-1, 0), -0), true);
    assert(Object.is(mul(0.5, 0), 0), true);
    assert(Object.is(sub(1.5, 1.5), 0), true);
    assert(Object.is(add(-0, -0), -0), true);
    assert(mul(Number.MIN_VALUE, 0.5), 0);
    assert(mul(Number.MIN_VALUE, 3), 3 * Number.MIN_VALUE);
    assert(add(Number.MAX_VALUE, Number.MAX_VALUE), Infinity);
    assert(Number.isNaN(sub(Infinity, Infinity)), true);
    assert(Number.isNaN(mulAdd(Infinity, 0, 1)), true);
    assert(mulAdd(Number.MIN_VALUE, 1, Number.MIN_VALUE), 2 * Number.MIN_VALUE);
    assert(add(2147483647, 1), 2147483648);
    assert(sub(-2147483648, 1), -2147483649);
    assert(mul(65536, 65536), 4294967296);
    for (const b of [0x7ff8000000000000n, 0xfff8000000000001n, 0x7ff1000000000000n, 0xffffffffffffffffn])
        assert(Number.isNaN(add(fromBits(b), 1)), true);
}

function lt(a, b) { let r = 0; if (a < b) r = 1; return r; }
function lte(a, b) { let r = 0; if (a <= b) r = 1; return r; }
function gt(a, b) { let r = 0; if (a > b) r = 1; return r; }
function gte(a, b) { let r = 0; if (a >= b) r = 1; return r; }
function nlt(a, b) { let r = 0; if (!(a < b)) r = 1; return r; }
function nlte(a, b) { let r = 0; if (!(a <= b)) r = 1; return r; }
function ngt(a, b) { let r = 0; if (!(a > b)) r = 1; return r; }
function ngte(a, b) { let r = 0; if (!(a >= b)) r = 1; return r; }

function test_compare_branches() {
    const m = Number.MIN_VALUE, big = fromBits(0x000effffffffffffn);
    // ordered pairs, a below b
    const pairs = [[1, 2], [1, 1.5], [-0.5, 0], [0.5, 1.5], [0, m], [m, 1], [m, big], [-m, m], [big, 2.5], [-Infinity, -2147483648], [1.5, Infinity], ["1", 2.5]];
    for (const [a, b] of pairs) {
        assert([lt(a, b), lte(a, b), gt(a, b), gte(a, b)].join(), "1,1,0,0");
        assert([nlt(a, b), nlte(a, b), ngt(a, b), ngte(a, b)].join(), "0,0,1,1");
        assert([lt(b, a), lte(b, a), gt(b, a), gte(b, a)].join(), "0,0,1,1");
        assert([nlt(b, a), nlte(b, a), ngt(b, a), ngte(b, a)].join(), "1,1,0,0");
    }
    for (const [a, b] of [[1.5, 1.5], [0, -0], [m, m], [3, 3], [Infinity, Infinity]]) {
        assert([lt(a, b), lte(a, b), gt(a, b), gte(a, b)].join(), "0,1,0,1");
        assert([nlt(a, b), nlte(a, b), ngt(a, b), ngte(a, b)].join(), "1,0,1,0");
    }
    for (const [a, b] of [[NaN, 1], [1.5, NaN], [NaN, NaN], [undefined, 1], [NaN, m]]) {
        assert([lt(a, b), lte(a, b), gt(a, b), gte(a, b)].join(), "0,0,0,0");
        assert([nlt(a, b), nlte(a, b), ngt(a, b), ngte(a, b)].join(), "1,1,1,1");
    }
    let calls = 0;
    const o = { valueOf() { calls++; return 1.25; } };
    assert(lt(o, 1.5) + nlt(o, 1.5) * 10, 1);
    assert(calls, 2);
}

function test_bigint_inline_bounds() {
    const e = 1n << 47n;
    for (const d of [-2n, -1n, 0n, 1n, 2n]) {
        for (const v of [e + d, -e + d, (1n << 63n) + d, -(1n << 63n) + d]) {
            assert(BigInt(v.toString()) === v, true);
            assert(v + 1n - 1n === v, true);
            assert(-(-v) === v, true);
            assert((v * 3n) / 3n === v, true);
            assert(new Map([[v, 7]]).get(BigInt(String(v))), 7);
        }
    }
    assert(String(-e / -1n), "140737488355328");
    assert(String((-(1n << 63n)) / -1n), "9223372036854775808");
    assert(String((-(1n << 63n)) % -1n), "0");
    assertThrows(RangeError, () => e / 0n);
}

function test_property_kinds() {
    const o = { a: 1 };
    let stored = 0;
    const get = function () { return this.a + 1; }, set = function (v) { stored = v; };
    Object.defineProperty(o, "x", { get, set, configurable: true, enumerable: true });
    Object.defineProperty(o, "y", { get, set, configurable: true });
    const read = (p) => p.x + p.y;
    for (let i = 0; i < 100; i++) assert(read(o), 4);
    Object.defineProperty(o, "x", { get: undefined });
    assert(o.x, undefined);
    assert(o.y, 2);
    o.x = 5;
    assert(stored, 5);
    Object.defineProperty(o, "x", { value: 9, writable: true });
    assert(read(o), 11);
    o.x = 1.5;
    assert(read(o), 3.5);
    delete o.x;
    assert(Object.keys(o).join(), "a");
    const d = Object.getOwnPropertyDescriptor(o, "y");
    assert(d.get === get && d.set === set, true);
    // a method list is materialised on first use, then redefined
    const saved = Object.getOwnPropertyDescriptor(Math, "hypot");
    Object.defineProperty(Math, "hypot", { value: () => 42, configurable: true, writable: true });
    assert(Math.hypot(3, 4), 42);
    Object.defineProperty(Math, "hypot", saved);
    assert(Math.hypot(3, 4), 5);
}

function test_absent_elements() {
    const read = (a, i) => a[i];
    const holes = [1, , 3];
    for (let i = 0; i < 50; i++) {
        assert(read(holes, 1), undefined);
        assert(read(holes, 7), undefined);
    }
    Array.prototype[1] = "p1";
    assert(read(holes, 1), "p1");
    assert(read([0], 1), "p1");
    delete Array.prototype[1];
    assert(read(holes, 1), undefined);
    Object.defineProperty(Object.prototype, "7", { get() { return "g7"; }, configurable: true });
    assert(read(holes, 7), "g7");
    delete Object.prototype[7];
    assert(read(holes, 7), undefined);
    const own = [1];
    Object.setPrototypeOf(own, Object.setPrototypeOf(["a", "b"], Array.prototype));
    assert(read(own, 1), "b");
}

function test_deep_lookup() {
    class A { m() { return "A"; } } class B extends A {} class C extends B {} class D extends C {} class E extends D {}
    const e = new E(), call = (o) => o.m();
    for (let i = 0; i < 200; i++) assert(call(e), "A");
    C.prototype.m = function () { return "C"; };
    assert(call(e), "C");
    delete C.prototype.m;
    assert(call(e), "A");
    Object.setPrototypeOf(D.prototype, { m() { return "new"; } });
    assert(call(e), "new");
    e.m = () => "own";
    assert(call(e), "own");
}

function test_to_json_added_later() {
    class P { constructor(v) { this.v = v; } }
    const l = []; for (let i = 0; i < 40; i++) { const p = new P(i); p["k" + i] = i; l.push(p); }
    const plain = JSON.stringify(l);
    assert(JSON.stringify(l), plain);
    assert(JSON.parse(plain)[39].k39, 39);
    P.prototype.toJSON = function () { return this.v; };
    assert(JSON.stringify(l), "[" + l.map((p) => p.v).join() + "]");
    delete P.prototype.toJSON;
    assert(JSON.stringify(l), plain);
    Object.prototype.toJSON = () => 0;
    try { assert(JSON.stringify(l), "0"); } finally { delete Object.prototype.toJSON; }
    assert(JSON.stringify(l), plain);
}

function test_generators() {
    const log = [];
    function* g(n) {
        try { for (let i = 0; i < n; i++) { const r = yield i * 1.5; if (r) log.push(r); } return "end"; }
        catch (e) { log.push("caught " + e); yield "after"; }
        finally { log.push("finally"); }
    }
    assert([...g(4)].join(), "0,1.5,3,4.5");
    let it = g(5);
    assert(it.next().value, 0);
    assert(it.next("x").value, 1.5);
    assert(it.throw("boom").value, "after");
    assert(it.next().done, true);
    it = g(5); it.next();
    const r = it.return("early");
    assert(r.value + r.done, "earlytrue");
    assert(log.join("|"), "finally|x|caught boom|finally|finally");
    function* outer() { const v = yield* g(1); yield v; }
    assert([...outer()].join(), "0,end");
    function* thrower() { yield 1; null.x; }
    it = thrower(); it.next();
    assertThrows(TypeError, () => it.next());
    assert(it.next().done, true);
    function* self() { yield 1; it.next(); }
    it = self(); it.next();
    assertThrows(TypeError, () => it.next());
    function* deep(n) { if (n) yield* deep(n - 1); yield n; }
    assert([...deep(30)].length, 31);
}

function test_typeof() {
    const kind = (v) => typeof v;
    const cases = [[undefined, "undefined"], [null, "object"], [true, "boolean"], [1, "number"], [1.5, "number"], ["s", "string"],
        ["s" + "x".repeat(9000) + kind, "string"], [Symbol(), "symbol"], [1n, "bigint"], [1n << 90n, "bigint"], [{}, "object"], [[], "object"],
        [() => 0, "function"], [class {}, "function"], [Math.max, "function"], [new Proxy({}, {}), "object"], [new Proxy(kind, {}), "function"],
        [kind.bind(null), "function"]];
    for (let i = 0; i < 3; i++) for (const [v, k] of cases) assert(kind(v), k);
}

function test_private_fields() {
    const make = () => class { #a = 1; #b; constructor(b) { this.#b = b; } sum() { return this.#a + this.#b; } static read(o) { return o.#b; } };
    const X = make(), Y = make();
    for (let i = 0; i < 50; i++) { assert(new X(i).sum(), i + 1); assert(new Y(0.5).sum(), 1.5); }
    assertThrows(TypeError, () => X.read(new Y(1)));
    assertThrows(TypeError, () => X.read({}));
    assert(X.read(new X("s")), "s");
}

function test_global_stores() {
    globalThis.gsPlain = 0; globalThis.gsFrozen = 1;
    let seen = 0;
    Object.defineProperty(globalThis, "gsSetter", { get() { return seen; }, set(v) { seen = v * 2; }, configurable: true });
    const f = new Function("v", "gsPlain = v; gsFrozen = v; gsSetter = v; return [gsPlain, gsFrozen, gsSetter].join();");
    for (let i = 0; i < 20; i++) assert(f(i), [i, i, i * 2].join());
    Object.defineProperty(globalThis, "gsFrozen", { writable: false });
    assert(f(50), "50,19,100");
    const strict = new Function("v", "'use strict'; gsFrozen = v;");
    assertThrows(TypeError, () => strict(1));
    delete globalThis.gsPlain;
    const s2 = new Function("v", "'use strict'; gsPlain = v;");
    assertThrows(ReferenceError, () => s2(1));
    delete globalThis.gsSetter; delete globalThis.gsFrozen;
}

function test_regexp_branches() {
    const m = (re, s) => { const r = re.exec(s); return r ? r.index + ":" + r.join() : "-"; };
    assert(m(/a*b/, "aaab"), "0:aaab");
    assert(m(/a*?b/, "xaab"), "1:aab");
    assert(m(/(?:ab|ac|ad)+$/, "abacad"), "0:abacad");
    assert(m(/(a|ab)(c|bcd)(d*)/, "abcd"), "0:abcd,a,bcd,");
    assert(m(/x*y|x*z/, "xxxz"), "0:xxxz");
    assert(m(/a|b|$/, "c"), "1:");
    assert(m(/(?:a|b)*?c/i, "ABAc"), "0:ABAc");
    assert(m(/\u00e9*f/, "\u00e9\u00e9f"), "0:\u00e9\u00e9f");
    assert(m(/\u0100*f/, "f"), "0:f");
    assert(m(/\u0100|f/, "f"), "0:f");
    assert(m(/a*b/, "\u0100aab"), "1:aab");
    assert(m(/(?<=a*)b/, "aab"), "2:b");
}

function test_fast_searches() {
    const s = "x" + "y".repeat(3), a = [0, -0, 1.5, NaN, "xyyy", null, undefined, true, 10n, 1n << 80n, , 3];
    assert([a.indexOf(0), a.indexOf(-0), a.indexOf(1.5), a.indexOf(NaN), a.indexOf(s), a.indexOf(null), a.indexOf(undefined)].join(), "0,0,2,-1,4,5,6");
    assert([a.indexOf(10n), a.indexOf(1n << 80n), a.indexOf(3), a.indexOf(3.5), a.lastIndexOf(0)].join(), "8,9,11,-1,1");
    assert(a.includes(NaN) && a.includes(undefined) && [, 1].includes(undefined) && !a.includes(false), true);
}

function test_many_arenas() {
    const keep = [];
    for (let i = 0; i < 60000; i++) keep.push({ i, d: i + 0.5, s: "k" + i, a: [i, i + 1] });
    for (let i = 0; i < keep.length; i += 2) keep[i] = null;
    for (let i = 0; i < keep.length; i += 2) keep[i] = { i, d: i + 0.5, s: "k" + i, a: [i, i + 1] };
    let ok = true;
    for (let i = 0; i < keep.length; i++) { const o = keep[i]; if (o.i !== i || o.d !== i + 0.5 || o.s !== "k" + i || o.a[1] !== i + 1) ok = false; }
    assert(ok, true);
}

function test_call_arguments() {
    function f(a, b, c) { return [a, b, c, arguments.length].join(); }
    function g(a, b = 5) { a = 9; return a + b; }
    const sloppy = new Function("return typeof this;");
    function strict() { "use strict"; return this; }
    for (let i = 0; i < 100; i++) {
        assert(f(), ",,,0"); assert(f(1), "1,,,1"); assert(f(1, 2, 3, 4), "1,2,3,4"); assert(g(1), 14); assert(g(1, 2), 11);
        assert(sloppy.call(1), "object"); assert(strict(), undefined); assert(strict.call(7), 7);
    }
    const rec = (n) => n === 0 ? 0 : 1 + rec(n - 1);
    // as deep as the stack allows: frames are larger in some builds, and with sanitizers
    let depth = 2000;
    for (;;) {
        try { assert(rec(depth), depth); break; } catch (e) { if (!(e instanceof RangeError) || depth < 100) throw e; depth >>= 1; }
    }
}

test_double_edges();
test_compare_branches();
test_bigint_inline_bounds();
test_property_kinds();
test_absent_elements();
test_deep_lookup();
test_to_json_added_later();
test_generators();
test_typeof();
test_private_fields();
test_global_stores();
test_regexp_branches();
test_fast_searches();
test_many_arenas();
test_call_arguments();
