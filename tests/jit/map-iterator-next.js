// next() of the iterators of Map and Set, called by name: entries added and removed meanwhile, results that are kept, wrong receivers.
var log = typeof print === "function" ? print : console.log, m = new Map(), s = new Set(), out = [];
for (var i = 0; i < 9; i++) { m.set("k" + i, i * 1.5); s.add({ i }); }
function sum(it, f) { var r = 0, e; while (!(e = it.next()).done) r += f(e.value); return r + (e.value === undefined ? 0.25 : 9); }
function keep(it) { var a = [], e; do { e = it.next(); a.push(e); } while (!e.done); a.push(it.next()); return a.length + ":" + a.map(x => x.done + "/" + Object.keys(x)).join().length; }
function change(m) { var it = m.keys(), n = 0, e; while (!(e = it.next()).done && n < 40) { n++; if (n % 3 === 0) m.delete(e.value); if (n < 6) m.set("n" + n + e.value, n); } return n + "," + m.size; }
for (var k = 0; k < 400; k++) {
  var r = [sum(m.entries(), x => x[1] + x[0].length), sum(m.values(), x => x), sum(m.keys(), x => x.length), sum(s.values(), x => x.i), sum(s.entries(), x => x[0] === x[1] ? 1 : 100), sum(new Map().keys(), x => x), keep(m.entries()), change(new Map(m))];
  if (k % 80 === 0) log(r.join(" "));
}
var nx = m.keys().next, sx = s.values().next; function call(f, it) { try { return JSON.stringify(f.call(it)); } catch (e) { return e.name; } }
for (k = 0; k < 300; k++) r = [call(nx, m.values()), call(sx, s.keys())]; log(r.join()); log(call(nx, s.keys()), call(sx, m.keys()), call(nx, {}), call(nx, 1), call(nx, [].values()), call(nx, (function* () { yield 1; })()));
var P = Object.getPrototypeOf(m.keys()), old = P.next; P.next = function () { out.push(1); return old.call(this); }; log(sum(m.values(), x => x), out.length); P.next = old; log(sum(m.values(), x => x), out.length);
