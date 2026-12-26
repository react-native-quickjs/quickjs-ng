// What an async function waits with is used again for the next `await`: in every order of waiting, failing, ending and being given up.
const log = [];
const later = v => new Promise(r => Promise.resolve().then(() => r(v)));
const fails = v => new Promise((r, j) => Promise.resolve().then(() => j(v)));
class Sub extends Promise {}
async function mixed(id) {
    let s = "";
    s += await 1;
    s += await later(2);
    try { await fails("x"); } catch (e) { s += e; }
    try { await Promise.reject("y"); } catch (e) { s += e; }
    s += await { then(f) { f("t"); } };
    try { await { get then() { throw "g"; } }; } catch (e) { s += e; }
    s += await Sub.resolve("s");
    for (let i = 0; i < 4; i++) s += await (i & 1 ? later(i) : i);
    try { return s; } finally { await null; log.push(id + s); }
}
async function odd() {
    const p = Promise.resolve(1);
    Object.defineProperty(p, "constructor", { get() { throw "ctor"; } });
    try { await p; } catch (e) { log.push(e); }
    await 0;
    throw "end";
}
async function order(n, k) { for (let i = 0; i < k; i++) { log.push(n + i); await undefined; } }
async function nested(n) { return n === 0 ? 0 : 1 + await nested(n - 1); }
async function same(p) { const a = await p, b = await p; return [a, b, await p].join(); }
// functions that wait for what never comes, in cycles with their own promises
function lost() {
    for (let i = 0; i < 300; i++) {
        const o = {};
        o.p = new Promise(r => { o.r = r; });
        o.q = (async () => { await 0; await o.p; o.never = 1; })();
        o.z = (async () => { const x = o; await x.q; })();
    }
}
(async () => {
    const all = await Promise.all([mixed("a"), mixed("b"), odd().catch(e => e), nested(50), same(later("p")), same(Promise.resolve("q"))]);
    print(all.join(" "));
    await Promise.all([order("m", 3), order("n", 2)]);
    lost();
    await 0; await 0; await 0;
    if (typeof gc === "function") gc();
    lost();
    for (let i = 0; i < 500; i++) await mixed("");
    print(log.slice(0, 12).join(" "), log.length);
    globalThis.keep = new Promise(r => { globalThis.go = r; });
    (async () => { await globalThis.keep; })();         // still waiting when the program ends
    Promise.resolve().then(() => 1);
})();
