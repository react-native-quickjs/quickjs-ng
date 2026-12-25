var TRAIN = true; 
function make(v) { var C = function () { this.a = v; this.b = v + 1; this.c = 0; this.d = 0.5; this.e = 'e' + v; }; C.prototype.kind = v; return new C(); }
function step(o, n) { var i = 0, tag = ''; while (i < n) { o.c = (o.c + o.a * 3 + o.b) % 65521; o.d = o.d + 0.25; if (o.c % 7 === 1) tag = tag + 'ab'; o.a = (o.a + o.c) & 255; i++; } return o.c + o.d + tag.length + o.e.length; }
function Core(x) { this.lines = x; this.ime = true; this.req = 0; this.pc = 7; this.table = [low, high]; }
function low(o, a) { return o.pc + a; } function high(o, a) { return o.pc - a; }
Core.prototype.launch = function () { var bit = 0, test = 1; do { if ((test & this.lines) === test) { this.ime = false; this.req = this.req + test; this.lines = this.lines - test; this.pc = this.table[bit & 1](this, bit) & 255; return this.pc; } test = test << 1; bit++; } while (bit < 5); return this.req & 255; };
var one = make(1), two = make(2), out = [], t = 0;
for (var r = 0; r < 300; r++) t += step(r & 1 ? one : two, 20);
var c1 = new Core(3), c2 = new Core(9); c2.late = 1; for (r = 0; r < 900; r++) { var cc = r < 400 ? c1 : c2; cc.lines = r & 31; t += cc.launch(); }
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var show = function (o) { return [o.a, o.b, o.c, o.d, o.e].join(); }, attempt = function (g) { try { return String(g()); } catch (e) { return e.name; } };
var s = 0; for (r = 0; r < 200; r++) s += step(r % 3 ? one : two, 3); out.push('alternating ' + s);
var o = { b: 4, a: 9, c: 1, d: 2, e: 'moved' }; out.push('moved ' + step(o, 5) + ' ' + show(o));
o = make(3); var got = 0; Object.defineProperty(o, 'a', { get: function () { got++; return 6; }, set: function (v) { got += 100; }, configurable: true }); out.push('accessor ' + step(o, 5) + ' ' + got);
o = make(4); Object.defineProperty(o, 'c', { value: 3, writable: false }); out.push('read-only ' + step(o, 5) + ' ' + show(o));
o = make(5); delete o.b; out.push('deleted ' + step(o, 5) + ' ' + show(o));
delete one.e; one.e = 'back'; out.push('edited ' + step(one, 5) + ' ' + show(one));
Object.freeze(two); out.push('frozen ' + step(two, 5) + ' ' + show(two));
out.push('null ' + attempt(function () { return step(null, 3); }) + ' ' + attempt(function () { return step('text', 3); }));
var many = []; for (r = 0; r < 12; r++) many.push(make(r)); s = 0; for (r = 0; r < 60; r++) s += step(many[r % 12], 4); out.push('many ' + s);
many = null; one = make(7); var junk = []; for (r = 0; r < 20000; r++) junk[r % 50] = { x: r }; for (r = 0; r < 9; r++) { o = make(r); s += step(o, 9); } out.push('after ' + s + ' ' + step(one, 20));
`);
globalThis.result = out.join('\n');
