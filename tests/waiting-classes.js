// A function whose body waits for its first call: classes, private names, constructors, parameters with code and assignments to patterns in it work as in any
// other, and an early error in it is thrown when the program is compiled.
import { assert, assertThrows } from "./assert.js";

const evaluate = eval;

function early(body) {
    for (const src of [`(function () { ${body} })`, `(function () { return function () { ${body} } })`, `({ m(a = 1) { ${body} } })`])
        assertThrows(SyntaxError, () => evaluate(src));
}
function fine(body) {
    evaluate(`(function () { ${body} })`);
    evaluate(`(function (a = 1) { return () => { ${body} } })`);
}

early("class A { constructor() {} constructor() {} }");
early("class A { get constructor() {} }");
early("class A { *constructor() {} }");
early("class A { async constructor() {} }");
early("class A { constructor = 1 }");
early("class A { static prototype = 1 }");
early("class A { static prototype() {} }");
early("class A { #constructor }");
early("class A { #x; #x }");
early("class A { #x; get #x() {} }");
early("class A { get #x() {} get #x() {} }");
early("class A { get #x() {} static set #x(v) {} }");
early("class A { m() { this.#y } }");
early("class A { #x; m() { delete this.#x } }");
early("class A { #x; m() { delete this?.#x } }");
early("class A { #x; m(o) { return 1 + #x in o } }");
early("class A { #x; m(o) { return #x in o in o } }");
early("class A { #x; m(o) { return #x } }");
early("class A extends B { #x; m() { super.#x } }");
early("class A { constructor() { super() } }");
early("class A extends B { m() { super() } }");
early("class A extends B { x = super() }");
early("class A { x = arguments }");
early("class A { x = () => arguments }");
early("class A { static { arguments } }");
early("class A { static { return } }");
early("class A { static { await } }");
early("class A { static { let a; var a } }");
early("class A { m() { with (a) {} } }");
early("class A { m(a, a) {} }");
early("class A { m() { yield } }");
early("class A { get x(a) {} }");
early("class A { set x() {} }");
early("class A { set x(...a) {} }");
early("class A { x y }");
early("class let {}");
early("class A {} class A {}");
early("let A; class A {}");
early("if (1) class A {}");
early("class {}");
early("function g() { super.x }");
early("({ a = 1 })");
early("f({ a = 1 })");
early("[{ a = 1 }].x");
early("({ a: 1 } = {})");
early("([a + 1] = [])");
early("([...a, b] = [])");
early("({ a } += 1)");
early("({ f() {} } = 1)");
early("(a, a) => 1");
early("function g(a = 1) { 'use strict' }");
early("function g(a = 1) { let a }");
early("function g(...a = 1) {}");
early("function g([a, a]) {}");
early("import()");
early("new import('x')");
early("import.meta");
early("import('x', 1, 2)");

fine("class A { static async *[a]() {} static async = 1; get; set; static; static static; async\n x() {} 'a' = 1; 1 = 2; }");
fine("class A { get #x() {} set #x(v) {} static #y() {} m(o) { return #x in o && #y in o } }");
fine("({ a = 1, b: { c = 2 }, ...a.d } = a); [a.b, [a[0]] = [1], ...a.c] = a; for (const { b = 1 } of []) ;");
fine("[{ a = 1 }] = [{}]; [{ a: 1 }].x = 2; ({ a: 1 }).x = 2; ({ 'auth-fips': 1, 'immutable': 2 })");

{ // private names taken by functions that wait
    class A {
        #f = 1;
        #m() { return 2; }
        get #g() { return this.#f * 10; }
        set #g(v) { this.#f = v; }
        set #s(v) { this.seen = v; }
        static #t = 7;
        static #u() { return this.#t; }
        all() { return (() => [this.#f, this.#m(), this.#g, A.#t, A.#u()].join())(); }
        put(v) { (() => { this.#g = v; this.#s = v + 1; })(); return this.#g + this.seen; }
        change() { return (() => { this.#f++; this.#f += 2; return this.#f; })(); }
        has(o) { return (() => #f in o && #m in o && #g in o)(); }
        readSetter() { return this.#s; }
        writeMethod() { this.#m = 1; }
        optional(o) { return (() => o?.#f)(); }
        dynamic() { return (() => eval("this.#f + this.#m()"))(); }
        inner() { const me = this; return new (class { #f = 5; sum() { return this.#f + me.#m(); } })().sum(); }
    }
    const a = new A();
    assert(a.all(), "1,2,10,7,7");
    assert(a.put(3), 34);
    assert(a.change(), 6);
    assert(a.has(a), true);
    assert(a.has({}), false);
    assertThrows(TypeError, () => a.readSetter());
    assertThrows(TypeError, () => a.writeMethod());
    assertThrows(TypeError, () => a.all.call({}));
    assert(a.optional(null), undefined);
    assert(a.dynamic(), 8);
    assert(a.inner(), 7);
}
{ // constructors
    const order = [];
    class A {
        x = order.push("A.x");
        constructor(a, { b } = { b: 2 }, ...c) { this.sum = a + b + c.length; this.target = new.target.name; }
    }
    class B extends A {
        y = order.push("B.y");
        constructor(v = order.push("default")) {
            const make = () => super(v, { b: 1 }, 1, 1);
            order.push("before");
            make();
        }
        text() { return (() => super.toString())(); }
    }
    const b = new B();
    assert(b.sum, 4);
    assert(b.target, "B");
    assert(order.join(), "default,before,A.x,B.y");
    assert(b.text(), "[object Object]");
    assert(new A(1).sum, 3);
    assert(A.length, 1);
    assert(B.length, 0);
    assertThrows(TypeError, () => A(1));
    assertThrows(ReferenceError, () => new (class extends A { constructor() { } })());
    assert(B.toString().startsWith("class B extends A {"), true);
    assert(new (class { constructor() { this.f = function (q) { return q + 1; }; } })().f(1), 2);
}
{ // parameters with code
    let outer = 1;
    function f(a = outer, b = () => a, { c, d = c } = { c: a + 1 }, [e] = [d]) { var a = 5; return [a, b(), c, d, e].join(); }
    assert(f(), "5,1,2,2,2");
    assert(f.length, 0);
    function g(a, b = arguments.length) { a = 9; return [arguments[0], b].join(); }
    assert(g(1), "1,1");
    const h = async ({ x }, y = x) => x + y;
    h({ x: 1 }).then(v => assert(v, 2));
    function* gen(a = outer++) { yield a; }
    const it = gen();
    assert(outer, 2);
    assert(it.next().value, 1);
    assertThrows(ReferenceError, () => (function (a = b, b) { })());
    assert(((a = function () { return a; }) => a() === a)(), true);
}
{ // classes in a body
    function make(Base, key) {
        return class Named extends Base {
            static made = Named.name + key;
            static { this.block = this.made + "!"; }
            [key + "1"] = () => this[key];
            static [key]() { return super.toString === Function.prototype.toString; }
            [key] = 3;
        };
    }
    const C = make(Object, "k");
    assert(C.made, "Namedk");
    assert(C.block, "Namedk!");
    assert(C.k(), true);
    assert(new C().k1(), 3);
    function swap(a, b) { [a, b] = [b, a]; ({ a, b: b = 4, ...swap.rest } = { a, z: 1 }); return [a, b, swap.rest.z].join(); }
    assert(swap(1, 2), "2,4,1");
    function early() { return new Late(); class Late { } }
    assertThrows(ReferenceError, early);
}
