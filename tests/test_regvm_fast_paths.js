// Calls, compares, element and field accesses whose common case runs without the general code.
function assert(actual, expected, message) {
    if (!Object.is(actual, expected))
        throw Error(`${message}: got |${String(actual)}|, expected |${String(expected)}|`);
}
const N = 200; // enough runs of each site to fill its cache

function test_compare() {
    const sy = Symbol("a"), o = {}, big = 10n;
    const vals = [0, -0, 1, 1.5, NaN, "1", "a", "", true, false, null, undefined, sy, Symbol("a"), o, {}, big, 1n,
                  { valueOf() { return 1; } }, "ab".slice(0, 1)];
    // the same operator through a call that is not a compare-and-branch
    const slow = {
        seq: new Function("a", "b", "return a === b"), eq: new Function("a", "b", "return a == b"),
        lt: new Function("a", "b", "return a < b"), lte: new Function("a", "b", "return a <= b"),
        gt: new Function("a", "b", "return a > b"), gte: new Function("a", "b", "return a >= b"),
    };
    const run = f => { try { return f(); } catch (e) { return e.constructor.name; } };
    for (let k = 0; k < 3; k++) {
        for (const a of vals) for (const b of vals) {
            assert(run(() => { if (a === b) return true; return false; }), run(() => slow.seq(a, b)), "===");
            assert(run(() => { if (a !== b) return true; return false; }), !run(() => slow.seq(a, b)), "!==");
            assert(run(() => { if (a == b) return true; return false; }), run(() => slow.eq(a, b)), "==");
            assert(run(() => { if (a < b) return true; return false; }), run(() => slow.lt(a, b)), "<");
            assert(run(() => { if (a <= b) return true; return false; }), run(() => slow.lte(a, b)), "<=");
            assert(run(() => { if (a > b) return true; return false; }), run(() => slow.gt(a, b)), ">");
            assert(run(() => { if (a >= b) return true; return false; }), run(() => slow.gte(a, b)), ">=");
            // a negated relation is not the opposite relation when an operand is NaN
            assert(run(() => { if (!(a < b)) return true; return false; }),
                   typeof run(() => slow.lt(a, b)) === "string" ? run(() => slow.lt(a, b)) : !slow.lt(a, b), "!<");
        }
    }
    let n = 0;
    for (let i = 0; i < N; i++) if (sy === sy) n++;
    assert(n, N, "a symbol equals itself");
}

function test_arguments() {
    function three(a, b, c) { return [a, b, c]; }
    function sum(a, b, c, d) { return (a === undefined) + (b === undefined) * 2 + (c === undefined) * 4 + (d === undefined) * 8; }
    function set(a, b) { b = b === undefined ? "d" : b; a = b; return a; }
    function count(a, b) { return arguments.length; }
    const m = { three, sum };
    for (let i = 0; i < N; i++) {
        assert(three(1).join("|"), "1||", "one of three");
        assert(three().length, 3, "none of three");
        assert(m.three(1, 2)[2], undefined, "method, two of three");
        assert(three(1, 2, 3, 4).length, 3, "extra");
        assert(sum(), 15, "all missing");
        assert(m.sum(0, 0), 12, "two missing");
        assert(set(1), "d", "a missing parameter is assigned");
        assert(count(1), 1, "arguments.length");
        // the padded copy must not be seen by the caller's own values
        const x = { v: i }, y = { v: -i };
        assert(three(x)[0], x, "object argument");
        assert(y.v, -i, "caller's value");
    }
    function deep(n, a, b) { return n === 0 ? [a, b] : deep(n - 1, n); }
    assert(deep(500)[1], undefined, "missing arguments in a recursion");
}

