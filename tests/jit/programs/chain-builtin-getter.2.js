var TRAIN = true; 
function T() { this.x = new Set(); this.w = false; this.log = 0; }
function drop(t, n) { t.x.delete(n); 0 === t.x.size && mark(t); }
function mark(t) { if (t.w === false) { t.w = true; t.log++; } }
function size(t) { var r = t.log; return t.x.size + r; }
var ts = [new T(), new T(), new T()], out = [], s = 0;
function run(n) { for (var i = 0; i < n; i++) { var t = ts[i % 3]; t.x.add(i); if (i & 1) t.x.add(-1); s += size(t); drop(t, i); drop(t, -1); t.w = false; } return s; }
for (var r = 0; r < 300; r++) run(40);
out.push('train ' + s + ' ' + ts[0].log);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { return String(g()); } catch (e) { return e.name; } }, mk = function (x) { var t = new T(); t.x = x; return t; };
out.push('map ' + size(mk(new Map([[1, 2]])))); out.push('plain ' + size(mk({ size: 5 })) + ' ' + size(mk({})) + ' ' + size(mk('abc')) + ' ' + size(mk([1])));
out.push('null ' + attempt(function () { return size(mk(null)); }) + ' ' + attempt(function () { return size(mk(undefined)); })); out.push('wrong ' + attempt(function () { return size(mk(Object.create(Set.prototype))); }));
out.push('frac ' + size(mk({ get size() { return 1.5; } })) + ' ' + size(mk({ get size() { return 'str'; } })) + ' ' + size(mk({ get size() { return 4294967296; } })));
var me = mk(null); me.x = { get size() { me.x = null; var j = []; for (var i = 0; i < 5000; i++) j[i % 60] = { i: 'k' + i }; me.log = 'new'; return { toString: function () { return 'obj' + j.length; } }; } }; out.push('replaced ' + size(me) + ' ' + me.log);
out.push('throws ' + attempt(function () { return size(mk({ get size() { throw new RangeError('x'); } })); })); out.push('proxy ' + size(mk(new Proxy({ size: 9 }, {}))) + ' ' + attempt(function () { return size(mk(new Proxy(new Set(), {}))); }));
var d = Object.getOwnPropertyDescriptor(Set.prototype, 'size'); Object.defineProperty(Set.prototype, 'size', { configurable: true, get: function () { return 0; } }); out.push('patched ' + size(ts[0]) + ' ' + run(6)); Object.defineProperty(Set.prototype, 'size', d);
out.push('after ' + run(9) + ' ' + ts.map(function (t) { return t.log; }).join(' '));
`);
globalThis.result = out.join('\n');
