// While the thread that reads the heap is in a walk, memory that it may look into is kept when the program gives it back. The walk is given up when that becomes
// much. Characters and numbers in blocks of their own are not kept at all.
// gc-run tests/gc/kept-memory.js arrays|strings|buffers 0, with QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_SMALL=1 QJS_GC_READ_ALL=1. Needs a build with QJS_GC_TRACE.
const { reader } = dom, what = scriptArgs[1], MB = 1 << 20;
const spin = n => { let s = 0; for (let i = 0; i < n; i++) s = (s + i) | 0; return s; };
const make = {
    arrays: () => { const o = {}, a = []; for (let i = 0; i < 131072; i++) a.push(o); return a; },
    strings: k => String.fromCharCode(97 + k % 26).repeat(5 * MB + k),
    buffers: k => new Uint8Array(5 * MB + k),
}[what];
const COUNT = what === "arrays" ? 96 : 24, grow = [];
const more = () => { const a = []; for (let i = 0; i < 200; i++) a.push({ i }); if (grow.length < 400) grow.push(a); };
function wait(f) { for (let k = 0; k < 6000; k++) { if (f()) return true; more(); spin(20000); } return false; }
// The thread stops only at an object that may be garbage: one in a cycle, that lives by a holder the walk has found alive.
const far = { x: null }, list = [1, 2, 3], all = [];
far.x = { list }; list.push(far.x);
for (let k = 0; k < COUNT; k++) all.push(make(k));
std.gc();
reader(5, far, 0);
reader(0, far.x.list, 1);
if (!wait(() => reader(1, null, 0) === 1)) { print("never in time"); std.exit(0); }
// One after the other is replaced, while the thread still stands there: it is to be sent away before much is kept. New memory is never kept.
for (let k = 0; k < COUNT; k++) { all[k] = null; all[k] = make(k + 1); for (let i = 0; i < 8; i++) more(); spin(20000); }
const kept = reader(10, null, 0), most = (what === "arrays" ? 64 : 8) * MB;
reader(2, null, 0);
wait(() => reader(6, null, 0) <= 0);
if (far.x.list.length !== 4 || far.x.list[3] !== far.x) throw Error("wrong");
if (kept > most) throw Error("kept " + (kept / MB).toFixed(1) + " MB");
print("ok, kept " + (kept / MB).toFixed(1) + " MB");
