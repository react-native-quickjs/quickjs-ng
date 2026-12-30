/* Promise.all of an array goes on in the same turns as Promise.all of a generator that gives the same elements, whatever they are. */
const say = globalThis.console ? (x) => console.log(x) : print;
let failed;
function same(a, b, what) { if (a !== b) throw new Error(what + ":\n  " + a + "\n  " + b); }
const later = (v, n) => { let p = Promise.resolve(); while (n--) p = p.then(() => {}); return p.then(() => v); };
const never = new Promise(() => {});
const made = {
    empty: () => [], numbers: () => [1, 2, 3], one: () => ["a"], undefineds: () => [undefined, null], objects: () => [{ a: 1 }, [2], () => 3],
    settled: () => [Promise.resolve(1), Promise.resolve(2)], mixed: () => [0, Promise.resolve(1), later(2, 3), 3], waits: () => [later(1, 5), later(2, 1)],
    rejected: () => [1, Promise.reject("no"), 2], two_rejected: () => [Promise.reject("first"), Promise.reject("second"), later(1, 2)],
    late_rejection: () => [later(1, 1), later(0, 2).then(() => { throw "late"; }), 5], waits_and_rejected: () => [later(1, 4), Promise.reject("r")],
    thenable: () => [1, { then(f) { f("t"); } }, 2], bad_thenable: () => [{ get then() { throw "getter"; } }], nested: () => [Promise.all([1, 2]), 3],
    same_twice: () => { const p = later(7, 2); return [p, p, 1]; }, async_calls: () => [1, 2, 3].map(async (x) => x * 2),
    holes: () => [1, , 3], subclass: () => [(class extends Promise {}).resolve(4), 5], typed: () => [1.5, 2.5], long: () => Array.from({ length: 300 }, (_, i) => i % 7 ? i : Promise.resolve(i)),
};
function show(v) { return typeof v === "function" ? "function" : v instanceof Promise ? "promise" : Array.isArray(v) ? "[" + v.map(show).join() + "]" : typeof v === "object" && v ? "{" + Object.keys(v) + "}" : String(v); }
async function run(list) {
    const log = [];
    const mark = (n) => { let p = Promise.resolve(); for (let i = 0; i < n; i++) p = p.then(() => log.push(i)); return p; };
    const before = mark(12), all = Promise.all(list).then((v) => log.push("ok " + show(v)), (e) => log.push("failed " + e)), after = mark(12);
    await before; await after;
    await later(0, 20);
    return log.join(" ");
}
async function main() {
    for (let round = 0; round < 60; round++)
        for (const k in made) {
            const quiet = (a) => { for (const x of a) if (x instanceof Promise) x.catch(() => {}); return a; };
            const a = await run(quiet(made[k]())), b = quiet(made[k]());
            same(a, await run((function* () { for (let i = 0; i < b.length; i++) yield b[i]; })()), k);
        }
    /* what the program changed counts */
    const list = [1, 2], got = Promise.all(list);
    list[0] = 9; list.length = 1;
    same(show(await got), "[1,2]", "changed behind the call");
    const pending = Promise.all([1, never]);
    let turns = 0;
    pending.then(() => { turns = -1000; });
    for (let i = 0; i < 30; i++) { await 0; turns++; }
    same(turns, 30, "one that never settles");
    const own = Promise.resolve; let calls = 0;
    Promise.resolve = function (x) { calls++; return own.call(this, x); };
    await Promise.all([1, 2, 3]);
    Promise.resolve = own;
    same(calls, 3, "a replaced Promise.resolve is called");
    const then = Promise.prototype.then; calls = 0;
    Promise.prototype.then = function (...a) { calls++; return then.apply(this, a); };
    const p = Promise.all([1, 2]);
    Promise.prototype.then = then;
    await p;
    same(calls, 2, "a replaced then is called");
    Array.prototype.then = function (f) { delete Array.prototype.then; f("taken"); };
    same(await Promise.all([1]), "taken", "then of the array of results");
}
main().catch((e) => { failed = e; }).then(() => { if (failed) { say(String(failed) + "\n" + failed.stack); globalThis.std ? std.exit(1) : process.exit(1); } });
