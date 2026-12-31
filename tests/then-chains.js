// then() on ordinary promises: the order of the jobs, what a handler can return, and what is freed when nothing settles
import { assert } from "./assert.js";

const log = [];
const say = (x) => { log.push(x); };
// a host brings its own
const queueMicrotask = globalThis.queueMicrotask ?? ((f) => { Promise.resolve().then(f); });

async function order() {
    // two chains and other jobs take turns
    let a = Promise.resolve(0), b = Promise.resolve(0);
    for (let i = 0; i < 4; i++) a = a.then(() => say("a" + i));
    queueMicrotask(() => say("m0"));
    for (let i = 0; i < 4; i++) b = b.then(() => { say("b" + i); if (i === 1) queueMicrotask(() => say("m1")); });
    await Promise.all([a, b]);
    // a chain alone, with a job that comes in between
    let c = Promise.resolve(1);
    for (let i = 0; i < 6; i++) c = c.then((x) => { say("c" + x); if (x === 3) Promise.resolve().then(() => say("in between")); return x + 1; });
    say(await c);
    // several wait for one promise
    let settle;
    const p = new Promise((f) => { settle = f; });
    const many = [1, 2, 3].map((k) => p.then((x) => { say("w" + k + x); return k; }));
    settle("!");
    say((await Promise.all(many)).join());
}

async function outcomes() {
    const thenable = { then(f) { say("thenable"); f("t"); } };
    const seen = async (p) => say(await p.then((x) => "v:" + String(x), (e) => "e:" + (e instanceof Error ? e.message : String(e))));
    const from = (f, ...more) => Promise.resolve("s").then(f, ...more);
    await seen(from(() => thenable));
    await seen(from(() => Promise.resolve("inner")));
    await seen(from(() => Promise.reject("refused")));
    await seen(from(() => { throw new Error("thrown"); }));
    await seen(from(undefined));
    await seen(from(null, 3));
    await seen(from(function (a, b, c, d) { return [this === undefined || this === globalThis, a, b, c, d, arguments.length].join(); }));
    await seen(from(async (x) => x + "async"));
    await seen(from(((x, y) => x + y).bind(null, "bound ")));
    await seen(from(String));
    await seen(from(() => Symbol("s")));
    await seen(from(() => 12345678901234567890n));
    await seen(from(() => "text" + Math.sqrt(4)));
    const self = from(() => self);
    await seen(self);
    await seen(Promise.reject("r").then(() => 1));
    await seen(Promise.reject("r").then(() => 1).then(() => 2).catch((e) => e + " caught"));
    await seen(from(() => 7).finally(() => { say("finally"); }));
    await seen(Promise.reject("r").then(undefined, (e) => e + "!").then((x) => x + "?"));
    class P extends Promise {}
    const q = P.resolve(1).then((x) => x + 1);
    say(q instanceof P);
    await seen(q);
}

// functions made in a coroutine, with variables of their own and without
async function functions() {
    const kept = [];
    for (let i = 0; i < 300; i++) {
        let own = i;
        const add = (n) => { own += n; return own; };
        kept.push(add);
        await add(1);
        assert(own, i + 1);
        if (i % 50 === 0) await Promise.resolve().then(() => add(1));
    }
    let sum = 0;
    for (const f of kept) sum += f(0);
    assert(sum, 300 * 299 / 2 + 300 + 6);
}
function* numbers(n) {
    let at = 0;
    const step = () => at++, look = () => at;
    for (let i = 0; i < n; i++) { step(); yield look; }
}
function generators() {
    const all = [];
    for (let k = 0; k < 200; k++) {
        const it = numbers(5);
        for (let i = 0; i <= k % 5; i++) all.push(it.next().value);       // most are left where they stand
    }
    assert(all.reduce((s, f) => s + f(), 0), 40 * (1 + 4 + 9 + 16 + 25));
}

// promises that something waits for and that nothing settles
async function dropped() {
    let alive = [];
    for (let i = 0; i < 60000; i++) {
        const big = [i, { i }];
        const p = new Promise(() => { });
        p.then(() => big).then((x) => x[0]);
        (async () => { await p; big.push(p); })();
        if (i % 1000 === 0) { let go; alive.push([i, new Promise((f) => { go = f; }).then((x) => x + big[0]), go]); }
        if (i % 5000 === 0) await null;
    }
    alive.forEach(([, , go], k) => go(k));
    const got = await Promise.all(alive.map((x) => x[1]));
    assert(got.every((x, k) => x === k + k * 1000));
}

// one chain as long as this is not one job
async function long() {
    let p = Promise.resolve(0), n = 0;
    for (let i = 0; i < 20000; i++) p = p.then((x) => { n++; return x + 1; });
    assert(await p, 20000);
    assert(n, 20000);
    let k = 0;
    const again = () => ++k < 5000 ? Promise.resolve().then(again) : k;
    assert(await again(), 5000);
}

for (let round = 0; round < 40; round++) {
    log.length = 0;
    await order();
    await outcomes();
    assert(log.join(" "), "a0 m0 b0 a1 b1 a2 m1 b2 a3 b3 c1 c2 c3 in between c4 c5 c6 7 w1! w2! w3! 1,2,3 " +
        "thenable v:t v:inner e:refused e:thrown v:s v:s v:true,s,,,,1 v:sasync v:bound s v:s v:Symbol(s) v:12345678901234567890 v:text2 " +
        "e:SELF e:r v:r caught finally v:7 v:r!? true v:2".replace("SELF", log.find((x) => /self|cycle/i.test(x)).slice(2)));
    await functions();
    generators();
}
await dropped();
await long();
