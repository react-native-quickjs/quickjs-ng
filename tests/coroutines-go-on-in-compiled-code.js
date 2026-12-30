"use strict";
/* Async functions and async generators that wait many times: values of other kinds, rejections, closures and loops between, and one that is given up. */
const say = globalThis.console ? (x) => console.log(x) : print, N = 6000;
let failed;
function same(a, b, what) { if (a !== b) throw new Error(what + ": " + a + " and not " + b); }
const val = (i) => i % 5 === 4 ? Promise.resolve(i) : i;
async function sum(n) { let s = 0; for (let i = 0; i < n; i++) s += await val(i); return s; }
async function kinds(n) { let s = ""; for (let i = 0; i < n; i++) { const v = await (i === n - 3 ? "x" : i === n - 2 ? { toString() { return "o"; } } : i === n - 1 ? undefined : 1); if (typeof v !== "number") s += v; } return s; }
async function catches(n) { let c = 0, f = 0; for (let i = 0; i < n; i++) { try { await (i % 7 ? i : Promise.reject(i)); } catch (e) { same(e, i, "reason"); c++; } finally { f++; } } return c + ":" + f; }
async function closes(n) { const fs = []; for (let i = 0; i < n; i++) { let v = await i; if (i % 500 === 0) fs.push(() => v++); } return fs.map((f) => f() + f()).join(); }
async function loops(n) { let s = 0; for (const a of [[1, 2], [3], []]) for (const x of a) for (let i = 0; i < n; i++) s += (await x) * (await i); return s; }
async function two(a, b) { const x = await a, y = await b; return this === undefined ? x + y : -1; }
async function* gen(n) { let got = 0; try { for (let i = 0; i < n; i++) got += (yield i) || 0; } finally { ends.push(got); } return "end"; }
async function* waits(n) { for (let i = 0; i < n; i++) { const v = await val(i); yield v; await null; if (i % 3 === 0) yield* [v, v]; } }
async function* throwing(n) { for (let i = 0; i < n; i++) { try { yield i; } catch (e) { yield "caught " + e; } } }
const ends = [];
async function main() {
    for (let r = 0; r < 4; r++) {
        same(await sum(N), N * (N - 1) / 2, "sum");
        same(await kinds(N), "xoundefined", "kinds");
        same(await catches(N), Math.ceil(N / 7) + ":" + N, "catches");
        same(await closes(2000), "1,1001,2001,3001", "closes");
        same(await loops(300), 6 * 44850, "loops");
        for (let i = 0; i < 1500; i++) same(await two(i, i % 400 === 399 ? "s" : 1), i % 400 === 399 ? i + "s" : i + 1, "two");
        let s = 0;
        for await (const x of gen(N)) s += x;
        same(s, N * (N - 1) / 2, "async generator");
        s = 0;
        for await (const x of waits(900)) s += x;
        same(s, 404550 + 2 * 134550, "waits and yields");
        for await (const x of gen(N)) if (x === 1000) break;
        const g = gen(5); await g.next(); await g.next(4); await g.next(5);
        same((await g.return("back")).value, "back", "return"); same(ends.pop(), 9, "sent");
        const t = throwing(3000); let c = 0;
        for (let i = 0; i < 1500; i++) { await t.next(); same((await t.throw(i)).value, "caught " + i, "throw"); c++; }
        const q = gen(50), ps = []; for (let i = 0; i < 53; i++) ps.push(q.next(1));
        same((await Promise.all(ps)).map((x) => x.value + (x.done ? "!" : "")).slice(47).join(), "47,48,49,end!,undefined!,undefined!", "many requests at once");
    }
}
main().catch((e) => { failed = e; }).then(() => { if (failed) { say(String(failed) + "\n" + failed.stack); globalThis.std ? std.exit(1) : process.exit(1); } });
