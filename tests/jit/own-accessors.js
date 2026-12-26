/* Accessors that objects have themselves: each its own closure of one code (reactive properties), the same one everywhere, and all the ways out. */
const out = [];
function reactive(o, k, v) { Object.defineProperty(o, k, { enumerable: true, configurable: true, get() { reads++; return v; }, set(n) { writes += n === v ? 0 : 1; v = n; } }); }
let reads = 0, writes = 0;
function mk(i) { const o = { id: i }; reactive(o, 'a', i); reactive(o, 'b', i * 2); return o; }
const list = Array.from({ length: 200 }, (_, i) => mk(i));
function sum(l) { let s = 0; for (let i = 0; i < l.length; i++) { const o = l[i]; s += o.a + o.b; o.a = o.b + 1; } return s; }
let s = 0;
for (let i = 0; i < 300; i++) s = (s + sum(list)) % 1000003;
out.push(s, reads, writes);
/* one of them gets other code, one loses its getter, one throws, one is a plain value now */
Object.defineProperty(list[7], 'a', { get: () => 1000, set() {}, configurable: true });
s = 0; for (let i = 0; i < 50; i++) s = (s + sum(list)) % 1000003; out.push(s);
Object.defineProperty(list[9], 'a', { get: undefined, set() {}, configurable: true });
out.push(String(sum(list)));
Object.defineProperty(list[9], 'a', { value: 5, writable: true });
out.push(sum(list));
Object.defineProperty(list[11], 'b', { get() { throw new Error('b' + this.id); }, set() {} });
try { sum(list); } catch (e) { out.push(e.message); }
/* a literal with accessors, made again and again */
function lit(i) { let v = i; return { get p() { return v; }, set p(x) { v = x + this.k; }, k: i & 3 }; }
function use(o) { o.p = o.p + 1; return o.p; }
s = 0; for (let i = 0; i < 60000; i++) s = (s + use(lit(i))) % 1000003; out.push(s);
/* one descriptor for all of them, a getter without a setter in strict and sloppy code, and a native getter */
const d = { get() { return this.id; }, enumerable: true, configurable: true };
const same = Array.from({ length: 100 }, (_, i) => Object.defineProperty({ id: i }, 'q', d));
function q(l) { let s = 0; for (const o of l) s += o.q; return s; }
for (let i = 0; i < 300; i++) s = (s + q(same)) % 1000003; out.push(s);
let threw = 0;
function strict(o) { 'use strict'; try { o.q = 1; } catch (e) { threw++; } }
const sloppy = new Function('o', 'o.q = 1');
for (let i = 0; i < 20000; i++) { strict(same[i % 100]); sloppy(same[i % 100]); } out.push(threw);
const size = Object.getOwnPropertyDescriptor(Map.prototype, 'size').get;
const maps = Array.from({ length: 50 }, (_, i) => Object.defineProperty(new Map([[i, i]]), 'n', { get: size, configurable: true }));
function n(l) { let s = 0; for (const o of l) s += o.n; return s; }
for (let i = 0; i < 400; i++) s = (s + n(maps)) % 1000003; out.push(s);
/* the getter changes the object it is read from */
function self(i) { return Object.defineProperty({ i }, 'z', { configurable: true, get() { Object.defineProperty(this, 'z', { value: this.i * 2 }); return this.i; } }); }
s = 0; for (let i = 0; i < 30000; i++) { const o = self(i); s = (s + o.z + o.z) % 1000003; } out.push(s);
(globalThis.print || console.log)(out.join(' '));