function test_this() {
    const sloppy = new Function("return this"), strict = new Function("'use strict'; return this");
    const o = { sloppy, strict };
    Number.prototype.me = sloppy;
    Number.prototype.meStrict = strict;
    for (let i = 0; i < N; i++) {
        assert(sloppy(), globalThis, "sloppy, no receiver");
        assert(strict(), undefined, "strict, no receiver");
        assert(o.sloppy(), o, "sloppy method");
        assert(o.strict(), o, "strict method");
        assert(typeof (5).me(), "object", "sloppy, primitive receiver");
        assert((5).meStrict(), 5, "strict, primitive receiver");
    }
    delete Number.prototype.me;
    delete Number.prototype.meStrict;
}

function test_lookup() {
    class A { get g() { return this.v; } m() { return 1; } }
    class B extends A {} class C extends B {} class D extends C {}
    const objs = [];
    for (let i = 0; i < 12; i++) { const o = new D(); o["p" + i] = i; o.v = i; objs.push(o); } // too many shapes for a site
    const readG = o => o.g, readM = o => o.m, readX = o => o.x;
    for (let k = 0; k < N; k++) for (let i = 0; i < 12; i++) {
        assert(readG(objs[i]), i, "deep getter");
        assert(readM(objs[i]), A.prototype.m, "deep method");
        assert(readX(objs[i]), undefined, "absent");
    }
    // every change below must be seen by reads that already have an answer
    B.prototype.x = "b";
    for (const o of objs) assert(readX(o), "b", "added to a prototype");
    B.prototype.x = "c";
    for (const o of objs) assert(readX(o), "c", "overwritten on a prototype");
    C.prototype.x = "nearer";
    for (const o of objs) assert(readX(o), "nearer", "shadowed by a nearer prototype");
    delete C.prototype.x;
    for (const o of objs) assert(readX(o), "c", "shadow deleted");
    delete B.prototype.x;
    for (const o of objs) assert(readX(o), undefined, "deleted");
    Object.defineProperty(A.prototype, "g", { get() { return "new"; }, configurable: true });
    for (const o of objs) assert(readG(o), "new", "getter replaced");
    Object.defineProperty(A.prototype, "g", { value: "data", configurable: true });
    for (const o of objs) assert(readG(o), "data", "getter became data");
    Object.setPrototypeOf(C.prototype, { x: "swapped" });
    for (const o of objs) assert(readX(o), "swapped", "prototype of a prototype changed");
    for (const o of objs) assert(readG(o), undefined, "the old chain is gone");
    objs[3].x = "own";
    assert(readX(objs[3]), "own", "own property added");
    delete objs[3].x;
    assert(readX(objs[3]), "swapped", "own property deleted");
    const thrower = { get t() { throw new RangeError("t"); } };
    const child = Object.create(Object.create(thrower));
    for (let i = 0; i < N; i++) {
        let name = "";
        try { child.t; } catch (e) { name = e.name; }
        assert(name, "RangeError", "getter that throws");
    }
    const viaProxy = Object.create(new Proxy({}, { get: (t, k) => k === "z" ? 7 : undefined }));
    for (let i = 0; i < N; i++) assert(viaProxy.z, 7, "proxy on the chain");
}

function test_getter_removed() {
    // the same through a field read of a local, which is another instruction than a field read of an argument
    for (let i = 0; i < N; i++) {
        const o = {}, get = () => i;
        Object.defineProperty(o, "acc", { get, set: undefined, configurable: true });
        const before = o.acc;
        Object.defineProperty(o, "acc", { get: undefined });
        for (let k = 0; k < 2; k++) assert(o.acc, undefined, "local getter removed");
        assert(before, i, "local getter");
    }
    const read = o => o.acc, proto = {}, own = {}, kid = Object.create(proto);
    for (const o of [own, proto]) Object.defineProperty(o, "acc", { get() { return 1; }, set(v) { }, configurable: true });
    for (let i = 0; i < N; i++) { assert(read(own), 1, "own getter"); assert(read(kid), 1, "inherited getter"); }
    for (const o of [own, proto]) Object.defineProperty(o, "acc", { get: undefined });
    for (let i = 0; i < N; i++) { assert(read(own), undefined, "own getter removed"); assert(read(kid), undefined, "inherited getter removed"); }
    for (const o of [own, proto]) Object.defineProperty(o, "acc", { get: () => 2 });
    for (let i = 0; i < N; i++) { assert(read(own), 2, "own getter back"); assert(read(kid), 2, "inherited getter back"); }
}

