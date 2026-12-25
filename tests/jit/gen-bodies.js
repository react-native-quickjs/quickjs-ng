// yield* on generators without a yield, whose bodies run as compiled code
'use strict';
const N = 6000, out = [];
const print = typeof console !== 'undefined' ? (...a) => console.log(...a) : globalThis.print;
function where(e) { return String(e.stack).split('\n').map(l => l.replace(/^\s*at /, '').replace(/\(.*[\/]/, '(').trim()).filter(l => l && !/^(RangeError|TypeError|Error)/.test(l)).map(l => l.replace(/^(\S+\.)?next \(.*/, 'next')); }

// kinds of bodies, one site
class M {
    constructor(k) { this.k = k; this.n = 0; }
    *inc(s) { s.a = s.a + 1 | 0; }
    *ret(s) { s.b += this.k; return s.b & 7; }
    *cond(s) { if (s.a & 1) return 'odd'; s.c++; return { v: s.a & 3 }; }
    *loop(s) { let t = 0; for (let i = 0; i < 5; i++) t += i ^ s.a; return t; }
    *args5(s, a, b, c, d) { return [a, b, c, d].join() + arguments.length; }
    *rest(s, ...r) { return r.length; }
    *def(s, x = s.a + 1) { return x; }
    *none() {}
    *big(s) { return 1n + BigInt(s.a & 1); }
}
const m = new M(3), names = Object.getOwnPropertyNames(M.prototype).slice(1);
function* drive(s, n) {
    let h = 0;
    for (let i = 0; i < n; i++) {
        const r = yield* m[names[i % names.length]](s, i & 1, 2);
        h = (h * 31 + String(typeof r === 'object' ? r.v : r).length + (typeof r === 'number' ? r : 0)) | 0;
        if (i % 997 === 0) yield h;
        yield* m.inc(s);
    }
    return yield* m.ret(s);
}
{
    const s = { a: 0, b: 0, c: 0 }, l = [];
    let g = drive(s, N * 2), r;
    while (!(r = g.next()).done) l.push(r.value);
    print(l.join(' '), r.value, JSON.stringify(s));
}
// the value goes to other places than a variable
function* uses(s, o) {
    o.x = yield* m.ret(s);
    const l = [yield* m.ret(s), yield* m.loop(s)];
    return l[0] + l[1] + o.x + ((yield* m.cond(s)) === 'odd' ? 1 : (yield* m.cond(s)).v);
}
{
    const s = { a: 0, b: 0, c: 0 }, o = {};
    let t = 0;
    for (let i = 0; i < N; i++) { s.a = i; t = t + uses(s, o).next().value | 0; }
    print(t, JSON.stringify(s), JSON.stringify(o));
}
// exceptions, the trace, finally
function* thrower(i) { if (i % 1000 === 999) throw new Error('at ' + i); return i; }
function* deep(i) { return yield* thrower(i); }
function* guarded(i, log) {
    try {
        return yield* thrower(i);
    } catch (e) {
        log.push(e.message, where(e).slice(0, 4).join('|'));
        return -1;
    } finally {
        log.n++;
    }
}
{
    const log = []; log.n = 0;
    let t = 0;
    for (let i = 0; i < N; i++) t += guarded(i, log).next().value;
    print(t, log.n, log.join('\n'));
    let k = 0;
    for (let i = 0; i < N; i++) try { t += deep(i).next().value; } catch (e) { if (k++ === 4) print(where(e).slice(0, 4).join('|')); }
    print(t, k);
}
// a loop around it, with the handler outside of the loop
function* looped(n, st) {
    let i = 0;
    for (;;) {
        try {
            for (; i < n; i++) { st.last = yield* thrower(i); st.sum += st.last; }
            return st.sum;
        } catch (e) { st.err++; i++; }
    }
}
print(looped(N * 3, globalThis.st = { sum: 0, err: 0 }).next().value, st.err);
// what the body sees of its call
const sloppy = Function('return { *a() { return typeof this; }, *b(x, y) { return arguments.length * 10 + (x === undefined ? 1 : 0); }, *c() { return this === globalThis; }, *d(x) { arguments[0] = 5; return x; } }')();
function* seen(i) {
    const a = sloppy.a, c = sloppy.c, f = [1, 'x', null, {}][i & 3];
    let r = '';
    if (i & 1) Number.prototype.a = String.prototype.a = a;
    r += f == null ? yield* a() : typeof f === 'object' ? yield* sloppy.a() : i & 1 ? yield* f.a() : '';
    return r + (yield* sloppy.b(i)) + (yield* sloppy.b()) + (yield* c()) + (yield* sloppy.d(i));
}
{
    const c = {};
    for (let i = 0; i < N; i++) { const r = seen(i).next().value; const k = r.replace(/\d+$/, ''); c[k] = (c[k] | 0) + 1; }
    print(JSON.stringify(c));
}
// recursion, and too much of it
function* fib(n) { return n < 2 ? n : (yield* fib(n - 1)) + (yield* fib(n - 2)); }
function leaf(n) { return n < 2 ? n : leafs(n).next().value; }
function* half(n) { return leaf(n >> 1) + 1; }
function* leafs(n) { return yield* half(n); }
print(fib(18).next().value, leaf(1 << 20));
let depth = 0;
function again() { depth++; return ends().next().value; }
function* endless() { return again() + 1; }
function* ends() { return yield* endless(); }
for (let i = 0; i < 3; i++) { depth = 0; try { again(); print('no'); } catch (e) { print(e instanceof RangeError, depth > 100); } }
// exits in the middle of the body, and what is captured there
function* mixed(o, l) { const a = o.p, f = () => a + l.length; l.push(a); const b = o.q * 2; if (l.length > 9) l.length = 0; return b + f(); }
function* mix(o, l) { return yield* mixed(o, l); }
{
    let t = '', n = 0;
    const l = [], os = [{ p: 1, q: 2 }, { q: 1.5, p: 7 }, { p: 'a', q: '4' }, { get p() { return 3; }, q: 1 }, { r: 0, p: 1e10, q: -0 }];
    for (let i = 0; i < N; i++) { const r = mix(os[i < N / 2 ? 0 : i % os.length], l).next().value; if (typeof r === 'number') n += r; else if (i % 499 < 5) t += r + ' '; }
    print(n, t, l.length);
}
// the same generator called for its object
{
    const g = m.ret({ b: 1 });
    print(JSON.stringify(g.next()), JSON.stringify(g.next()), Object.prototype.toString.call(g));
    let t = 0;
    for (let i = 0; i < N; i++) { const s = { a: i, b: i, c: 0 }; for (const x of m.loop(s)) t++; t += m.loop(s).next().value + (m.loop(s).return(4).value); }
    print(t);
}
// the protocol is changed while the code is in use
function* once(s) { return yield* m.ret(s); }
{
    const s = { a: 0, b: 0, c: 0 }, P = Object.getPrototypeOf(Object.getPrototypeOf(m.ret.prototype)), next = P.next, r = [];
    let t = 0, calls = 0;
    for (let i = 0; i < N; i++) t += once(s).next().value;
    P.next = function (...a) { calls++; const v = next.apply(this, a); return { value: v.value + 100, done: v.done }; };
    for (let i = 0; i < 50; i++) r.push(once(s).next().value);
    P.next = next;
    for (let i = 0; i < N; i++) t += once(s).next().value;
    M.prototype.ret.prototype.next = function () { return { value: 'own', done: true }; };
    r.push(once(s).next().value);
    delete M.prototype.ret.prototype.next;
    M.prototype.ret.prototype = null;
    r.push(once(s).next().value);
    print(t, calls, r.join());
}
// a body that leaves its function: nothing of it is left behind
function* early(l) { for (const x of l) { try { if (x > 2) return x; } finally { l.f = (l.f | 0) + 1; } } return 0; }
function* earlies(l) { return (yield* early(l)) + (yield* early([1, 2])); }
{ const l = [1, 2, 3, 4]; let t = 0; for (let i = 0; i < N; i++) t += earlies(l).next().value; print(t, l.f); }
