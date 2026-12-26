// yield* over the engine's own iterators: values, ends, exceptions, return and throw, and what goes on meanwhile
function assert(a, b, m) { if (!Object.is(a, b)) throw Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }
function* count(n) { var got = []; for (var i = 0; i < n; i++) got.push(yield i); return "end" + got.join(); }
function* outer(n) { var a = yield* count(n); yield a; var b = yield* count(2); return a + "|" + b; }
function* deep(d) { if (d) { yield* deep(d - 1); yield d; yield* deep(d - 1); } return d; }
function drain(g, send) { var r = [], x, i = 0; while (!(x = g.next(send ? "s" + i++ : undefined)).done) r.push(x.value); r.push("=" + x.value); return r.join(); }
for (var t = 0; t < 300; t++) {
    assert(drain(outer(3), true), "0,1,2,ends1,s2,s3,0,1,=ends1,s2,s3|ends5,s6");
    assert(drain(deep(4)), "1,2,1,3,1,2,1,4,1,2,1,3,1,2,1,=4");
    assert([...deep(3)].join(), "1,2,1,3,1,2,1");
    assert(drain((function* () { yield* [1, , 3]; yield* new Map([[1, 2]]); yield* new Set("ab"); yield* "xy"; return yield* []; })()), "1,,3,1,2,a,b,x,y,=undefined");
}
// an exception comes through the outer generator, which may catch it
function* bad() { try { yield 1; yield 2; } finally { log.push("f"); } }
function* thrower() { yield 1; throw "t"; }
function* catcher() { for (;;) { try { yield* thrower(); } catch (e) { log.push(e); yield "c"; if (log.length > 5) return "done"; } } }
var log = []; assert(drain(catcher()), "1,c,1,c,1,c,1,c,1,c,1,c,=done"); assert(log.join(), "t,t,t,t,t,t");
var g = (function* () { yield* thrower(); })(); g.next(); try { g.next(); assert(0, 1); } catch (e) { assert(e, "t"); } assert(g.next().done, true);
log = []; g = (function* () { yield* bad(); })(); g.next(); assert(g.return(7).value, 7); assert(log.join(), "f"); assert(g.next().done, true);
g = (function* () { yield* bad(); })(); g.next(); g.next(); try { g.throw("x"); } catch (e) { log.push(e); } assert(log.join(), "f,f,x");
// the outer generator is running while the inner one is
var self = (function* () { yield* (function* () { yield 0; try { self.next(); } catch (e) { yield e.name; } try { self.return(); } catch (e) { yield e.name; } })(); yield "after"; })();
assert(drain(self), "0,TypeError,TypeError,after,=undefined");
// the inner one is used from elsewhere, and what it returned is given once
var inner = count(3), o = (function* () { return yield* inner; })();
assert(o.next().value, 0); assert(inner.next("q").value, 1); assert(o.next("w").value, 2); assert(o.next("e").value, "endq,w,e"); assert(inner.next().value, undefined);
inner = count(2); o = (function* () { return yield* inner; })(); o.next(); inner.next(); inner.next(); assert(o.next().value, undefined);
inner = count(2); o = (function* () { yield* inner; yield* inner; return 5; })(); assert(drain(o), "0,1,=5"); assert(inner.next().done, true);
// changed methods: `next` is read once, before the first call
var proto = Object.getPrototypeOf(Object.getPrototypeOf(count(1))), next = proto.next, calls = 0;
o = (function* () { return yield* count(3); })(); o.next(); proto.next = function (v) { calls++; return next.call(this, v); }; assert(next.call(o).value, 1);
function* later() { return yield* count(2); } assert(drain(later()), "0,1,=end,"); assert(calls > 5, true); proto.next = next;
// a result object of a foreign iterator is handed on as it is
var res = { value: 1, done: false, extra: 1 }, f = { [Symbol.iterator]() { return this; }, next() { return res; } };
o = (function* () { yield* (function* () { yield* f; })(); })(); assert(o.next() === res, true); assert(o.next() === res, true);
// arrays that change while they are handed on
var arr = [1, 2]; o = (function* () { yield* arr; yield "z"; })(); o.next(); arr.push(3); assert(drain(o), "2,3,z,=undefined");
// a stack trace names every generator, and the method, on the way
function* st() { yield 1; yield Error("a").stack; yield Error("a").stack; }
function* s2() { yield* st(); }
function* s3() { yield* s2(); }
o = s3(); o.next(); var names = o.next().value.split("\n").map((l) => l.trim().split(" ")[1]).filter((n) => /^(st|s2|s3|next)$/.test(n)).join();
assert(names.startsWith("st,next,s2,next,s3") || names === "st,s2,s3", true, names);   // V8 names the methods otherwise
// deep recursion ends in an error that can be caught
function* rec(n) { yield n; yield* rec(n + 1); }
var m = 0; try { for (var v of rec(0)) { m = v; if (v > 20000) break; } } catch (e) { assert(e instanceof RangeError || e.name === "InternalError", true, e.name); } assert(m > 50, true);
(typeof print === "function" ? print : console.log)("ok");
