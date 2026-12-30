/* `new Promise` in code that runs often does what it does the first time: what is thrown before and after it was resolved, a resolving function
   that is kept, thenables, executors that change, and what a backtrace shows. */
const N = 20000, log = [];
function same(a, b, what) { if (a !== b) throw new Error(what + ": " + a + " and not " + b); }
let kept = [], stacks = new Set();

function plain(i) { return new Promise((r) => r(i)); }
function throwing(i) { return new Promise((r) => { if (i % 3 === 0) throw i; r(i); }); }
function late(i) { return new Promise((r) => { r(i); if (i % 2) throw new Error("ignored"); }); }
function escapes(i) { return new Promise((r) => { kept.push(r); }); }
function thenable(i) { return new Promise((r) => r({ then(f) { f(i + 1); } })); }
function twice(i) { return new Promise((r) => { r(i); r(i + 1); }); }
function none(i) { return new Promise(() => i); }
function two(i) { return new Promise((r, j) => (i & 1 ? j(i) : r(i))); }
function counts(i) { return new Promise(function () { arguments[0](arguments.length); }); }
function given(f) { return new Promise(f); }
function self(i) { let p = new Promise((r) => { kept[0] = () => r(p); }); kept[0](); return p; }
function traced(i) { return new Promise((r) => { if (i % 500 === 0) stacks.add(new Error("x").stack.replace(/:\d+/g, "")); r(i); }); }
class Sub extends Promise {}
function sub(i) { return new Sub((r) => r(i)); }

async function all() {
    let s = 0, bad = 0;
    for (let i = 0; i < N; i++) {
        s += await plain(i);
        try { s += await throwing(i); } catch (e) { same(e, i, "thrown"); bad++; }
        s -= await late(i);
        same(await thenable(i), i + 1, "thenable");
        same(await twice(i), i, "twice");
        same(await counts(i), 2, "arguments.length");
        same(none(i) instanceof Promise, true, "a promise");
        try { same(await two(i), i, "two"); same(i & 1, 0, "resolved"); } catch (e) { same(e, i, "rejected"); }
        await traced(i);
        if (i % 16 === 0) same(sub(i) instanceof Sub, true, "a subclass");
    }
    same(bad, Math.ceil(N / 3), "how many threw");
    kept = [];
    const ps = [];
    for (let i = 0; i < 3000; i++) ps.push(escapes(i));
    kept.forEach((r, i) => r(i * 2));
    same((await Promise.all(ps)).reduce((a, b) => a + b, 0), 3000 * 2999, "kept functions");
    for (let i = 0; i < 3000; i++) {
        same(await given(i % 7 ? (r) => r(i) : (r) => r(-i)), i % 7 ? i : -i, "given");
        try { given(i % 5 ? null : {}); same(1, 2, "not a function"); } catch (e) { same(e instanceof TypeError, true, "TypeError"); }
        try { await self(i); same(1, 2, "itself"); } catch (e) { same(e instanceof TypeError, true, "itself"); }
    }
    try { Promise((r) => r(1)); same(1, 2, "without new"); } catch (e) { same(e instanceof TypeError, true, "without new"); }
    same(stacks.size, 1, "backtraces: " + [...stacks].join(" | "));
    log.push("done");
}
let failed;
all().catch((e) => { failed = e; }).then(() => { if (failed) { (globalThis.console || { log: print }).log(String(failed) + failed.stack); globalThis.std ? std.exit(1) : process.exit(1); } if (log[0] !== "done") throw new Error("not done"); });
