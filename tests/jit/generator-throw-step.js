/* A step that the interpreter makes, after throw() or because it is its turn to look for interrupts, and that ends at the `yield` where compiled
   code paused before: the next step in compiled code takes over all the frame holds. */
function* plain(n) { for (let i = 0; i < n; i++) yield i; }
function* nest(n) { for (const x of plain(n)) for (const y of [x, 1]) yield y; }
for (const n of [50, 50, 500, 20000]) { let s = 0; for (const v of nest(n)) s += v; if (s !== n * (n - 1) / 2 + n) throw Error(n + ": " + s); }
function* g(n) { let sum = 0; for (let i = 0; i < n; i++) { try { sum += [i, { v: yield i }][1].v; } catch (e) { sum += e; } } return sum; }
function drive(n, every) {
    const it = g(n); let r = it.next(), k = 0;
    while (!r.done) r = ++k % every === 0 ? it.throw(1000) : it.next(k);
    return r.value;
}
function want(n, every) { let s = 0; for (let k = 1; k <= n; k++) s += k % every === 0 ? 1000 : k; return s; }
for (const every of [1, 2, 3, 7, 50]) for (let i = 0; i < 12; i++) { const got = drive(300, every); if (got !== want(300, every)) throw Error(every + ": " + got); }
/* what a register holds over the pause is let go afterwards */
if (typeof gc === "function" && typeof WeakRef === "function") {
    const refs = [];
    function* h() { for (;;) { try { const t = [{}, yield]; refs.push(new WeakRef(t[0])); } catch { } } }
    (function () { const it = h(); it.next(); for (let i = 0; i < 400; i++) i % 3 ? it.next() : it.throw(1); it.return(); })();
    Promise.resolve().then(() => { gc(); gc(); const left = refs.filter(r => r.deref() !== undefined).length; if (left > 4) print(left + " of " + refs.length + " objects are still there"); });
}
