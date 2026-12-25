var TRAIN = true; 
function nearest(t, near, far) { if (t < near) return 1; if (t > far) return 2; return t >= near && t <= far ? 3 : 4; }
function whole(c, a) { return parseInt(c / a); }
function wrap(x, y) { return ((x & 0xffffffff) + (y & 0xffffffff)) & 0xffffffff; }
function bits(x, y) { return (x | y) ^ (x << 2) ^ (y >> 1) ^ (x & 7); }
function rank(card) { return card.codePointAt(0) & 0xf; }
function sum(a, n) { var s = 0; for (var i = 0; i < n; i++) s += a[i]; return s; }
function fill(a, n, v) { for (var i = 0; i < n; i++) a[i] = v + i; return a.length; }
function* walk(o, n) { var t = 0; while (o.at < n) { t += o.at++; if (t % 5 === 0) yield t; } return t; }
function drain(g) { var s = 0, r; while (!(r = g.next()).done) s += r.value; return s + r.value; }
var out = [], t = 0, und, cards = ['\u{1f0a1}', '\u{1f0be}', '\u{1f0c5}', 'x'], vals = [3, -7, 0x7fffffff, -0x80000000, 12, und, 5];
var holed = [1, 2, 3, 4, 5, 6, 7, 8]; holed[11] = 1;
for (var r = 0; r < 3000; r++) {
  t += nearest(r & 7, r & 1 ? und : 3, r & 2 ? und : 5.5) + whole(r, 7) + wrap(vals[r % 7], vals[r % 5]) % 97 + bits(vals[r % 7], r) % 89 + rank(cards[r & 3]);
  t += sum(holed, 8) + fill(holed, 8, r & 15) + drain(walk({ at: 0 }, 12));
}
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var attempt = function (g) { try { var v = g(); return Object.is(v, -0) ? '-0' : typeof v + String(v); } catch (e) { return e.name; } };
var odd = [0, -0, 1, -1, 0.5, -0.5, 1e-6, 9.9e-7, -1e-7, 1e21, 4.5e15, -4.5e15 - 0.5, 9007199254740993, 4294967295, 4294967296.5, -2147483649, NaN, Infinity, -Infinity, undefined, null, true, false, '7', '0x1f', '', 'a', 10n, [], [3], {},
  { valueOf: function () { log.push('v'); return 6; } }, { toString: function () { log.push('s'); return '12.9'; } }], log = [];
odd.push(Symbol('q'));
var show = function (v) { return typeof v === 'symbol' ? 'sym' : typeof v + (Object.is(v, -0) ? '-0' : typeof v === 'object' && v ? 'obj' : String(v)); };
for (var i = 0; i < odd.length; i++) for (var j = 0; j < odd.length; j++) {
  var a = odd[i], b = odd[j];
  out.push(show(a) + ' ' + show(b) + ': ' + [attempt(() => nearest(a, b, 4)), attempt(() => nearest(3, a, b)), attempt(() => whole(a, b)), attempt(() => wrap(a, b)), attempt(() => bits(a, b))].join() + ' ' + log.join('')); log = [];
}
out.push('rank ' + ['', '\\ud83c', '\\udca1', '\\ud83c\\ud83c', '\\ud83cx', '\\udca1\\ud83c', 'ab', '\\u{10ffff}'].map(rank).join() + ' ' + attempt(() => rank(5)) + attempt(() => rank(null)) + attempt(() => rank({ codePointAt: () => 9 })) + rank(new String('q')));
var keep = String.prototype.codePointAt; String.prototype.codePointAt = function () { return 77; }; out.push('patched ' + rank('ab') + rank('\\u{1f0a1}')); String.prototype.codePointAt = keep; out.push('restored ' + rank('ab'));
var h = [1, 2, 3]; h[6] = 7; out.push('hole ' + attempt(() => sum(h, 7)) + ' ' + fill(h, 5, 10) + ' ' + JSON.stringify(h) + (5 in h)); Array.prototype[1] = 40; h = [1, , 3]; out.push('inherited ' + sum(h, 3)); delete Array.prototype[1];
var hits = []; Object.defineProperty(Array.prototype, 2, { set: function (v) { hits.push(v); }, get: function () { return 100; }, configurable: true }); h = [1, 2, , 4]; out.push('setter ' + fill(h, 4, 20) + ' ' + (2 in Object.keys(h)) + ' ' + Object.keys(h) + ' ' + hits + ' ' + sum(h, 4)); delete Array.prototype[2];
h = Object.freeze([1, , 3]); out.push('frozen ' + fill(h, 3, 5) + ' ' + JSON.stringify(h)); h = [1, , 'x', {}]; out.push('kept ' + fill(h, 4, 0) + ' ' + JSON.stringify(h));
var g = walk({ at: 0 }, 9); out.push('return ' + JSON.stringify(g.return(4)) + JSON.stringify(g.next())); g = walk({ at: 0 }, 9); out.push('throw ' + attempt(() => g.throw(new TypeError('x'))) + JSON.stringify(g.next()));
g = walk({ get at() { return g2 ? g2.next().value : 9; } }, 9); var g2 = null; out.push('getter ' + JSON.stringify(g.next())); g = walk(null, 3); out.push('null ' + attempt(() => g.next()) + JSON.stringify(g.next())); g = walk({ at: 0 }, 30); out.push('sent ' + [g.next(5), g.next(6), g.next(7)].map((x) => JSON.stringify(x)));
var self = { get at() { return attempt(() => g3.next()).length; } }, g3 = walk(self, 3); out.push('running ' + attempt(() => g3.next().done));
`);
globalThis.result = out.join('\n');