var global_acc = {}; // a field read of a global is an instruction of its own site
function test_getter_removed_global() {
    Object.defineProperty(global_acc, "prop", { get: () => 1001, set: undefined, configurable: true });
    const before = global_acc.prop === 1001;
    Object.defineProperty(global_acc, "prop", { get: undefined });
    assert(typeof global_acc.prop, "undefined", "global getter removed");
    assert(before, true, "global getter");
}

function test_shared_shape() {
    // these pairs have one shape and answer differently
    const bare = Object.create(null), px = new Proxy({}, { get: (t, k) => "trap" }), key = "zy", sy = Symbol("z");
    const like = Object.create(String.prototype), str = new String("abc"), tlike = Object.create(Uint8Array.prototype), ta = new Uint8Array(1);
    for (let i = 0; i < N; i++) {
        assert(bare.zz, undefined, "absent"); assert(px.zz, "trap", "a proxy's handler runs");
        assert(bare[key], undefined, "absent by key"); assert(px[key], "trap", "a proxy's handler runs for a key");
        assert(bare[sy], undefined, "absent by symbol"); assert(px[sy], "trap", "a proxy's handler runs for a symbol");
        assert(like["0"], undefined, "an ordinary object below String.prototype"); assert(str["0"], "a", "a String object");
        assert(tlike["-0"], undefined, "ordinary"); assert(ta["-0"], undefined, "typed array");
    }
}

function test_lookup_lifetime() {
    // shapes and names that die between reads must not answer for later ones
    const read = (o, k) => new Function("o", "return o." + k)(o);
    for (let r = 0; r < 40; r++) {
        for (let i = 0; i < 40; i++) {
            const proto = { ["n" + r + "_" + i]: i }, o = Object.create(Object.create(Object.create(proto)));
            o["s" + i] = 1;
            assert(read(o, "n" + r + "_" + i), i, "fresh name");
            assert(read(o, "q" + r + "_" + i), undefined, "fresh absent name");
        }
        if (typeof gc === "function") gc();
    }
}

function test_elements() {
    const get = (a, i) => a[i], put = (a, i, v) => { a[i] = v; }, len = a => a.length;
    const a = [1, , 3], big = [];
    for (let i = 0; i < N; i++) {
        assert(get(a, 0), 1, "dense read");
        assert(get(a, 1), undefined, "hole");
        assert(get(a, -1), undefined, "negative index");
        assert(get(a, 3), undefined, "past the end");
        put(big, i, { i });
        assert(len(big), i + 1, "append");
        assert(get(big, i).i, i, "stored object");
        put(big, i, i);
        assert(get(big, i), i, "overwritten object");
        assert(len("abc"), 3, "string length");
        assert(len({ length: "x" }), "x", "length of an ordinary object");
    }
    const fr = Object.freeze([1, 2]);
    for (let i = 0; i < N; i++) { try { put(fr, 0, 9); } catch (e) { } assert(get(fr, 0), 1, "frozen"); }
    Array.prototype[1] = "proto";
    assert(get(a, 1), "proto", "hole read through the prototype");
    delete Array.prototype[1];
    const u8 = new Uint8Array(2);
    put(u8, 0, 257); put(u8, 5, 1);
    assert(get(u8, 0), 1, "typed array wraps");
    assert(get(u8, 5), undefined, "typed array out of range");
}

