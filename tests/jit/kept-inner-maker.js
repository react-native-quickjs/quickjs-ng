/* A loop is compiled with a function built in that was not called yet when the loop's saved code is taken; that function makes another. */
let s = 0;
function lit(i) { let v = i; return { get p() { return v; }, k: i & 3 }; }
function use(o) { return o.p; }
for (let i = 0; i < 60000; i++) s = (s + use(lit(i))) % 1000003;
function self(i) { return Object.defineProperty({ i }, 'z', { configurable: true, get() { return this.i; } }); }
for (let i = 0; i < 30000; i++) { const o = self(i); s = (s + o.z + o.z) % 1000003; }
(globalThis.print || console.log)(s);
