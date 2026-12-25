// Frozen and sealed objects share shapes; destructuring and conversions see the same objects as ever.
'use strict';
const S = Symbol('s');
function mk(i) { return { a: i, b: 2, c: 3 }; }
function rd(o) { return o.a + o.b + o.c; }
function wr(o, v) { try { o.a = v; return 'set'; } catch (e) { return e.constructor.name; } }
function del(o) { try { delete o.b; return 'del'; } catch (e) { return e.constructor.name; } }
function add(o) { try { o.z = 1; return 'add'; } catch (e) { return e.constructor.name; } }
function run(n) {
    let t = 0; const seen = {};
    for (let i = 0; i < n; i++) {
        const o = mk(i), f = Object.freeze(mk(i)), s = Object.seal(mk(i));
        t += rd(o) + rd(f) + rd(s);
        const k = [wr(o, 1), wr(f, 1), wr(s, 7), rd(f) === i + 5, rd(s), del(f), del(s), add(f), add(s), add(o), del(o),
            Object.isFrozen(o), Object.isFrozen(f), Object.isFrozen(s), Object.isSealed(o), Object.isSealed(f), Object.isSealed(s), Object.isExtensible(f)].join();
        seen[k] = (seen[k] | 0) + 1;
    }
    return [t, JSON.stringify(seen)].join(' ');
}
console.log(run(3000));
class P { #p = 1; v = 2; inc() { this.#p++; return this.#p; } }
const p = Object.freeze(new P()); console.log(p.inc(), p.inc(), wr2(p));
function wr2(o) { try { o.v = 3; return 'set'; } catch (e) { return e.constructor.name; } }
const g = Object.freeze({ get x() { return 5; }, set x(v) { this.y = v; }, [S]: 1, 7: 2, '': 3 });
console.log(g.x, JSON.stringify(Object.getOwnPropertyDescriptors(g)), Object.getOwnPropertyDescriptor(g, S).writable);
const parts = [Object.freeze({}), Object.freeze([1, 2]), Object.freeze(function f() {}), Object.freeze(new Map), Object.freeze(new Proxy({ q: 1 }, {})), Object.seal([3])];
console.log(parts.map(x => [Object.isFrozen(x), Object.isSealed(x)].join('/')).join());
const proto = Object.freeze({ m() { return 1; } }); const child = Object.create(proto);
try { child.m = 2; console.log('no error'); } catch (e) { console.log(e.constructor.name); } console.log(child.m());
const d = {}; for (let i = 0; i < 40; i++) d['k' + i] = i; delete d.k3; Object.freeze(d); console.log(Object.keys(d).length, wr(d, 1), Object.isFrozen(d));
const e1 = Object.defineProperty(Object.defineProperty({}, 'a', { value: 1, enumerable: true }), 'b', { value: 2, enumerable: true }); const e2 = Object.freeze({ a: 1, b: 2 });
console.log(Object.isFrozen(e1), Object.isFrozen(Object.preventExtensions(e1)), rd({ ...e2, c: 1 }));
function ds(o) { const { a, b } = o; return a + b; }
let t = 0; for (let i = 0; i < 3000; i++) t += ds(i & 1 ? { a: i, b: 1 } : { b: 1, a: i }); console.log(t);
for (const v of ['str', 5, true, null, undefined, 1.5]) { try { console.log(ds(v)); } catch (e) { console.log(e.constructor.name, e.message.length > 0); } }
for (let i = 0; i < 3000; i++) t += ds({ a: i, b: 1 }); console.log(t);
