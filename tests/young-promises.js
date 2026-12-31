// Promises that are settled and forgotten, kept for long, waited for late, and that hold and are held by all kinds of values, over many collections.
function same(a, b, what) { if (a !== b) throw Error(what + ": " + String(a) + " instead of " + String(b)); }
const junk = () => { let a = []; for (let i = 0; i < 300; i++) a.push({ i, s: "x" + i, f: () => i }); return a.length; };
const kept = [], late = [];
let ran = 0;
async function value(i) { return { i, text: "value " + i, list: [i, i + 1] }; }
async function fails(i) { throw new RangeError("no " + i); }

async function main() {
    // kept in an old object, an array, a map, a closure and a property of another promise
    const map = new Map(), old = {};
    for (let i = 0; i < 3000; i++) {
        const p = Promise.resolve({ i, s: "text " + i }), q = value(i);
        kept.push(p); map.set(i, q); old["k" + (i % 50)] = q;
        const r = Promise.resolve(p); same(r, p, "resolve of a promise");
        p.note = { of: q, i }; if (i % 7 === 0) Object.setPrototypeOf(p, Object.create(Promise.prototype));
        late.push(() => p);
        if (i % 100 === 0) junk();
    }
    junk();
    for (let i = 0; i < 3000; i++) {
        const v = await kept[i], w = await map.get(i);
        if (v.i !== i || v.s !== "text " + i || w.text !== "value " + i || w.list[1] !== i + 1) throw Error("lost " + i);
        if (kept[i].note.i !== i || (await kept[i].note.of).i !== i || late[i]() !== kept[i]) throw Error("lost the property " + i);
    }
    // settled long after something waits, and waited for long after it is settled
    const wait = [];
    for (let i = 0; i < 2000; i++) { let r; const p = new Promise((a) => { r = a; }); wait.push([p, r, p.then((x) => x.v + 1)]); }
    junk();
    for (let i = 0; i < 2000; i++) wait[i][1]({ v: i });
    junk();
    for (let i = 0; i < 2000; i++) { same((await wait[i][0]).v, i, "late"); same(await wait[i][2], i + 1, "then of late"); }
    // pending and forgotten, with a reaction that is never run
    for (let i = 0; i < 3000; i++) { new Promise(() => {}).then(() => { ran++; }); new Promise((r) => r({ i })); }
    junk(); same(ran, 0, "never run");
    // rejected ones
    for (let i = 0; i < 1000; i++) {
        const p = fails(i); if (i % 10 === 0) junk;
        try { await p; same(0, 1, "no error"); } catch (e) { same(e.message, "no " + i, "error"); same(e instanceof RangeError, true, "its class"); }
        same(await Promise.reject([i]).catch((e) => e[0]), i, "catch");
    }
    // chains and groups
    let c = Promise.resolve(0); for (let i = 0; i < 5000; i++) c = c.then((x) => x + 1); same(await c, 5000, "a chain");
    for (let i = 0; i < 300; i++) {
        const l = await Promise.all([1, value(i), new Promise((r) => r("s" + i)), Promise.resolve([i])]);
        same(l[1].i + l[2] + l[3][0], i + "s" + i + i, "all");
        same((await Promise.allSettled([fails(i), value(i)])).map((x) => x.status).join(), "rejected,fulfilled", "allSettled");
        same(await Promise.race([value(i).then((x) => x.i), new Promise(() => {})]), i, "race"); same(await Promise.any([fails(1), Promise.resolve(i)]), i, "any");
    }
    // a promise that holds itself, two that hold each other, one as a key held weakly
    const weak = new WeakMap(), refs = [];
    for (let i = 0; i < 2000; i++) {
        const o = {}; o.p = Promise.resolve(o); const a = Promise.resolve([]), b = Promise.resolve([a]); (await a).push(b);
        weak.set(o.p, i); if (i % 20 === 0) { refs.push(new WeakRef(a), o.p); same(weak.get(o.p), i, "a weak key"); }
    }
    junk();
    for (let i = 1; i < refs.length; i += 2) same(weak.get(refs[i]), 10 * (i - 1), "a weak key later");
    // subclasses, thenables, generators
    class Mine extends Promise {}
    for (let i = 0; i < 500; i++) {
        const m = Mine.resolve(i); same(m.then((x) => x) instanceof Mine, true, "a subclass"); same(await m, i, "its value");
        same(await { then(r) { r(i); } }, i, "a thenable"); same(await Promise.resolve({ then(r) { r(Promise.resolve(i)); } }), i, "a thenable's promise");
    }
    async function* g(n) { for (let i = 0; i < n; i++) yield value(i); }
    let s = 0; for await (const v of g(3000)) s += v.i; same(s, 4498500, "an async generator");
    return "done";
}
const say = typeof print === "function" ? print : console.log;
let end; main().then((x) => { end = x; say(x); }, (e) => { say(String(e) + e.stack); throw e; });
