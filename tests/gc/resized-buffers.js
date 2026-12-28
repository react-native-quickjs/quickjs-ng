// A buffer that grows a little stays where it is, also while the thread that reads the heap is in a walk and may look into it. Its block is then not to be taken for
// one that is not used any more.
// It does not prove that: it passes without the check for it too, because the few larger blocks outside of a region are used up before a program runs.
// gc-run tests/gc/resized-buffers.js x 0, with QJS_GC_PIECES=300 QJS_GC_THREAD=1 QJS_GC_SMALL=1 QJS_GC_READ_ALL=1. Needs a build with QJS_GC_TRACE.
const { reader } = dom, ends = [600, 700], all = [], grow = [];
const spin = n => { let s = 0; for (let i = 0; i < n; i++) s = (s + i) | 0; return s; };
const more = () => { const a = []; for (let i = 0; i < 200; i++) a.push({ i }); if (grow.length < 400) grow.push(a); };
function wait(f) { for (let k = 0; k < 6000; k++) { if (f()) return true; more(); spin(20000); } return false; }
const far = { x: null }, list = [1, 2, 3];
far.x = { list }; list.push(far.x);
for (let n = ends[0]; n <= ends[1]; n++) for (let by = 1; by <= 16; by++) {
    const b = new ArrayBuffer(n, { maxByteLength: 5000 });
    new Uint8Array(b).fill(1 + (n + by) % 250);
    all.push({ b, n, by });
}
std.gc();
reader(5, far, 0);
reader(0, far.x.list, 1);
if (!wait(() => reader(1, null, 0) === 1)) { print("never in time"); std.exit(0); }
for (const { b, n, by } of all) b.resize(n + by);
const stood = reader(1, null, 0) === 1;
function check() {
    for (const { b, n, by } of all) {
        const u = new Uint8Array(b);
        if (u.length !== n + by) throw Error("length of " + n + " + " + by);
        for (let i = 0; i < u.length; i++) if (u[i] !== (i < n ? 1 + (n + by) % 250 : 0)) throw Error("byte " + i + " of " + n + " + " + by + " is " + u[i]);
    }
}
check();
const n = reader(4, null, 0);
reader(2, null, 0);
wait(() => reader(4, null, 0) > n);             // what was kept has been freed, and others have used it
for (let i = 0; i < 2000; i++) grow.push(new Uint8Array(600 + i % 100).fill(255));
check();
print("ok" + (stood ? "" : ", the thread did not stand still"));
