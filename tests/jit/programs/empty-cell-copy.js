var TRAIN = false;
function M() { this.a = 1; this.b = 0; }
M.prototype.set = function (t) { var c = Math.cos(t), s = Math.sin(t); this.a = c; this.b = s; };
function X() { this.r = new M(); this.px = 0; this.py = 0; }
function B(k) { this.xf = new X(); this.ang = k; this.cx = k; this.cy = 2 * k; }
B.prototype.sync = function () { this.xf.r.set(this.ang); var r = this.xf.r; this.xf.px = this.cx - (r.a * 0.5 + r.b * 0.25); this.xf.py = this.cy - (r.b * 0.5 + r.a * 0.25); };
function solve(bs, n) { var s = 0; for (var i = 0; i < n; i++) for (var j = 0; j < bs.length; j++) { var b = bs[j]; b.ang += 0.01; b.sync(); s += b.xf.px + b.xf.py; } return s; }
var bs = [new B(1), new B(2), new B(3)], t = 0, out = [];
for (var r = 0; r < 300; r++) t += solve(bs, 20);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name + ':' + e.message.slice(0, 4); } }, old = M.prototype.set;
M.prototype.set = function (t) { this.a = t; this.b = arguments.length; }; out.push('replaced ' + solve(bs, 3));
bs[1].xf.r.set = function (t) { this.a = -1; this.b = -2; }; out.push('own ' + solve(bs, 3)); delete bs[1].xf.r.set;
bs[2].xf.r = { a: 5, b: 6, set: function () { this.a++; } }; out.push('other ' + solve(bs, 3));
bs[0].xf.r = Object.create(M.prototype); out.push('bare ' + solve(bs, 3));
Object.defineProperty(M.prototype, 'set', { configurable: true, get: function () { out.push('get'); return old; } }); out.push('getter ' + solve([bs[1]], 2));
Object.defineProperty(M.prototype, 'set', { configurable: true, writable: true, value: function (t) { throw new Error('stop'); } }); out.push('throws ' + attempt(function () { return solve(bs, 2); }));
M.prototype.set = 7; out.push('nofn ' + attempt(function () { return solve([bs[1]], 2); }).slice(0, 9));
M.prototype.set = old; bs[0].xf.r = null; out.push('null ' + attempt(function () { return solve([bs[0]], 2); }).slice(0, 9));
out.push('after ' + solve([new B(4), new B(5)], 50));
`);
globalThis.result = out.join('\n');
