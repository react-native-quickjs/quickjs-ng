var TRAIN = true; 
var NL = String.fromCharCode(10), LOG = [];
class Machine {
  constructor() { this.n = 0; this.vars = new Map(); this.fs = []; }
  *let(name, v) { this.vars.set(name, v); }
  *add(a, b) { this.n += a; return b === undefined ? this.n : a + b; }
  *branch(v) { if (v & 1) return 1; if (v & 2) return 'two'; this.n ^= v; }
  *sum(a) { var s = 0; for (const x of a) { if (x > 3) return s; s += x; } return -s; }
  *keep(v) { let k = v; this.fs.push(() => k++); return k; }
  *rec(k) { return k === 0 ? 0 : k + (yield* this.rec(k - 1)); }
  *tryer(v) { try { if (v === 3) throw new Error('t' + v); return v; } catch (e) { return e.message.length; } finally { this.n++; } }
  *out(v) { yield v; return v + 1; }
}
function* run(m, i) {
  var h = 0, r;
  r = yield* m.let('a', i); h = h * 31 + (r === undefined ? 1 : 2) | 0;
  h = h * 31 + (yield* m.add(i, 2)) | 0;
  h = h * 31 + (yield* m.add(i)) | 0;
  h = h * 31 + String(yield* m.branch(i & 7)).length | 0;
  h = h * 31 + (yield* m.sum([1, 2, i & 7])) | 0;
  h = h * 31 + (yield* m.keep(i)) | 0;
  h = h * 31 + (yield* m.rec(i & 3)) | 0;
  h = h * 31 + (yield* m.tryer(i & 3)) | 0;
  h = h * 31 + (yield* m.out(i & 15)) | 0;
  return h;
}
function loop(m, n) {
  var h = 0, i, g, s;
  for (i = 0; i < n; i++) { g = run(m, i); do { s = g.next(); h = (h * 31 + s.value) | 0; } while (!s.done); if (m.fs.length > 50) { h ^= m.fs[7](); m.fs = []; } }
  return h;
}
async function addLater(a, b) { return a + b; }
async function chain(n) { var s = 0, i; for (i = 0; i < n; i++) s = (s + await addLater(i, s & 7)) | 0; return s; }
var m = new Machine(), out = ['train ' + loop(m, 3000)];
if (!TRAIN) {
  out.push(loop(m, 3000));
  // the protocol changed after compilation
  var GP = Object.getPrototypeOf(function* () {}).prototype, next = GP.next, seen = 0;
  GP.next = function (v) { seen++; return next.call(this, v); };
  out.push(loop(m, 10) + ' ' + (seen > 90)); GP.next = next;
  out.push(loop(m, 300));
  Machine.prototype.add.prototype.next = function () { return { done: true, value: 40 }; };
  out.push(loop(m, 10)); delete Machine.prototype.add.prototype.next;
  Machine.prototype.add = function* (a, b) { yield 1000; return a; };
  out.push(loop(m, 10));
  Machine.prototype.let = function () { return [5, 6]; };
  out.push(loop(m, 10));
  Machine.prototype.branch = function* () { throw new RangeError('in the body'); };
  try { loop(m, 1); } catch (e) { out.push(e.name + e.message + ' ' + e.stack.split(NL).join('|')); }
  // a parameter whose default throws, a callee that is no function, and an operand that cannot be iterated
  Machine.prototype.branch = function* (v, w = null.x) { return w; };
  try { loop(m, 1); } catch (e) { out.push(e.name + e.message + ' ' + e.stack.split(NL).join('|')); }
  Machine.prototype.branch = 5;
  try { loop(m, 1); } catch (e) { out.push(e.name + e.message + ' ' + e.stack.split(NL).join('|')); }
  Machine.prototype.branch = function () { return 7; };
  try { loop(m, 1); } catch (e) { out.push(e.name + e.message + ' ' + e.stack.split(NL).join('|')); }
  // an iterator of the program's own, whose result is no object
  Machine.prototype.branch = function () { return { [Symbol.iterator]() { return this; }, next() { return 3; } }; };
  try { loop(m, 1); } catch (e) { out.push(e.name + e.message + ' ' + e.stack.split(NL).join('|')); }
}
globalThis.result = out.join(' / ');
chain(3000).then(function (s) { globalThis.result += ' / async ' + s; });
