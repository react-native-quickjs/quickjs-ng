// The order in which the reactions of promises run, and what they see. Prints a line for each step; the same in every engine.
var out = [], put = (...a) => out.push(a.join(" ")), P = Promise;
var show = globalThis.print || console.log;
function later(n, f) { return n ? P.resolve().then(() => later(n - 1, f)) : f(); }
// several reactions of one promise, before and after it is settled
var go, wait = new P(r => go = r);
for (let i = 0; i < 5; i++) wait.then(v => put("wait", i, v));
wait.then(v => { put("adds"); wait.then(() => put("added late")); });
go("a"); go("b");
wait.then(v => put("after", v));
// rejections, handlers which are missing, throwing handlers, finally
var bad = P.reject("no");
bad.then(() => put("never"), e => put("rejected", e)).then(() => { throw "thrown"; }).catch(e => put("caught", e)).finally(() => put("finally"));
bad.then(1, 2).then(3, 4).catch(e => put("through", e));
P.resolve(1).then().then(v => put("value through", v));
// a promise resolved with promises, in every state
P.resolve(P.resolve(2)).then(v => put("same", v));
new P(r => r(P.resolve(3))).then(v => put("follows", v));
new P(r => r(P.reject(4))).catch(v => put("follows rejected", v));
new P(r => r(wait)).then(v => put("follows wait", v));
var give, open = new P(r => give = r), chain = new P(r => r(open));
chain.then(v => put("follows open", v)); later(3, () => give("open"));
var self = new P(r => later(1, () => r(self))); self.catch(e => put("self", e instanceof TypeError));
// thenables, with getters
new P(r => r({ get then() { put("asks then"); return (a, b) => { put("then runs"); a("t1"); b("t2"); a("t3"); }; } })).then(v => put("thenable", v));
new P(r => r({ then() { throw "bad then"; } })).catch(v => put("thenable", v));
new P(r => r({ get then() { throw "bad getter"; } })).catch(v => put("thenable", v));
new P(r => r({ then: 5 })).then(v => put("no thenable", v.then));
// own `then` and `constructor`, subclasses, species
var own = P.resolve("own"); own.then = function (a, b) { put("own then"); return P.prototype.then.call(this, a, b); };
new P(r => r(own)).then(v => put(v));
class Q extends P { constructor(f) { super(f); put("makes Q"); } }
var q = Q.resolve(6), q2 = q.then(v => { put("q", v); return 7; });
put(q2 instanceof Q, P.resolve(q) === q, Q.resolve(q) === q); q2.then(v => put("q2", v));
new P(r => r(q2)).then(v => put("follows q2", v));
class S extends P { static get [Symbol.species]() { put("species"); return P; } }
var s2 = S.resolve(8).then(v => v + 1); put(s2 instanceof S, s2 instanceof P); s2.then(v => put("s2", v));
var odd = P.resolve("odd"); odd.constructor = { [Symbol.species]: function (f) { put("odd species"); f(() => put("odd resolve"), () => put("odd reject")); } };
odd.then(v => put("odd", v)); new P(r => r(odd)).then(v => put("follows", v));
// async functions: values, promises, thenables, throws
async function run(name, ...a) { for (var x of a) { try { put(name, await x); } catch (e) { put(name, "caught", e); } } return name + " done"; }
run("A", 1, "two", undefined, null, 5n, Symbol.iterator.description).then(v => put(v));
run("B", P.resolve("p"), P.reject("r"), wait, { then(a) { a("then"); } }, new P(r => r(P.resolve("deep"))), q).then(v => put(v));
(async () => { throw "async throw"; })().catch(e => put(e));
(async () => { await null; throw "late throw"; })().catch(e => put(e));
(async () => P.resolve("returned"))().then(v => put(v));
(async function* () { yield 1; yield P.resolve(2); try { yield P.reject(3); } catch (e) { put("gen caught", e); yield 4; } return 5; })().next().then(v => put("gen", v.value, v.done));
(async () => { for await (var x of (async function* () { yield 1; yield P.resolve(2); })()) put("for await", x); for await (var y of [P.resolve("x"), "y"]) put("for await", y); })();
// all of them together
P.all([1, P.resolve(2), wait]).then(v => put("all", v)); P.all([P.reject("x"), 1]).catch(v => put("all", v));
P.allSettled([1, P.reject(2)]).then(v => put(JSON.stringify(v))); P.any([P.reject(1), later(2, () => "any")]).then(v => put(v)); P.race([later(3, () => 1), later(1, () => 2)]).then(v => put("race", v));
queueMicrotask(() => put("microtask"));
// many at once, more than are looked at ahead
var sum = 0; for (let i = 0; i < 100; i++) P.resolve(i).then(v => new P(r => r(P.resolve(v)))).then(v => { sum += v; });
later(40, () => { put("sum", sum); P.prototype.then = function () { put("patched"); }; new P(r => r(P.resolve(1))); }).then;
(async () => { for (var i = 0; i < 200; i++) await i; for (var l of out) show(l); })();
