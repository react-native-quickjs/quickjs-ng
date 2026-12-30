// The promise of a call that only the `await` behind it gets is not made when nothing needs it. A program sees no difference to a call whose promise
// is kept first: the turns, what is thrown and where, the stack of an error, and how deep functions call each other.
function assert(ok, what) { if (!ok) throw new Error("assertion failed: " + what); }
function same(got, want, what) { assert(String(got) === String(want), what + ": " + got + " instead of " + want); }
const log = [];
const names = (e) => String(e.stack).split("\n").map((l) => /^\s*at (?:async )?([\w.]+)/.exec(l)?.[1]).filter((n) => /^(f|g|h|gen|sync)\d*$/.test(n)).join();

const plain = async (x) => x;
const obj = { async m(a, b) { return this === obj ? a + b : -1; }, async later(x) { await null; return x; } };
class C { #p = 5; async #q() { return this.#p; } async r() { return await this.#q(); } static async s(...a) { await null; return a.length; } }
const bound = plain.bind(null, 9);

async function values() {
    const p = Promise.resolve("in"), thenable = { then(f) { f("then"); } }, o = {};
    same(await plain(1), 1, "a value");
    same(await plain(p), "in", "a promise");
    same(await plain(thenable), "then", "a thenable");
    assert(await plain(o) === o, "an object");
    same(await obj.m(2, 3), 5, "a method");
    same(await obj.later("x"), "x", "one that waits");
    same(await obj.later(p), "in", "one that waits and gives a promise");
    same(await new C().r(), 5, "a private method");
    same(await C.s(1, 2, 3), 3, "a rest parameter");
    same(await bound(), 9, "a bound function");
    same(await plain.call(null, 8), 8, "call");
    same(await (async () => {})(), undefined, "nothing");
}

// how many turns each takes, against a chain of then() that counts them
async function turns(f) {
    let n = 0, on = true;
    (async () => { let p = Promise.resolve(); while (on) { p = p.then(() => { n++; }); await p; } })();
    await null;
    const from = n;
    await f();
    const r = n - from;
    on = false;
    return r;
}
async function* gen(n, inner) { for (let i = 0; i < n; i++) { if (inner) await inner(i); yield i; } }
const pairs = {
    value: [async () => { await plain(1); }, async () => { const p = plain(1); await p; }],
    promise: [async () => { await plain(Promise.resolve(1)); }, async () => { const p = plain(Promise.resolve(1)); await p; }],
    thenable: [async () => { await plain({ then(f) { f(); } }); }, async () => { const p = plain({ then(f) { f(); } }); await p; }],
    waits: [async () => { await obj.later(1); }, async () => { const p = obj.later(1); await p; }],
    nested: [async () => { await (async () => { await obj.later(1); await plain(2); })(); }, async () => { const p = (async () => { const q = obj.later(1); await q; const r = plain(2); await r; })(); await p; }],
    generator: [async () => { for await (const x of gen(3)); }, async () => { const g = gen(3); for (;;) { const p = g.next(), r = await p; if (r.done) break; } }],
    generatorWaits: [async () => { for await (const x of gen(3, obj.later)); }, async () => { const g = gen(3, obj.later); for (;;) { const p = g.next(), r = await p; if (r.done) break; } }],
    rejects: [async () => { try { await (async () => { throw 1; })(); } catch {} }, async () => { const p = (async () => { throw 1; })(); try { await p; } catch {} }],
    rejectsLate: [async () => { try { await (async () => { await null; throw 1; })(); } catch {} }, async () => { const p = (async () => { await null; throw 1; })(); try { await p; } catch {} }],
};
async function sameTurns() {
    for (const k in pairs) {
        const a = await turns(pairs[k][0]), b = await turns(pairs[k][1]);
        same(a, b, "turns of " + k);
        assert(a > 0, "it takes turns: " + k);
    }
}

// jobs queued on the way run where they would
async function order(call) {
    log.length = 0;
    const f = async () => {
        await null;
        log.push("f1");
        queueMicrotask(() => log.push("job1"));
        log.push("f2");
        return "f";
    };
    await null;
    log.push(await call(f), "back");
    queueMicrotask(() => log.push("job2"));
    await null;
    log.push("end");
    return log.join();
}

// several at once
async function many() {
    log.length = 0;
    const f = async (i) => { log.push("f" + i); await null; log.push("g" + i); };
    const each = async (i) => { log.push("in" + i); await f(i); log.push("out" + i); };
    await Promise.all([each(1), each(2), each(3)]);
    same(log, "in1,f1,in2,f2,in3,f3,g1,g2,g3,out1,out2,out3", "several at once");
}

// errors: the frames of the callers are gone once the function has waited
async function f1(wait) { if (wait) await null; return f2(wait); }
function f2() { return new Error("here"); }
async function stacks() {
    const near = async function g1(wait) { return await f1(wait); };
    const far = async function g2(wait) { const p = f1(wait); return await p; };
    for (const wait of [false, true]) {
        same(names(await near(wait)), names(await far(wait)).replace(/g2/g, "g1"), "stack, waits: " + wait);
        await null;
        same(names(await near(wait)), names(await far(wait)).replace(/g2/g, "g1"), "stack in a job, waits: " + wait);
    }
}
async function* gen1(wait) { if (wait) await null; yield new Error("here"); }
async function generatorStacks() {
    for (const wait of [false, true]) {
        await null;
        let a, b;
        for await (const e of gen1(wait)) a = names(e);
        const it = gen1(wait), p = it.next();
        b = names((await p).value);
        same(a, b, "stack in a generator, waits: " + wait);
    }
}

// a function that waits before it calls itself does not need more stack the deeper it gets
async function deep(n) { await null; return n === 0 ? 0 : 1 + await deep(n - 1); }
async function* down(n) { await null; if (n > 0) for await (const x of down(n - 1)) yield x + 1; else yield 0; }

// iterables that are not async
async function iterables() {
    let s = "";
    for await (const x of ["a", Promise.resolve("b"), { then(f) { f("c"); } }]) s += x;
    for await (const x of new Set([1, 2])) s += x;
    for await (const x of (function* () { yield 3; yield Promise.resolve(4); return 5; })()) s += x;
    same(s, "abc1234", "values");
    log.length = 0;
    const it = { i: 0, next() { log.push("next"); return { value: ++this.i === 3 ? Promise.reject("no") : this.i, done: false }; }, return() { log.push("return"); return {}; }, [Symbol.iterator]() { return this; } };
    try { for await (const x of it) log.push(x); } catch (e) { log.push(e); }
    same(log, "next,1,next,2,next,return,no", "one that rejects");
    log.length = 0; it.i = 5;
    for await (const x of it) { log.push(x); if (x === 7) break; }
    same(log, "next,6,next,7,return", "left early");
    let bad = { next() { throw "next"; }, [Symbol.iterator]() { return this; } };
    try { for await (const x of bad); assert(false, "it throws"); } catch (e) { same(e, "next", "next throws"); }
    bad = { next() { return 1; }, [Symbol.iterator]() { return this; } };
    try { for await (const x of bad); assert(false, "it throws"); } catch (e) { assert(e instanceof TypeError, "no object"); }
    bad = { next() { return { done: false, get value() { throw "value"; } }; }, [Symbol.asyncIterator]() { return this; } };
    try { for await (const x of bad); assert(false, "it throws"); } catch (e) { same(e, "value", "value throws"); }
    bad = { n: 0, async next() { return { done: ++this.n > 2, value: this.n }; }, [Symbol.asyncIterator]() { return this; } };
    s = ""; for await (const x of bad) s += x;
    same(s, "12", "an async next");
}

// a generator that is asked again while it runs
async function again() {
    log.length = 0;
    let g, q;
    const make = async function* () { q = g.next(); yield 1; await null; yield 2; };
    g = make();
    const r = await g.next();
    log.push(r.value, (await q).value, (await g.next()).done);
    same(log, "1,2,true", "asked again");
    async function* closes() { try { yield 1; yield 2; } finally { await null; log.push("closed"); } }
    log.length = 0;
    for await (const x of closes()) break;
    log.push("after");
    same(log, "closed,after", "closed");
}

const go = async () => {
    for (let i = 0; i < 40; i++) {
        await values();
        await sameTurns();
        same(await order((f) => f()), "f1,f2,job1,f,back,job2,end", "order");
        same(await order(async (f) => { return await f(); }), "f1,f2,job1,f,back,job2,end", "order, nested");
        await many();
        await stacks();
        await generatorStacks();
        await iterables();
        await again();
    }
    same(await deep(20000), 20000, "deep");
    for await (const x of down(300)) same(x, 300, "deep generators");
};
const say = typeof print === "function" ? print : console.log;
go().then(() => say("ok"), (e) => { say(String(e) + "\n" + e.stack); if (typeof process === "object") process.exitCode = 1; });
