var TRAIN = false;
function A(d) { this.d = d; this.pos = 0; this.end = d.length; } function B(d) { this.buf = d; this.len = d.length; this.pos = 0; this.eof = false; }
A.prototype.get = function getA() { if (this.pos >= this.end) return -1; return this.d[this.pos++]; };
B.prototype.more = function more() { this.eof = true; };
B.prototype.get = function getB() { var pos = this.pos; while (this.len <= pos) { if (this.eof) return -1; this.more(); } return this.buf[this.pos++]; };
function read(s) { var t = 0, c, tag = ''; while ((c = s.get()) >= 0) { t = (t * 3 + c) % 65521; if (c % 8 === 1) tag = tag + 'ab'; } return t + tag.length; }
var d = []; for (var i = 0; i < 40; i++) d.push(i * 7 % 50);
function run(n) { var s = 0; for (var i = 0; i < n; i++) s += read(i & 1 ? new A(d) : new B(d)); return s; }
var out = [], t = 0;
for (var r = 0; r < 200; r++) t += run(20);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var o = new A(d); o.pos = 38.5; out.push('double ' + read(o) + ' ' + o.pos);
o = new A(d); o.pos = '3'; out.push('string ' + read(o) + ' ' + o.pos);
o = new A(d); Object.defineProperty(o, 'pos', { get: function () { return this.q | 0; }, set: function (v) { this.q = v; } }); out.push('accessor ' + read(o) + ' ' + o.q);
A.prototype.pos = 5; o = Object.create(A.prototype); o.d = d; o.end = 9; out.push('inherited ' + read(o) + ' ' + o.pos + ' ' + A.prototype.pos);
o = new B(d); Object.freeze(o); var c = 0; out.push('frozen ' + o.get() + o.get() + ' ' + o.pos);
out.push('after ' + run(20));
`);
globalThis.result = out.join('\n');
