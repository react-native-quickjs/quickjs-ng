var TRAIN = false;
function V() { this.x = 0; this.y = 0; }
V.prototype.init = function (a, b) { if (a === undefined) a = 0; if (b === undefined) b = 0; this.x = a; this.y = b; };
V.prototype.set = function (a, b) { if (a === undefined) a = 0; if (b === undefined) b = 0; this.x = a; this.y = b; };
function run(n) { var o = new V(), s = 0; for (var i = 0; i < n; i++) { if (i & 1) o.init(); else o.init(i, i + 1); s += o.x + o.y; o.set(i, 2); s += o.x * o.y; } return s; }
var out = [], t = 0;
for (var r = 0; r < 400; r++) t += run(40);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var o = new V(); var s = function () { return typeof o.x + o.x + ',' + typeof o.y + o.y; };
o.init(); out.push(s()); o.set(); out.push(s()); o.set(1); out.push(s()); o.init(undefined, 'q'); out.push(s()); o.set(null, 2.5); out.push(s()); o.init(-0, NaN); out.push(1 / o.x + s());
out.push('after ' + run(50));
`);
globalThis.result = out.join('\n');