function test_typed_arrays() {
    const vals = [0, -0, 1, -1, 127, 128, 255, 256, 300, 65535, 65536, 2147483647, -2147483648, 4294967295, 4294967296, 0.5, 1.5, 2.5, 254.5,
                  255.5, 0.49999999999999994, -0.5, -1.5, 1e10, -1e10, 9007199254740993, 1e19, -1e19, 1e300, NaN, Infinity, -Infinity, 1 / 3,
                  undefined, null, true, "7", "x", { valueOf() { return 3.5; } }];
    const types = [Uint8ClampedArray, Int8Array, Uint8Array, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array];
    for (const T of types) {
        const a = new T(2);
        const put = new Function("a", "i", "v", "a[i] = v"), get = new Function("a", "i", "return a[i]");
        for (let k = 0; k < 5; k++) for (const v of vals) {
            put(a, 1, v);
            assert(get(a, 1), T.of(v)[0], T.name + " store of " + String(v)); // T.of converts without the element store
            assert(get(a, 0), 0, T.name + " neighbour");
        }
        put(a, 2, 1.5);
        assert(get(a, 2), undefined, "a store past the end is dropped");
        assert(get(a, -1), undefined, "negative index");
        let threw = false;
        try { put(a, 0, 1n); } catch (e) { threw = e instanceof TypeError; }
        assert(threw, true, "a BigInt is not a number");
    }
    const b = new BigInt64Array(1), put = (a, i, v) => { a[i] = v; };
    for (let i = 0; i < N; i++) { put(b, 0, BigInt(i)); assert(b[0], BigInt(i), "BigInt64Array"); }
    const f = new Float64Array(new ArrayBuffer(16, { maxByteLength: 32 }));
    for (let i = 0; i < N; i++) put(f, 1, i + 0.5);
    assert(f[1], N - 0.5, "resizable buffer");
    f.buffer.resize(8);
    put(f, 1, 2.5);
    assert(f[1], undefined, "a store past a shrunk buffer is dropped");
    const d = new Float64Array(2);
    for (let i = 0; i < N; i++) put(d, 0, 1.5);
    d.buffer.transfer();
    put(d, 0, 2.5);
    assert(d[0], undefined, "a store to a detached buffer is dropped");
}

function test_keyed_lookup() {
    const sy = Symbol("k"), tag = Symbol("k"), get = (o, k) => o[k];
    class A { get g() { return this.v; } m() { return 2; } get [tag]() { return "t" + this.v; } }
    class B extends A {}
    A.prototype[sy] = "sym";
    const o = new B(), arr = [1, 2], str = new String("abc"), bare = Object.create(null);
    o.v = 5; arr.extra = "e";
    const px = new Proxy({}, { get: (t, k) => String(k) });
    for (let i = 0; i < N; i++) {
        assert(get(o, "m"), A.prototype.m, "inherited by name");
        assert(get(o, "g"), 5, "getter by name");
        assert(get(o, "none"), undefined, "absent by name");
        assert(get(o, sy), "sym", "inherited symbol");
        assert(get(o, tag), "t5", "symbol getter, same description");
        assert(get(arr, "length"), 2, "array length by name");
        assert(get(arr, "extra"), "e", "named property of an array");
        assert(get(arr, "map"), Array.prototype.map, "array method by name");
        assert(get(arr, "1"), 2, "index as a string");
        assert(get(str, "length"), 3, "String object length");
        assert(get(str, "1"), "b", "String object index");
        assert(get(px, "zz"), "zz", "proxy by name");
        assert(get(px, sy), "Symbol(k)", "proxy by symbol");
        assert(get(bare, "toString"), undefined, "no prototype");
    }
    A.prototype.none = 1;
    assert(get(o, "none"), 1, "name added to a prototype");
    A.prototype[sy] = "changed";
    assert(get(o, sy), "changed", "symbol property overwritten");
    delete A.prototype[sy];
    assert(get(o, sy), undefined, "symbol property deleted");
}

