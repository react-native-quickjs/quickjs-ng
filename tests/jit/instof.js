class A { constructor(x) { this.x = x; } } class B extends A { } class C extends B { static foo() { } }
function P(a, b) { this.a = a; this.b = b; } function Q() { } Q.prototype = Object.create(P.prototype);
function is(v, F) { return v instanceof F; }
function walk(l) { let n = 0; while (l instanceof P) { n += l.a; l = l.b; } return n; }
function isA(v) { if (!(v instanceof A)) return 0; return v.x; }
function isC(v) { return v instanceof C ? 1 : 0; }
let list = null; for (let i = 0; i < 20; i++) list = new P(i, list);
let t = 0; const vs = [new A(1), new B(2), new C(3), new P(1, 2), new Q(), 5, "s", null, undefined, {}, [], Object.create(null), () => 1];
for (let i = 0; i < 4000; i++) { t += walk(list); for (const v of vs) t += isA(v) + isC(v); }
console.log(t, vs.map(v => [A, B, C, P, Q, Object, Array, Function].map(F => +is(v, F)).join("")).join(" "));
// a proxy among the prototypes, one that has its own answer, and changes of `prototype`
const px = new Proxy(new C(7), {}), under = Object.create(px); let log = [];
console.log(isA(px), isC(under), isA(new Proxy({}, { getPrototypeOf() { log.push("asked"); return A.prototype; } })), log.join());
class D { static [Symbol.hasInstance](v) { return v === 7; } } function isD(v) { return v instanceof D; }
let c = 0; for (let i = 0; i < 6000; i++) c += isD(i % 10); console.log(c);
function R() { } function isR(v) { return v instanceof R; } const r1 = new R(); let k = 0;
for (let i = 0; i < 6000; i++) { if (i == 5000) R.prototype = {}; k += isR(r1); } console.log(k, isR(new R()));
let hits = 0; for (let i = 0; i < 6000; i++) { if (i == 5000) Object.defineProperty(A, Symbol.hasInstance, { value: () => true, configurable: true }); hits += isC(vs[3]) + (vs[3] instanceof B ? 1 : 0); } console.log(hits); delete A[Symbol.hasInstance];
R.prototype = 5; try { isR(r1); } catch (e) { console.log(e.name); } console.log(isR(1)); try { is({}, {}); } catch (e) { console.log(e.name); } try { is({}, () => 1); } catch (e) { console.log(e.name); }
// calls with the elements of an array
function sum(...a) { let s = 0; for (const x of a) s += x; return s; } function f3(a, b, c) { return this === undefined ? a + "," + b + "," + c : this.m + a + b + c; }
function sp(a, b) { return sum(...a, 1, ...b); } function ap(f, th, a) { return f.apply(th, a); } function fwd() { return f3.apply({ m: "m" }, arguments); } function rest(...r) { return f3(...r); }
function mut(a) { return ap(function (x, y) { a.length = 0; a.push(9); return x.v + y.v; }, null, a); } function cat(...xs) { return [].concat(...xs).length + [...xs, ...xs].length; }
"use strict"; let o = [];
for (let i = 0; i < 3000; i++) { const z = [sp([1, 2], [i]), ap(Math.max, null, [1, i, 3]), fwd(1, i, 3), rest(1), ap(f3, { m: 1 }, [1, , 3]), mut([{ v: i }, { v: 1 }]), cat([1], [2, 3], i), ap(sum, 0, { length: 2, 0: 4, 1: i }), Math.min(...new Set([5, i]))]; if (i % 1000 == 999) o.push(z.join("|")); }
console.log(o.join("\n")); try { ap(5, 0, []); } catch (e) { console.log(e.name); } try { sum(...5); } catch (e) { console.log(e.name); } try { ap(sum, 0, 5); } catch (e) { console.log(e.name); }
function thrower(...a) { return f3(...(function* () { yield 1; throw new RangeError("g"); })()); } try { thrower(); } catch (e) { console.log(e.name); } console.log(new Date(...[2020, 1, 2]).getMonth(), ap(sum, 0, null), ap(sum, 0));
