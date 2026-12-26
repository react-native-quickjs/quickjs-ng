/* A getter that only reads, asked for in a loop of a function that is called often: the code for its start is made though every poll falls in the loop. */
class V { #q = 3; constructor(v) { this.v = v; } get p() { return this.v; } get q() { return this.#q; } }
const o = Array.from({ length: 128 }, (_, i) => new V(i));
let s = 0;
function t(o, n) { let r = 0; for (let i = 0; i < n; i++) r += o[i & 127].p + o[i & 63].q; return r; }
for (let i = 0; i < 1500; i++) s += t(o, 1000);
o[5].v = 1.5; o[9].v = 'x';
s += t(o, 130);
Object.defineProperty(V.prototype, 'p', { get() { return 1; } });
for (let i = 0; i < 300; i++) s = (s + '').length + t(o, 1000);
(globalThis.print || console.log)(s);
