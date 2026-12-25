// more shapes at one place than the interpreter's cache holds, in every distance from the object
function Base() {} Base.prototype.kind = function () { return this.n + 1; }; Base.prototype.tag = "base";
function mk(name, first) { const C = { [name]: function (n) { if (first) this[first] = 1; this.n = n; } }[name]; const mid = Object.create(Base.prototype); mid[name] = 1; C.prototype = mid; return C; }
const Cs = [mk("A"), mk("B", "b"), mk("C", "c"), mk("D", "d"), mk("E", "e"), mk("F", "f")];
Cs[5].prototype.kind = function () { return -this.n; };
function call(o) { return o.kind(); } function read(o) { return o.n; } function tag(o) { return o.tag; } function store(o, v) { o.n = v; return o; }
function sum(list) { let s = 0; for (const o of list) s += call(o) + read(o) + tag(o).length; return s; }
const out = [];
for (let k = 2; k <= 6; k++) { const l = []; for (let i = 0; i < 60; i++) l.push(new Cs[i % k](i)); for (let j = 0; j < 400; j++) out.push(sum(l)), store(l[j % 60], j); }
let h = 7; for (const x of out) h = Math.imul(h, 31) + x | 0; print(h);
Base.prototype.kind = function () { return 1000; }; const l2 = Cs.map((C, i) => new C(i)); print(sum(l2));
Cs[3].prototype.kind = () => 5; print(sum(l2)); Cs[0].prototype.tag = "longer one"; print(sum(l2)); l2[2].kind = () => 1e6; l2[4].tag = "x"; print(sum(l2)); delete l2[1].n; print(sum(l2)); l2[1].n = 1; print(sum(l2));
Object.setPrototypeOf(Cs[4].prototype, { kind() { return 7; }, tag: "" }); print(sum(l2));