function test_put_polymorphic() {
    const put = (o, v) => { "use strict"; o.f = v; }, objs = [];
    for (let i = 0; i < 9; i++) { const o = {}; o["q" + i] = 0; o.f = 0; objs.push(o); }
    const ro = Object.defineProperty({ z: 1 }, "f", { value: 1, writable: false });
    let got; const acc = { y: 1, set f(v) { got = v; } }, arr = [1, 2, 3], putLen = (o, v) => { o.length = v; };
    for (let i = 0; i < N; i++) {
        for (const o of objs) { const v = { i }; put(o, v); assert(o.f, v, "polymorphic store"); }
        put(acc, i); assert(got, i, "setter at a polymorphic site");
        let threw = false;
        try { put(ro, 2); } catch (e) { threw = e instanceof TypeError; }
        assert(threw, true, "read-only property at a polymorphic site"); assert(ro.f, 1, "read-only value");
        const fresh = {}; fresh.w = 1; put(fresh, i); assert(Object.keys(fresh).join(), "w,f", "property added at a polymorphic site");
        putLen({ length: 1 }, 5); putLen({ a: 1, length: 1 }, 5); putLen(arr, 1);
        assert(arr.length, 1, "array length store"); assert(arr[1], undefined, "array truncated"); arr.push(2, 3);
    }
    const proto = { p: 1, f: 1 }, kid = Object.create(proto), read = o => o.f;
    for (let i = 0; i < N; i++) { put(proto, i); assert(read(kid), i, "store on a prototype at a polymorphic site"); }
}

function test_young_add() {
    // single stores that add a property to an object just made, which a collection may meet at any point
    function P(a, b) { this.a = a; if (b) this.b = b; this.c = { a }; this.d = null; }
    const keep = [], collect = typeof gc === "function" ? gc : () => { };
    for (let i = 0; i < 3000; i++) {
        const x = {}; x.p = [i]; if (i & 1) x.q = "s" + i; x.r = x;
        const o = new P({ i }, i % 3 ? { i: -i } : null);
        o.e = x;
        if (i % 7 === 0) keep.push(o);
        if (i % 500 === 0) collect();
        assert(o.a.i, i, "first"); assert(o.c.a, o.a, "third"); assert(o.d, null, "null"); assert(o.e.r, x, "self");
    }
    collect();
    for (let k = 0; k < keep.length; k++) {
        const o = keep[k], i = k * 7;
        assert(o.a.i, i, "kept"); assert(i % 3 ? o.b.i : o.b, i % 3 ? -i : undefined, "kept optional");
        assert(o.e.p[0], i, "kept array"); assert(o.e.q, i & 1 ? "s" + i : undefined, "kept string");
        assert(Object.keys(o).join(), i % 3 ? "a,b,c,d,e" : "a,c,d,e", "order");
    }
    const add = (o, v) => { o.w = v; };
    for (let i = 0; i < N; i++) { const o = {}; add(o, i); assert(o.w, i, "plain add"); }
    let seen;
    Object.defineProperty(Object.prototype, "w", { set(v) { seen = v; }, get() { return "proto"; }, configurable: true });
    const o = {}; add(o, "x");
    assert(seen, "x", "a setter that appeared on the prototype runs"); assert(Object.hasOwn(o, "w"), false, "no own property");
    delete Object.prototype.w;
    const fz = Object.preventExtensions({}); let threw = false;
    try { (function () { "use strict"; for (let i = 0; i < 2; i++) add(i ? fz : {}, 1); })(); } catch (e) { threw = true; }
    assert(Object.hasOwn(fz, "w"), false, "not extensible");
}

function test_put_field() {
    const put = (o, v) => { o.f = v; };
    let seen = 0;
    const o = { f: 1 }, acc = { set f(v) { seen = v; } }, ro = Object.freeze({ f: 1 }), proto = { f: 1 }, kid = Object.create(proto);
    for (let i = 0; i < N; i++) {
        put(o, { i }); assert(o.f.i, i, "store");
        put(acc, i); assert(seen, i, "setter");
        try { put(ro, i); } catch (e) { } assert(ro.f, 1, "frozen");
        put(proto, i); assert(kid.f, i, "store on a prototype is seen below");
    }
}

test_compare();
test_arguments();
test_this();
test_lookup();
test_getter_removed();
test_getter_removed_global();
test_shared_shape();
test_lookup_lifetime();
test_elements();
test_typed_arrays();
test_young_add();
test_put_field();
test_keyed_lookup();
test_put_polymorphic();
