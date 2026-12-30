/* Async functions without an `await`, called often: the call gives a promise also where the function calls itself, what the body throws rejects
   it, `this` and the arguments arrive, bodies that change their mind go on right, and a backtrace shows nothing of the engine. */
const N = 20000, stacks = new Set();
function same(a, b, what) { if (a !== b) throw new Error(what + ": " + a + " and not " + b); }

async function one() { return 1; }
async function add(a, b) { return a + b; }
async function rest(...a) { return a.length; }
async function count() { return arguments.length; }
async function fails(i) { if (i % 3 === 0) throw i; return i; }
async function catches(i) { try { if (i & 1) throw i; return 0; } catch (e) { return e; } finally { stacks.size; } }
async function nested(p) { return p; }
async function thenable(i) { return { then(f) { f(i); } }; }
async function again(n) { if (n === 0) return 0; const p = again(n - 1); if (!(p instanceof Promise)) throw new Error("no promise"); return p; }
async function traced(i) { if (i % 500 === 0) stacks.add(new Error("x").stack.replace(/:\d+/g, "")); return i; }
async function loops(n) { let s = 0; for (let i = 0; i < n; i++) s += i; return s; }
async function kept(i) { let v = i; return () => v++; }
function* gen(n) { if (n > 0) { const g = gen(n - 1); if (typeof g.next !== "function") throw new Error("no generator"); } return n; }
class C { #x = 5; async get(y) { return this.#x + y; } static async make() { return new C(); } }

let failed, done = false;
async function all() {
    const c = new C();
    let bad = 0;
    for (let i = 0; i < N; i++) {
        const p = one();
        same(p instanceof Promise, true, "a promise");
        same(await p, 1, "one");
        same(await add(i, i % 4000 === 3999 ? "x" : 1), i % 4000 === 3999 ? i + "x" : i + 1, "add");
        same(await rest(i, i, i), 3, "rest");
        same(await count(i, i), 2, "arguments");
        try { same(await fails(i), i, "fails"); } catch (e) { same(e, i, "thrown"); bad++; }
        same(await catches(i), i & 1 ? i : 0, "catches");
        same(await nested(Promise.resolve(i)), i, "a promise returned");
        same(await thenable(i), i, "a thenable returned");
        same(await c.get(i), i + 5, "this");
        await traced(i);
        if (i % 16 === 0) {
            same((await C.make()) instanceof C, true, "static");
            same(await again(6), 0, "calls itself");
            same(await loops(i % 64), (i % 64) * (i % 64 - 1) / 2, "loops");
            const f = await kept(i);
            same(f() + f(), 2 * i + 1, "a closure");
            same(gen(4).next().value, 4, "a generator that calls itself");
        }
    }
    same(bad, Math.ceil(N / 3), "how many threw");
    for (let i = 0; i < 300; i++) try { C.prototype.get.call({}, 1).then(() => { failed = new Error("private"); }, () => {}); } catch (e) { failed = new Error("thrown and not rejected"); }
    /* the turns in which they go on */
    let order = "";
    for (let i = 0; i < 2000; i++) {
        order = "";
        await Promise.all([one().then(() => { order += "a"; }), nested(one()).then(() => { order += "b"; }), Promise.resolve().then(() => { order += "c"; }).then(() => { order += "d"; }).then(() => { order += "e"; })]);
        same(order, "acdeb".length === order.length ? order : "", "every one ran");
        if (i === 0) all.order = order;
        same(order, all.order, "the order");
    }
    same(all.order, "acdbe", "the order of the first");
    same(stacks.size, 1, "backtraces: " + [...stacks].join(" | "));
    done = true;
}
const say = globalThis.console ? (x) => console.log(x) : print;
all().catch((e) => { failed = e; }).then(() => { if (failed || !done) { say(String(failed) + "\n" + (failed && failed.stack)); globalThis.std ? std.exit(1) : process.exit(1); } });
