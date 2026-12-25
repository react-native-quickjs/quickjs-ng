var TRAIN = false;
function Node(k) { this.box = k; }
Node.prototype.leaf = function () { return this.kid == null; };
Node.prototype.kidOf = function () { return this.kid; };
function mk(k, d) { var n = new Node(k); if (d > 0) { n.kid = mk(k + 1, d - 1); n.other = mk(k + 2, d - 1); } return n; }
function count(n) { var st = [n], c = 0, l = 0; while (st.length) { var x = st.pop(); c++; if (x.leaf()) l += x.box; else { st.push(x.kid); st.push(x.other); if (x.kidOf() !== x.kid) c += 1000; } } return c * 1000 + l; }
var root = mk(1, 5), t = 0, out = [];
for (var r = 0; r < 300; r++) t += count(root);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var a = new Node(1), P = Node.prototype, two = function (o) { return o.leaf() + ',' + String(o.kidOf() && 1); };
var many = function (o) { var s = ''; for (var i = 0; i < 40; i++) s = two(o); return s; };
out.push('absent ' + many(a)); a.kid = undefined; out.push('undef ' + many(a)); a.kid = null; out.push('null ' + many(a)); a.kid = 0; out.push('zero ' + many(a)); delete a.kid; out.push('deleted ' + many(a));
P.kid = 5; out.push('proto ' + many(a)); P.kid = null; out.push('protonull ' + many(a)); delete P.kid; out.push('gone ' + many(a));
Object.defineProperty(P, 'kid', { configurable: true, get: function () { return this.box > 1 ? 7 : null; } }); out.push('getter ' + many(a) + ' ' + many(new Node(2))); delete P.kid;
Object.prototype.kid = 'top'; out.push('top ' + many(a)); delete Object.prototype.kid; out.push('untop ' + many(a));
var px = Object.create(new Proxy(P, { get: function (t, k) { return k === 'kid' ? 9 : t[k]; } })); out.push('proxy ' + many(px));
for (var i = 0; i < 30; i++) { var o = new Node(i); for (var j = 0; j < i; j++) o['f' + j] = j; if (i % 3 === 0) o.kid = i; if (i % 10 === 0) out.push('shape' + i + ' ' + many(o)); }
var pr = ''; [5, 'str', true, null, undefined].forEach(function (v) { try { pr += P.leaf.call(v) + ';'; } catch (e) { pr += e.name + ';'; } }); out.push('prim ' + pr);
out.push('after ' + count(mk(3, 4)));
`);
globalThis.result = out.join('\n');
