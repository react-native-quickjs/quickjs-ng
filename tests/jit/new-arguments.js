// constructors that look at `arguments`, entered with few and many values, by new, Reflect.construct and as a base class
var p = typeof print === "function" ? print : console.log, out = [], list = [], i;
for (i = 0; i < 100; i++) list.push(i + 1);
function Sum() { var r = arguments[0]; for (var i = 1; i < arguments.length; ++i) r += arguments[i]; return this.sum = r; }
function Keep(a, b) { this.args = arguments; a = 5; this.a = arguments[0]; this.n = arguments.length; }
function Strict(a) { "use strict"; a = 7; this.v = arguments[0]; this.w = a; }
function Obj() { return arguments.length > 1 ? { own: arguments.length } : 3; }
function Nt() { this.t = new.target === Nt ? "Nt" : new.target ? new.target.name : "none"; this.n = arguments.length; }
class Base { constructor() { this.k = arguments.length; this.s = arguments[1]; } } class Sub extends Base { constructor(...a) { super(...a, 1); } }
class NtB { constructor() { this.nt = new.target.name; this.l = arguments.length; } } class NtS extends NtB {}
function Thrower() { if (arguments.length === 4) throw arguments[3]; this.ok = arguments.length; }
function many(l) { return [new Sum(...l).sum, new Keep(...l).a, new Keep(...l).args.length, new Strict(...l).v, new Strict(...l).w, new Obj(...l).own, new Nt(...l).t, new Base(...l).s, new Sub(...l).k, new NtS(...l).nt, new NtS(...l).l, Object.getPrototypeOf(new Sum(...l)) === Sum.prototype]; }
function few(x) { return [new Sum(x, 1).sum, new Keep(x).a, new Keep().n, new Strict(x).v, new Obj(1) instanceof Obj, new Obj(1, 2).own, new Nt(x).t, Reflect.construct(Nt, [1, 2], Sub).t, Reflect.construct(Sum, [x, 2], Obj) instanceof Obj, new Sub(x).k]; }
function thr(l) { try { return new Thrower(...l).ok; } catch (e) { return "t" + e; } }
for (i = 0; i < 3000; i++) { var a = many(i % 50 ? list : list.concat("s")), b = few(i % 9 ? i : "q"), c = [thr(list), thr([1, 2, 3, 4]), thr([])]; if (i % 500 === 0 || i === 2999) out.push(a.join(), b.join(), c.join()); }
for (var F of [Base, NtB]) for (i = 0; i < 3; i++) try { F(...list); out.push("no"); } catch (e) { out.push(e.name); }
p(out.join("\n"));
