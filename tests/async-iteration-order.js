/* What async generators and `for await` over synchronous iterators do is seen from outside only by the order of the jobs and by what the
   program's own objects are asked, and neither depends on how the engine waits. */
let log = [];
const say = x => { log.push(x); };
const ticks = async n => { for (let i = 0; i < n; i++) { await null; say("t" + i); } };
async function run(what, f, want) {
    log = [];
    const t = ticks(8);
    try { await f(); say("end"); } catch (e) { say("caught " + (e.message ?? e)); }
    await t;
    const got = log.join(" ");
    if (got !== want) throw Error(what + "\n got  " + got + "\n want " + want);
}
const thenable = (v, name) => ({ get then() { say("get-" + name); return r => { say("call-" + name); r(v); }; } });
const sync = (values, done) => ({ [Symbol.iterator]() { let i = 0; return {
    next() { say("next"); return i < values.length ? { value: values[i++], done: false } : { value: done, done: true }; },
    return() { say("return"); return {}; } }; } });
const W = {
    yields: "t0 t1 1 t2 t3 obj t4 t5 3 get-four t6 call-four t7 4 end",
    awaitsInside: "t0 1 t1 1 get-seven t2 call-seven t3 7 t4 t5 y t6 t7 end",
    rejectedYield: "t0 in no t1 t2 2 t3 t4 caught last t5 t6 t7",
    returns: "t0 t1 1 t2 fin t3 t4 9true t5 true t6 end t7",
    returnBeforeStart: "get-three t0 call-three t1 t2 3 t3 true t4 end t5 t6 t7",
    returnRejected: "t0 t1 t2 t3 caught r t4 t5 t6 t7",
    returnPoisoned: "ctor t0 t1 caught poison t2 t3 t4 t5 t6 t7",
    awaitPoisoned: "in poison t0 t1 1 t2 t3 end t4 t5 t6 t7",
    queued: "t0 b t1 {\"value\":1,\"done\":false} c t2 {\"value\":2,\"done\":false} t3 {\"done\":true} t4 {\"done\":true} t5 end t6 t7",
    overArray: "t0 t1 1 t2 t3 2 get-three t4 call-three t5 t6 3 t7 obj end",
    overRejected: "next t0 t1 1 next t2 return t3 t4 caught bad t5 t6 t7",
    overPoisoned: "next return t0 t1 caught poison t2 t3 t4 t5 t6 t7",
    overBreak: "next t0 t1 1 return t2 t3 t4 end t5 t6 t7",
    lastRejected: "next t0 t1 t2 1 next t3 t4 t5 t6 caught done t7",
    delegates: "next t0 t1 t2 1 return t3 t4 TypeError t5 true t6 end t7",
    returnThrows: "t0 return t1 t2 caught first t3 t4 t5 t6 t7",
    thenOnPrototype: "t0 t1 Foo t2 [object Object] t3 t4 then t5 t6 foo t7 then foo then foo end",
    awaitObject: "t0 true t1 t2 late t3 true t4 end t5 t6 t7",
    proxyAwaited: "ask then t0 true ask then t1 t2 true t3 t4 end t5 t6 t7",
};

const cases = {
    async yields() { async function* g() { yield 1; yield { a: 2 }; yield Promise.resolve(3); yield thenable(4, "four"); return 5; }
        for await (const v of g()) say(typeof v === "object" ? "obj" : v); },
    async awaitsInside() { async function* g() { say(await 1); say((await { b: 1 }).b); say(await thenable(7, "seven")); yield "y"; }
        for await (const v of g()) say(v); },
    async rejectedYield() { async function* g() { try { yield Promise.reject(Error("no")); } catch (e) { say("in " + e.message); } yield 2; throw Error("last"); }
        for await (const v of g()) say(v); },
    async returns() { async function* g() { try { yield 1; } finally { say("fin"); await null; } }
        const it = g(); say((await it.next()).value); const r = await it.return(Promise.resolve(9)); say(r.value + "" + r.done); say((await it.next()).done); },
    async returnBeforeStart() { async function* g() { say("never"); } const it = g(); const a = it.return(thenable(3, "three")), b = it.next(); say((await a).value); say((await b).done); },
    async returnRejected() { async function* g() {} const it = g(); await it.next(); await it.return(Promise.reject(Error("r"))); },
    async returnPoisoned() { async function* g() {} const it = g(); const p = Promise.resolve(1);
        Object.defineProperty(p, "constructor", { get() { say("ctor"); throw Error("poison"); } }); await it.return(p); },
    async awaitPoisoned() { async function* g() { const p = Promise.resolve(1); Object.defineProperty(p, "constructor", { get() { throw Error("poison"); } });
        try { await p; } catch (e) { say("in " + e.message); } yield 1; } for await (const v of g()) say(v); },
    async queued() { async function* g() { say(yield 1); say(yield 2); } const it = g();
        const all = [it.next("a"), it.next("b"), it.next("c"), it.next("d")]; for (const p of all) say(JSON.stringify(await p)); },
    async overArray() { for await (const v of [1, Promise.resolve(2), thenable(3, "three"), { o: 1 }]) say(typeof v === "object" ? "obj" : v); },
    async overRejected() { for await (const v of sync([1, Promise.reject(Error("bad")), 3])) say(v); },
    async overPoisoned() { const p = Promise.resolve(1); Object.defineProperty(p, "constructor", { get() { throw Error("poison"); } });
        for await (const v of sync([p])) say(v); },
    async overBreak() { for await (const v of sync([1, 2])) { say(v); break; } },
    async lastRejected() { async function* g() { say("r " + (yield* sync([1], Promise.reject(Error("done"))))); } for await (const v of g()) say(v); },
    async delegates() { async function* g() { const r = yield* sync([1, 2], 7); say("r" + r); } const it = g();
        say((await it.next()).value); try { await it.throw(Error("t")); } catch (e) { say(e.constructor.name); } say((await it.next()).done); },
    async returnThrows() { const it = { [Symbol.iterator]() { return { next() { return { value: Promise.reject(Error("first")), done: false }; },
        return() { say("return"); throw Error("second"); } }; } }; for await (const v of it) say(v); },
    async thenOnPrototype() { class Foo {} async function* g() { yield new Foo(); say((await new Foo()) + ""); }
        for await (const v of g()) say(v.constructor.name); Foo.prototype.then = function (r) { say("then"); r("foo"); };
        for await (const v of g()) say(v); for await (const v of [new Foo()]) say(v); },
    async awaitObject() { const o = {}; say((await o) === o); Object.prototype.then = function (r) { delete Object.prototype.then; r("late"); }; say(await o); say((await o) === o); },
    async proxyAwaited() { const p = new Proxy({}, { get(t, k) { say("ask " + String(k)); return undefined; } }); say((await p) === p); async function* g() { yield p; } for await (const v of g()) say(v === p); },
};
(async () => {
    for (const name in cases) await run(name, cases[name], W[name]);
})().catch(e => { print(e.message, e.stack); throw e; });
