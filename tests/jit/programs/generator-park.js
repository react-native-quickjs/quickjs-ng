var TRAIN = false;
var NL = String.fromCharCode(10);
function* plain(n) { yield n; yield n + 1; return n + 2; }
function* withDefault(a, b = a * 2) { yield a; yield b; }
function* withArgs() { var s = 0, i; for (i = 0; i < arguments.length; i++) s += arguments[i]; yield s; yield arguments.length; }
function* closure(p) { var f = function () { return p * 3; }; yield f; p = 5; yield f(); }
function* thrower(n) { if (n > 1) throw new Error("t" + n); yield n; }
function* destructured([a, b], c = 7) { yield a + b + c; }
function* inner(n) { try { yield n; yield n + 1; } finally { LOG.push("fin" + n); } }
function* delegating(n) { yield* plain(n); yield* [n, n]; yield* "ab"; }
var LOG = [];
class K { *gen(n) { yield this.v + n; } constructor() { this.v = 10; } }
function run(n) {
  var h = 0, i, x, g, k = new K();
  for (i = 0; i < n; i++) {
    for (x of plain(i & 3)) h = (h * 31 + x) | 0;
    for (x of withDefault(i & 3)) h = (h * 31 + x) | 0;
    for (x of withArgs(1, 2, i & 3)) h = (h * 31 + x) | 0;
    g = closure(i & 3); h = (h * 31 + g.next().value() + g.next().value) | 0;
    for (x of destructured([i & 3, 2])) h = (h * 31 + x) | 0;
    for (x of delegating(i & 3)) h = (h * 31 + x) | 0;
    for (x of k.gen(i & 3)) h = (h * 31 + x) | 0;
    g = inner(i & 3); g.next(); if ((i & 7) === 0) g.return(9);
    g = plain(1); if ((i & 3) === 0) g.return(5); else if ((i & 3) === 1) { try { g.throw(new Error("e")); } catch (e) { h ^= 1; } } else g.next();
    h = (h * 31 + [...plain(2)].length) | 0;
  }
  return h;
}
var out = ['train ' + run(3000)];
if (!TRAIN) {
  out.push(run(3000));
  out.push(thrower(1).next().value + ' ' + (function () { try { return thrower(2).next(); } catch (e) { return e.message; } })());
  var g = plain(1); out.push(JSON.stringify([g.return(7), g.next()]));
  g = plain(1); try { g.throw(new Error("early")); } catch (e) { out.push(e.message); } out.push(JSON.stringify(g.next()));
  var many = [], i; for (i = 0; i < 20000; i++) many.push(plain(i));
  out.push(many[19999].next().value + ' ' + many.length);
  many = null;
  g = withDefault(1); out.push(JSON.stringify([g.next(), g.next(), g.next()]));
  out.push(LOG.length + ' ' + LOG.slice(0, 4).join());
  out.push(Object.prototype.toString.call(plain(1)) + ' ' + (plain(1)[Symbol.iterator]() !== undefined));
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
