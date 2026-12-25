var TRAIN = true; 
function Vec(x) { this.x = x; this.y = 1; }
Vec.prototype.add = function add(k) { this.x = this.x + k; if (this.x < 0) complain('negative ' + this.x); return this.x + this.y; };
function solve(vs, n) { var s = 0; for (var i = 0; i < n; i++) { for (var j = 0; j < vs.length; j++) { s += vs[j].add(1); } if (s < 0) complain('sum'); } return s; }
var out = [], t = 0;
for (var r = 0; r < 400; r++) t += solve([new Vec(1), new Vec(2), new Vec(3)], 40);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name; } };
out.push('no global ' + attempt(function () { return solve([new Vec(-9)], 2); }));
var said = []; globalThis.complain = function (m) { said.push(m); };
out.push('global ' + solve([new Vec(-4), new Vec(1)], 6) + ' ' + said.join());
delete globalThis.complain; out.push('gone ' + attempt(function () { return solve([new Vec(-9)], 2); }));
out.push('after ' + solve([new Vec(1), new Vec(2)], 50)); out.push('end');
`);
globalThis.result = out.join('\n');
