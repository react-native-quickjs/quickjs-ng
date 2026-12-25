// one read that meets objects of many shapes, and what they inherit
class A { get g() { return this.k + 1; } m() { return this.k; } } class B extends A { get g() { return super.g * 2; } } const objs = [];
for (let i = 0; i < 120; i++) { const o = i % 3 == 0 ? new A() : i % 3 == 1 ? new B() : { m() { return 1; } }; o["p" + i] = i; o.k = i; if (i % 7 == 0) o.opt = i; objs.push(o); }
objs.push([1, 2, 3], "text", new Proxy({ k: 5, opt: 6 }, {}), Object.create(null)); String.prototype.k = 9; Array.prototype.g = 4;
function read(o) { return [o.k, o.opt, o.g, o.length, typeof o.m]; } function sum() { let t = 0; for (const o of objs) { const r = read(o); t += (r[0] | 0) + (r[1] === undefined ? 1 : r[1]) + (r[2] | 0) * 3 + (r[3] | 0) + r[4].length; } return t; }
let t = 0; for (let i = 0; i < 400; i++) t += sum(); console.log(t); A.prototype.opt = 100; for (let i = 0; i < 40; i++) t += sum(); console.log(t); Object.defineProperty(A.prototype, "g", { get() { throw new Error("g of " + this.k); } }); try { sum(); } catch (e) { console.log(e.message); }
delete A.prototype.opt; Object.defineProperty(A.prototype, "g", { value: 7, configurable: true }); for (let i = 0; i < 40; i++) t += sum(); console.log(t); delete String.prototype.k; objs[1].opt = "x"; for (let i = 0; i < 40; i++) t += sum(); console.log(t.length); try { read(null); } catch (e) { console.log(e.message); }
