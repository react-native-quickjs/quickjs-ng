// A function keeps its captured variables in its own block up to a limit, and is created with the name its place gives it.
function assert(a, b, m) { if (a !== b) throw Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }

// as many captured variables as fit in the block, one more, and many
for (const n of [1, 2, 3, 11, 12, 13, 14, 40, 300]) {
    let vars = "", sum = "", set = "";
    for (let i = 0; i < n; i++) { vars += `let v${i} = b + ${i};`; sum += (i ? "+" : "") + `v${i}`; set += `v${i}++;`; }
    const make = new Function("b", `${vars} return [() => ${sum}, function () { ${set} }, function* () { yield ${sum}; }, async () => ${sum}, class { m() { return ${sum}; } }];`);
    const all = [];
    for (let k = 0; k < 20; k++) all.push(make(k));
    for (let k = 0; k < 20; k++) {
        const [get, inc, gen, , C] = all[k], base = n * k + n * (n - 1) / 2;
        assert(get(), base); inc(); assert(get(), base + n); assert([...gen()][0], base + n); assert(new C().m(), base + n);
        // properties past the room the function was made with
        for (let p = 0; p < 6; p++) get["p" + p] = p;
        assert(get(), base + n); assert(get.p5, 5); delete get.p3; assert(get(), base + n);
    }
}
// a function that outlives its frame, one that refers to itself, and a garbage cycle of closures
function counter() { let n = 0; const o = { up() { return ++n; }, self: () => o, again: function f() { return n > 3 ? n : (n++, f()); } }; return o; }
let keep = []; for (let i = 0; i < 2000; i++) { const c = counter(); c.up(); if (i % 100 === 0) keep.push(c); }
if (typeof gc === "function") gc(); else if (typeof std === "object") std.gc();
for (const c of keep) { assert(c.up(), 2); assert(c.self(), c); assert(c.again(), 4); }

// names
let a = () => {}, b = function () {}, c = class {}, d = function own() {}, e = async () => {}, f = function* () {};
assert([a, b, c, d, e, f].map((x) => x.name).join(), "a,b,c,own,e,f");
const { g = () => {}, h: i = function () {} } = {}; assert(g.name + i.name, "gi");
const [j = () => {}] = []; assert(j.name, "j");
function dflt(k = () => {}, l = class { static name = "st"; }) { return k.name + l.name; } assert(dflt(), "kst");
let m; m = () => {}; assert(m.name, "m"); (m) = function () {}; assert(m.name, ""); m ||= 0; m = null; m ??= () => {}; assert(m.name, "m");
const o = { a: () => {}, "b c": function () {}, 7: () => {}, [Symbol("s")]: () => {}, n: (0, function () {}), p: function q() {}, get r() { return 1; }, ["x" + 1]: () => {} };
assert([o.a, o["b c"], o[7], o.n, o.p, o.x1].map((x) => x.name).join("|"), "a|b c|7||q|x1");
assert(o[Object.getOwnPropertySymbols(o)[0]].name, "[s]");
assert(Object.getOwnPropertyDescriptor(o, "r").get.name, "get r");
assert((() => {}).name + (function () {}).name, ""); assert(Object.hasOwn(() => {}, "name"), true);
// the name is the function's, not a binding its body sees, and stays configurable
var outer = "global"; const outerFn = { outer: function () { return typeof outer; } }; assert(outerFn.outer(), "string");
let body = { zzz: function () { return typeof zzz; } }; assert(body.zzz(), "undefined");
let t = () => {}; delete t.name; assert(Object.hasOwn(t, "name"), false); t = () => {}; assert(t.name, "t");
Object.defineProperty(t, "name", { value: "other" }); assert(t.name, "other");
// one place, many closures, each with its own properties
const many = []; for (let x = 0; x < 5; x++) many.push({ fn: () => x }); many[0].fn.tag = 1; assert(many[1].fn.tag, undefined); assert(many.map((y) => y.fn.name + y.fn()).join(), "fn0,fn1,fn2,fn3,fn4");
assert(a.toString(), "() => {}");
