/* A coroutine that is parked with few of its registers in use, while the collector runs before, during and after the step: what the others held is gone. */
const out = [];
function junk(n) { const a = []; for (let i = 0; i < n; i++) a.push({ i, s: 'x' + i, f: () => i }); return a.length; }
function* wide(n) {
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const a = { v: i }, b = [i, i + 1], c = 'k' + i, d = { a, b }, e = () => d, f = c + c, g = [a, b, c, d];
        sum += a.v + b[1] + c.length + e().b[0] + f.length + g.length;
        const got = yield sum;
        if (i % 97 === 0) sum += junk(200);
        if (got) sum += got.x;
    }
    return { sum };
}
let t = 0;
const all = [];
for (let r = 0; r < 12; r++) { const it = wide(3000); all.push(it); for (let i = 0; i < 40; i++) t += it.next({ x: 1 }).value; }
for (let i = 0; i < 2000; i++) for (let r = 0; r < 12; r++) { const s = all[r].next({ x: i }); t = (t + (s.done ? 0 : s.value)) % 1000003; if (i % 300 === 0) t += junk(100); }
out.push(t);
all.length = 0;
async function many(n) {
    let s = 0;
    for (let i = 0; i < n; i++) { const o = { i, p: [i] }, q = 'q' + i; s += o.p[0] + q.length; await (i % 3 ? o : Promise.resolve(q)); s += o.i; if (i % 211 === 0) s += junk(300); }
    return s;
}
Promise.all(Array.from({ length: 40 }, (_, k) => many(600 + k))).then(a => { out.push(a.reduce((x, y) => x + y, 0)); (globalThis.print || console.log)(out.join(' ')); });
