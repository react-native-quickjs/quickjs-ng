// Saved code from a run in which no buffer was immutable writes nothing into one that is.
import * as std from "qjs:std";
const saving = std.getenv("QJS_JIT_KEEP") !== undefined;
function sum(a, n) { let s = 0; for (let i = 0; i < n; i++) s += a[i]; return s; }
function fill(a, v, n) { for (let i = 0; i < n; i++) a[i] = v; return n; }
function put(d, v, n) { for (let i = 0; i < n; i++) d.setUint8(i, v); return n; }
function warm(f, a, b) { let s = 0; for (let i = 0; i < 20000; i++) s += f(a, b, 16); return s; }
const a = new Uint8Array(16);
let b = new Uint8Array(16).fill(7);
for (let i = 0; i < 20000; i++) sum(a, 16);
if (!saving && b.buffer.transferToImmutable) b = new Uint8Array(b.buffer.transferToImmutable());
warm(fill, a, 1);
warm(put, new DataView(new ArrayBuffer(16)), 1);
if (b.buffer.immutable) for (const [f, x] of [[fill, b], [put, new DataView(b.buffer)]]) try { warm(f, x, 9); } catch (e) { }
print(b[0] === 7 && a[0] === 1 ? "ok" : "written: " + b[0]);
