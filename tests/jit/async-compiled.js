// Async functions, async generators and generators run in compiled code between their waits; what they keep, throw and finish with is the same.
const log = [];
const out = (...a) => log.push(a.join(' '));
const later = v => new Promise(r => r(v));
async function add(a, b) { return (await a) + (await b); }
async function sum(n) { let s = 0; for (let i = 0; i < n; i++) s += await i; return s; }
async function many(o, n) {
    let a = 1, b = 'x', c = { k: 2 }, d = [3], e = 1.5;
    for (let i = 0; i < n; i++) { a += await o.v; b = i & 1 ? 'y' : b + 'z'; c = { k: c.k + (await later(1)) }; d[0]++; e += 0.5; }
    return [a, b, c.k, d[0], e].join();
}
async function none(x) { return x * 2; }
async function throws(x) { if (x > 3) throw new Error('big ' + x); await null; if (x > 2) throw x; return x; }
async function caught(n) {
    let bad = 0, good = 0, fin = 0;
    for (let i = 0; i < n; i++) { try { good += await throws(i % 5); } catch (e) { bad += typeof e === 'number' ? 1 : 10; } finally { fin++; } }
    return [good, bad, fin].join();
}
async function closure(n) { const fs = []; for (let i = 0; i < n; i++) { await 0; fs.push(() => i); } return fs.reduce((a, f) => a + f(), 0); }
async function args() { await 0; let t = 0; for (let i = 0; i < arguments.length; i++) t += await arguments[i]; return t; }
async function defaults(a, b = a + 1, ...c) { await 0; return a + b + c.length; }
class A { constructor() { this.n = 1; } async up(k) { this.n += await k; return this; } get then2() { return 1; } }
class B extends A { async up(k) { await super.up(k); this.n++; return this; } }
const arrow = async function (o) { const f = async () => (await o.v) + this.q; return f(); };
async function thenable(n) { let s = 0; for (let i = 0; i < n; i++) s += await { then(r) { r(i); } }; return s; }
async function* ag(n) { let s = 0; for (let i = 0; i < n; i++) { s += (yield i + (await 1)) || 0; } return s; }
async function useAg(n) { let t = 0; for await (const v of ag(n)) t += v; const g = ag(3); await g.next(); await g.next(5); const l = await g.next(6); const e = await g.next(7); return [t, l.value, e.value, e.done].join(); }
async function* star(n) { yield* ag(n); yield* [1, 2]; }
async function useStar(n) { let t = 0; for await (const v of star(n)) { t += v; if (t > 1e6) break; } return t; }
function* tg(n) { let c = 0; for (let i = 0; i < n; i++) { try { c += (yield i) | 0; } catch (e) { c += 100; } finally { c++; } } return c; }
function useTg(n) { const g = tg(n); let r = g.next(), t = 0; while (!r.done) { t += r.value; r = r.value % 7 === 3 ? g.throw(1) : g.next(r.value); } return t + ' ' + r.value; }
async function order(name) { for (let i = 0; i < 3; i++) { out(name, i); await null; } }
async function early(o) { for (let i = 0; ; i++) { if (await o.f(i)) return i; } }
async function shapes(os) { let t = 0; for (const o of os) { const { x, y } = await o; t += x + (y ?? 1); } return t; }
async function mix(n) { let s = 0; for (let i = 0; i < n; i++) s += await (i % 3 === 0 ? i + 0.5 : i % 3 === 1 ? String(i) : i); return String(s).length; }

async function main() {
    for (let r = 0; r < 6; r++) {
        out(await sum(400), await many({ v: 2 }, 120), await caught(200), await closure(60));
        let t = 0; for (let i = 0; i < 700; i++) t += await add(i, later(1)) + await none(i);
        out(t, await args(1, later(2), 3), await defaults(1), await defaults(1, 2, 3, 4));
        let a = new A, b = new B; for (let i = 0; i < 300; i++) { await a.up(1); await b.up(i); } out(a.n, b.n);
        t = 0; for (let i = 0; i < 300; i++) t += await arrow.call({ q: 1 }, { v: i }); out(t, await thenable(60));
        out(await useAg(200), await useStar(100), useTg(300), await early({ f: i => i > 200 }));
        out(await shapes(Array.from({ length: 200 }, (_, i) => i % 50 === 49 ? { y: 1, x: 2 } : { x: i, y: 2 })), await mix(100));
        try { await shapes([{ x: 1, y: 1 }, null]); } catch (e) { out(e.constructor.name); }
        try { await throws(9); } catch (e) { out(e.message, e.stack.includes('throws')); }
        await Promise.all([order('a' + r), order('b' + r)]);
    }
    const p = Promise.resolve(1); p.constructor = { [Symbol.species]: null }; let k = 0;
    for (let i = 0; i < 50; i++) k += await p; out(k);
}
let bad = 0;
main().then(() => { for (const l of log) console.log(l); }, e => console.log('failed', e, e.stack));
