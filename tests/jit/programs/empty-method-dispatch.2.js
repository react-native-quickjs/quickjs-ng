var TRAIN = true; 
function One(v) { this.r = v; } function Two(a, b) { this.r = 0; this.a = a; this.b = b; } function Three(a) { this.r = 0; this.a = a; this.c = 0; }
One.prototype.mark = function (m) { };
Two.prototype.mark = function (m) { this.a.m = m; this.b.m = m + this.a.k; this.r = m + this.b.m; };
Three.prototype.mark = function (m) { this.a.m = m; this.c = m; this.r = m + 1; };
function visit(o, m) { var tag = ''; o.mark(m); if (m % 8 === 1) tag = tag + 'ab'; return o.r + tag.length; }
function Node(k) { this.k = k; this.m = 0; }
var ns = [new Node(1), new Node(2)], os = [new Three(ns[0]), new One(5), new Two(ns[0], ns[1]), new Three(ns[1]), new One(6), new Three(ns[0])], out = [], t = 0;
function run(n) { var s = 0; for (var i = 0; i < n; i++) s = (s + visit(os[i % 6], i)) % 1000003; return s; }
for (var r = 0; r < 300; r++) t += run(60);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
out.push('undefined ' + os[1].mark(1));
One.prototype.mark = function (m) { this.r = m; }; out.push('replaced ' + run(30));
One.prototype.mark = function (m) { }; out.push('empty again ' + run(30));
os[1].mark = function (m) { throw new Error('own ' + m); }; var e1; try { run(9); } catch (e) { e1 = e.message; } out.push(e1);
delete os[1].mark; out.push('deleted ' + run(30)); out.push('after ' + run(60));
`);
globalThis.result = out.join('\n');
