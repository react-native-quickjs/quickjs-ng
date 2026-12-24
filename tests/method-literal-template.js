// Plain methods of an object literal share the literal's template with its other properties: names, order, flags, home objects.
function assert(a, b, m) { if (a !== b) throw Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }
function keys(o) { return Reflect.ownKeys(o).map(String).join(); }

function plain(v) { return { x: v, a() { return v; }, async b() { return v; }, *c() { yield v; }, async *d() { yield v; }, y: v + 1, f: function () { return v; } }; }
for (let i = 0; i < 3; i++) {
    const o = plain(i);
    assert(keys(o), "x,a,b,c,d,y,f");
    assert(o.a(), i); assert([...o.c()][0], i); assert(o.y, i + 1); assert(o.f(), i);
    for (const k of ["a", "b", "c", "d", "f"]) {
        const n = Object.getOwnPropertyDescriptor(o[k], "name"), d = Object.getOwnPropertyDescriptor(o, k);
        assert(n.value, k); assert(n.writable, false); assert(n.enumerable, false); assert(n.configurable, true);
        assert(d.writable && d.enumerable && d.configurable, true, k);
    }
    assert("prototype" in o.a, false); assert("prototype" in o.b, false); assert("prototype" in o.c, true); assert("prototype" in o.f, true);
    assert(keys(o.a), "length,name");
    let thrown = 0; try { new o.a(); } catch (e) { thrown = e instanceof TypeError; } assert(thrown, true);
}

// a method that needs its home object, beside others that do not
const base = { who() { return "base"; }, get v() { return 7; } };
function mixed(p) {
    return { __proto__: p, a() { return 1; }, who() { return "sub " + super.who(); }, arrow() { return (() => super.v)(); },
             viaEval() { return eval("super.v"); }, def(x = super.v) { return x; }, b() { return 2; } };
}
for (let i = 0; i < 3; i++) {
    const o = mixed(base);
    assert(o.who(), "sub base"); assert(o.arrow(), 7); assert(o.viaEval(), 7); assert(o.def(), 7); assert(o.a() + o.b(), 3);
    assert(keys(o), "a,who,arrow,viaEval,def,b"); assert(o.who.name, "who");
}
function inner() { return { m() { return { n() { return super.toString === Object.prototype.toString; } }; }, k() { return 1; } }; }
assert(inner().m().n(), true); assert(inner().k.name, "k");
function computedSuper() { return { m() { return { [super.valueOf.name]: 1 }; } }; }
assert(keys(computedSuper().m()), "valueOf");
function classInside() { return { m() { return class extends Array { constructor() { super(); } }; } }; }
assert(new (classInside().m())().length, 0);

// names given twice, accessors, indexes and special names
let o = { a: 1, a() { return 2; } }; assert(o.a(), 2); assert(keys(o), "a");
o = { a() { return 1; }, b: 5, a: 3 }; assert(o.a, 3); assert(keys(o), "a,b");
o = { get a() { return 1; }, a() { return 2; } }; assert(o.a(), 2); assert(Object.getOwnPropertyDescriptor(o, "a").writable, true);
o = { a() { return 1; }, get a() { return 9; }, b() {} }; assert(o.a, 9); assert(keys(o), "a,b");
o = { b() {}, 1() { return "one"; }, 0: 0 }; assert(o[1](), "one"); assert(o[1].name, "1"); assert(keys(o), "0,1,b");
o = { ""() { return 4; }, __proto__() { return 5; }, get() { return 6; }, async() { return 7; }, constructor() { return 8; } };
assert(o[""](), 4); assert(o[""].name, ""); assert(Object.getPrototypeOf(o), Object.prototype); assert(o.__proto__(), 5); assert(o.get(), 6); assert(o.async(), 7); assert(o.constructor(), 8);
o = { ["c" + 1]() { return 1; }, d() { return 2; }, ...{ e: 1 }, f() { return 3; } }; assert(keys(o), "c1,d,e,f"); assert(o.c1.name + o.d.name + o.f.name, "c1df");

// more properties than one template holds, and as many as it holds
for (const n of [15, 16, 17, 31, 32, 33, 40]) {
    let t = "", want = [];
    for (let i = 0; i < n; i++) { t += i % 3 ? `m${i}() { return v + ${i}; },` : `m${i}: v + ${i},`; want.push("m" + i); }
    const f = new Function("v", "return {" + t + "}");
    for (let k = 0; k < 2; k++) {
        const x = f(k * 100); assert(keys(x), want.join(), "size " + n);
        for (let i = 0; i < n; i++) { const g = x["m" + i]; assert(i % 3 ? g() : g, k * 100 + i); if (i % 3) assert(g.name, "m" + i); }
    }
}
// a value that throws half way, with methods already made
function half(f) { return { a() { return 1; }, b: f(), c() { return 2; } }; }
let msg = ""; try { half(() => { throw Error("x"); }); } catch (e) { msg = e.message; } assert(msg, "x"); assert(half(() => 3).c(), 2);
