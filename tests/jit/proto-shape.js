// objects whose prototype is set after they are made: equal ones are read through one shape, and each still has its own prototype and values
const out = [], P = { get p() { return this.v * 2; }, set p(x) { this.v = x; }, m() { return "P" + this.v; } }, Q = { p: 7, m() { return "Q"; }, __proto__: P };
function make(i, pr) { return { v: i, w: "w" + i, __proto__: pr }; }
function use(o, x) { const r = o.p; o.p = x; return r + ":" + o.p + o.m(); }
let h = 0; const str = (s) => { for (let i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) | 0; };
for (let i = 0; i < 4000; i++) { str(use(make(i, P), i + 1)); if (i % 5 === 0) str(use(make(i, Q), i)); if (i % 7 === 0) { const o = make(i, null); str(o.v + String(o.p) + Object.keys(o)); } }
out.push(h);
const many = []; for (let i = 0; i < 300; i++) { const o = { a: 1, b: i }; Object.setPrototypeOf(o, i & 1 ? P : Q); if (i % 3 === 0) o["c" + (i % 4)] = i; if (i % 10 === 0) delete o.a; if (i % 11 === 0) Object.setPrototypeOf(o, Array.prototype); many.push(o); }
out.push(many.map((o) => Object.keys(o).join("") + (Object.getPrototypeOf(o) === P ? "P" : Object.getPrototypeOf(o) === Q ? "Q" : "A") + String(o.p)).join(" ").length);
const big = {}; for (let i = 0; i < 100; i++) big["k" + i] = i; Object.setPrototypeOf(big, P); big.v = 4; out.push(big.p, big.k99);
const pr = {}; const kid = { __proto__: pr }; Object.setPrototypeOf(pr, P); pr.v = 21; out.push(kid.p); Object.setPrototypeOf(pr, Q); out.push(kid.p); Object.setPrototypeOf(kid, null); out.push(String(kid.p));
function F() { this.x = 1; } const f1 = new F(), f2 = new F(); Object.setPrototypeOf(f1, P); f1.y = 2; f2.y = 3; Object.setPrototypeOf(f2, P); f2.z = 4; out.push(Object.keys(f1) + "|" + Object.keys(f2), f1 instanceof F);
Object.freeze(f2); try { "use strict"; f2.q = 1; } catch (e) { out.push(e.name); } out.push(Object.keys(f2).length, Object.isFrozen(f1), Object.isFrozen(f2));
class A { static s = 1; static t() { return this.s; } } class B extends A {} const C = function () {}; Object.setPrototypeOf(C, B); out.push(C.t(), B.t(), C.s);
(typeof print === "function" ? print : console.log)(out.join("\n"));
