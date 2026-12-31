// Objects without a prototype made by literals, in functions that run often
function check(got, want, what) { if (got !== want) throw Error(what + ': ' + String(got) + ', not ' + String(want)); }
function empty() { return { __proto__: null }; }
function filled(a, b) { return { __proto__: null, a, b, sum: a + b }; }
function mixed(k, v) { const o = { __proto__: null }; o[k] = v; o.late = 1; delete o[k]; return o; }
function sums(n) { let s = 0; for (let i = 0; i < n; i++) { const o = { __proto__: null, i, two: i * 2 }; s += o.i + o.two; if ('toString' in o) s = NaN; } return s; }
function* gen(n) { for (let i = 0; i < n; i++) yield { __proto__: null, i }; }
class Q { constructor() { this.events = { __proto__: null }; } add(k, f) { this.events[k] = f; return this; } reset() { const e = this.events; this.events = { __proto__: null }; return e; } }
const kept = [];
for (let i = 0; i < 20000; i++) {
    const e = empty(), f = filled(i, 1), m = mixed('k' + i % 5, i);
    if (Object.getPrototypeOf(e) !== null || Object.getPrototypeOf(f) !== null || 'constructor' in f || Object.keys(e).length !== 0) throw Error('prototype at ' + i);
    if (f.sum !== i + 1 || Object.keys(f).join() !== 'a,b,sum' || Object.keys(m).join() !== 'late') throw Error('fields at ' + i);
    if (i % 100 === 0) kept.push(f, e);
}
kept.forEach((o, k) => check(k & 1 ? Object.keys(o).length : o.a, k & 1 ? 0 : k * 50, 'kept'));
check(sums(50000), 3749925000, 'fields read back');
let n = 0; for (const o of gen(5000)) { n += o.i; if (Object.getPrototypeOf(o) !== null) throw Error('in a generator'); }
check(n, 12497500, 'generator');
const q = new Q(), fn = () => 1;
for (let i = 0; i < 5000; i++) { q.add('x', fn); const e = q.reset(); if (e.x !== fn || q.events.x !== undefined) throw Error('events at ' + i); }
check({ __proto__: null } instanceof Object, false, 'instanceof');
check(typeof `${Object.prototype.toString.call(empty())}`, 'string', 'toString');
(typeof print === "function" ? print : console.log)('ok');
