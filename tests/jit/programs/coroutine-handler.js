var log = [];
function boom(x) { throw new Error("boom " + x); }
function assertEq(a, b) { a = String(a); b = String(b); if (a !== b) throw new Error("expected " + b + ", got " + a); }
function* ret(f, x) { try { return f(x); } catch (e) { return "caught " + e.message; } }
function* fin(f, x) { try { f(x); } finally { log.push("fin" + x); } }
function* both(f, x) { try { return f(x); } catch (e) { log.push(e.message); return 1; } finally { log.push("f"); } }
function* mid(f, x) { try { yield x; f(x); } catch (e) { yield "in " + e.message; } yield "after"; return "end"; }
function* nest(f, x) { try { try { yield 1; f(x); } finally { log.push("inner"); yield 2; } } catch (e) { yield e.message; f("again"); } }
function* again(f, x) { for (var i = 0; i < 3; i++) try { yield i; f(i); } catch (e) { yield e.message; } }
function* same(f) { var n = 0; for (;;) { try { f(n); } catch (e) { if (n++ > 2) return n; yield e.message; } } }
var closed = 0;
var it = { [Symbol.iterator]() { return { next() { return { value: 1, done: false }; }, return() { closed++; return {}; } }; } };
function* loop(f, x) { for (var v of it) { f(x); yield v; } }
function* loop2(f, x) { for (var v of it) { yield v; f(x); } }
function* prop(o) { try { yield 0; return o.a.b; } catch (e) { return e instanceof TypeError; } }
function drain(g) { var r = [], s; while (!(s = g.next()).done) r.push(s.value); r.push("=" + s.value); return r.join(); }
for (var i = 0; i < 40; i++) {
  log = []; closed = 0;
  assertEq(drain(ret(boom, i)), "=caught boom " + i);
  try { drain(fin(boom, i)); assertEq(1, 2); } catch (e) { assertEq(e.message, "boom " + i); }
  assertEq(drain(both(boom, i)), "=1");
  assertEq(log.join(), "fin" + i + ",boom " + i + ",f");
  assertEq(drain(mid(boom, i)), i + ",in boom " + i + ",after,=end");
  log = []; var g = nest(boom, i); g.next(); assertEq(g.next().value, 2); assertEq(g.next().value, "boom " + i); assertEq(log.join(), "inner");
  try { g.next(); assertEq(1, 2); } catch (e) { assertEq(e.message, "boom again"); } assertEq(g.next().done, true);
  assertEq(drain(again(boom)), "0,boom 0,1,boom 1,2,boom 2,=undefined");
  assertEq(drain(same(boom)), "boom 0,boom 1,boom 2,=4");
  try { drain(loop(boom, i)); assertEq(1, 2); } catch (e) { assertEq(e.message, "boom " + i); }
  try { drain(loop2(boom, i)); assertEq(1, 2); } catch (e) { assertEq(e.message, "boom " + i); }
  assertEq(closed, 2);
  assertEq(drain(prop(i % 2 ? {} : { a: { b: false } })), i % 2 ? "0,=true" : "0,=false");
}
print("passed");
