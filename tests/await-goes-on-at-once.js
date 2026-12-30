// An `await` of what is there already goes on without a job of its own when nothing else waits to run. No program can tell: the turns are those of
// the specification, whatever is queued, thrown, pending or watched.
function assert(ok, what) { if (!ok) throw new Error("assertion failed: " + what); }
function same(got, want, what) { assert(String(got) === String(want), what + ": " + got + " instead of " + want); }

const log = [];
const tick = (n) => { let p = Promise.resolve(); for (let i = 0; i < n; i++) p = p.then(() => {}); return p; };

async function counts(name, n) {
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += await i;
        log.push(name + i);
    }
    return sum;
}

// two that run by turns
async function byTurns() {
    log.length = 0;
    const got = await Promise.all([counts("a", 4), counts("b", 4)]);
    same(log, "a0,b0,a1,b1,a2,b2,a3,b3", "turns");
    same(got, "6,6", "sums");
}

// a job queued on the way comes first, one queued in that job after
async function queued() {
    log.length = 0;
    await null;
    log.push("one");
    queueMicrotask(() => { log.push("job"); queueMicrotask(() => log.push("late")); });
    log.push("two");
    await null;
    log.push("three");
    await null;
    log.push("four");
    await null;
    same(log, "one,two,job,three,late,four", "a job on the way");
}

// what is awaited: values, promises, thenables, rejections
async function kinds() {
    const fine = Promise.resolve("fine"), bad = Promise.reject(new Error("bad"));
    const never = { get then() { log.push("then"); return undefined; } };
    log.length = 0;
    await null;
    same(await fine, "fine", "a promise");
    same(await fine, "fine", "a promise again");
    let caught = 0;
    for (let i = 0; i < 3; i++) {
        try { await bad; assert(false, "it is rejected"); } catch (e) { caught++; same(e.message, "bad", "the reason"); }
        try { await 1; await fine; throw i; } catch (e) { same(e, i, "thrown behind"); }
    }
    same(caught, 3, "rejections");
    assert(await never === never, "an object with a then that is none");
    same(log, "then", "its then is asked for once");
    same(await { then(f) { log.push("called"); f(7); } }, 7, "a thenable");
    const o = { x: 1 };
    assert(await o === o, "an object");
    assert(await undefined === undefined, "undefined");
    same(await 10n, 10n, "a bigint");
    const own = Promise.resolve(3); own.constructor = {};
    same(await own, 3, "a promise with a constructor of its own");
    class Sub extends Promise {}
    same(await Sub.resolve(4), 4, "a subclass");
    let go; const later = new Promise((r) => { go = r; });
    queueMicrotask(() => go("later"));
    same(await later, "later", "a pending one");
}

// a chain of then() beside it sees as many turns as the specification says
async function against() {
    log.length = 0;
    tick(0).then(() => log.push("t1")).then(() => log.push("t2")).then(() => log.push("t3")).then(() => log.push("t4"));
    (async () => { await null; log.push("f1"); await null; log.push("f2"); await Promise.resolve(); log.push("f3"); })();
    await tick(8);
    same(log, "t1,f1,t2,f2,t3,f3,t4", "beside a chain");
}

// in a try, a finally and nested loops, with values kept over the await
async function kept(n) {
    let s = "", k = 0.5;
    const seen = [];
    for (let i = 0; i < n; i++) {
        const o = { i, half: i + k };
        for (let j = 0; j < 2; j++) {
            const got = await (j ? o : o.half);
            if (j ? got !== o : got !== i + 0.5) throw new Error("lost " + i + " " + j);
        }
        seen.push(() => o.i);
        if (i % 50 === 0) s += await ("" + seen[i]());
        try { if (i % 7 === 0) await Promise.reject(i); } catch (e) { if (e !== i) throw e; } finally { k = await 0.5; }
    }
    same(seen.reduce((a, f) => a + f(), 0), n * (n - 1) / 2, "closures");
    return s;
}

// an ordinary call returns when the function waits, also from one that goes on at once
async function calls() {
    log.length = 0;
    await null;
    const p = (async () => { log.push("in"); await null; log.push("behind"); return 5; })();
    log.push("out");
    same(await p, 5, "its value");
    same(log, "in,out,behind", "an ordinary call");
}

// generators
async function* gen(n) {
    for (let i = 0; i < n; i++) {
        const v = await i;
        log.push("g" + v);
        yield v;
        await null;
    }
}
async function generators() {
    log.length = 0;
    let sum = 0;
    for await (const v of gen(400)) sum += v;
    same(sum, 79800, "for await");
    log.length = 0;
    const g = gen(3), all = [g.next(), g.next(), g.next(), g.next()];
    log.push("asked");
    const got = await Promise.all(all);
    same(got.map((r) => r.value + ":" + r.done), "0:false,1:false,2:false,undefined:true", "requests ahead");
    same(log, "asked,g0,g1,g2", "their turns");
}

// a program that never stops awaiting lets the others in when they are there
async function long() {
    let stop = false, n = 0;
    queueMicrotask(() => { queueMicrotask(() => { stop = true; }); });
    while (!stop) { await null; n++; }
    same(n, 2, "stopped");
    n = 0;
    for (let i = 0; i < 5000; i++) n += await 1;
    same(n, 5000, "many");
}

(async () => {
    for (let i = 0; i < 30; i++) {
        await byTurns();
        await queued();
        await kinds();
        await against();
        await calls();
        await generators();
        await long();
    }
    same(await kept(600), "050100150200250300350400450500550", "kept");
    log.push("done");
})().then(() => { if (log[log.length - 1] !== "done") throw new Error("not done"); if (typeof print === "function") print("ok"); else console.log("ok"); },
         (e) => { const s = String(e) + "\n" + e.stack; if (typeof print === "function") { print(s); } else { console.log(s); process.exitCode = 1; } });
