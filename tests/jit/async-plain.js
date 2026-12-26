// Async functions without an `await`: they run like ordinary functions and hand out a settled promise.
const log = [];
const out = (...a) => log.push(a.map(String).join(" "));

async function none() { }
async function value(a, b = a + 1, ...rest) { return a + b + rest.length; }
async function throws(x) { if (x > 2) throw new RangeError("over " + x); return x; }
async function obj(o) { return o; }
async function self() { return this === undefined ? "u" : typeof this; }
async function args() { arguments[0] = 9; return arguments.length + ":" + arguments[0]; }
async function captured(n) { let k = n; const f = () => ++k; f(); return [f, () => k]; }
async function caught(n) { try { if (n & 1) throw n; return "even"; } catch (e) { return "odd" + e; } finally { n = 0; } }
async function loop(n) { let s = 0; for (const x of [1, 2, 3, n]) { if (x > 50) return "big"; s += x; } return s; }
async function params({ a, b: [c] } = {}, d = c) { return a + c + d; }
async function deep(n) { return n === 0 ? 0 : deep(n - 1); }
const arrow = async x => x * 2;
class K {
    #p = 3;
    async m(x) { return this.#p + x; }
    static async s() { return new this().m(4); }
    async sup() { return super.toString === Object.prototype.toString; }
}
async function awaits(n) { let s = 0; for (let i = 0; i < n; i++) s += await value(i); return s; }
async function fact(n) { return n < 2 ? 1 : n * await fact(n - 1); }

const order = [];
async function runs(tag) { order.push("body " + tag); return tag; }

async function main() {
    for (let i = 0; i < 400; i++) {
        const r = [];
        r.push(await none(), await value(i), await value(i, 1, 2, 3), await arrow(i), await self(), await self.call(5), await self.call(null));
        r.push(await args(1, 2), await caught(i), await loop(i), await params({ a: 1, b: [i] }), await new K().m(i), await K.s(), await new K().sup());
        const [f, g] = await captured(i);
        f();
        r.push(g(), await awaits(3), await fact(6));
        try { r.push(await throws(i & 3)); } catch (e) { r.push(e.name + e.message); }
        try { r.push(await params(null)); } catch (e) { r.push(e.name); }
        try { r.push(await params()); } catch (e) { r.push(e.name); }
        const o = { i };
        if ((await obj(o)) !== o) r.push("lost");
        if (i % 50 === 0 || i > 396) out(i, ...r);
    }
    out(await deep(200));

    // the body runs in the call, what waits for the promise later
    const p = runs("a");
    order.push("called");
    p.then(() => order.push("then a"));
    runs("b").then(() => order.push("then b"));
    order.push("end");
    await null; await null;
    out(order.join(", "));

    // a promise or a thenable that is returned is followed
    const q = Promise.resolve(7);
    const w = obj(q);
    out(w === q, w instanceof Promise, await w);
    out(await obj({ then(ok) { ok("thenable"); } }));
    try { await obj({ get then() { throw new TypeError("then"); } }); } catch (e) { out(e.name, e.message); }
    try { await obj(Promise.reject(new Error("rej"))); } catch (e) { out(e.message); }
    try { await obj({ then() { throw 5; } }); } catch (e) { out("threw", e); }

    // its frame is in the backtrace
    async function named() { throw new Error("x"); }
    for (let i = 0; i < 200; i++) await named().catch(e => { if (i > 197) out(/named/.test(e.stack)); });

    // too deep
    let depth = 0;
    async function down() { depth++; return down(); }
    try { await down(); out("no"); } catch (e) { out(e instanceof RangeError || e instanceof InternalError, depth > 100); }

    // Promise.prototype.constructor and then as the program made them
    const then = Promise.prototype.then;
    let n = 0;
    Promise.prototype.then = function (a, b) { n++; return then.call(this, a, b); };
    await value(1); value(2).then(() => 0); await obj(q);
    Promise.prototype.then = then;
    out("then calls", n);

    // values stay alive while nothing else holds them
    const keep = [];
    for (let i = 0; i < 3000; i++) keep.push(obj({ i, t: "s" + i }));
    if (typeof gc === "function") gc();
    let sum = 0;
    for (const x of keep) { const v = await x; sum += v.i + v.t.length; }
    out(sum);
}
main().then(() => print(log.join("\n")), e => print("failed", e, e.stack));
