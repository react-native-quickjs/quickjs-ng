// Reads of arrays of many numbers inside and outside: what there is not is undefined, or comes from a prototype.
const N = 300, ints = [], dbls = [];
for (let i = 0; i < N; i++) { ints.push(i * 3 - 7); dbls.push(i / 4 - 2); }
const vals = ints.map(x => "" + x);
function get(a, i) { return a[i]; }
function count(a) { let n = 0; while (a[n] !== undefined) n++; return n; }
function total(a, to) { let s = 0; for (let i = 0; i < to; i++) s += a[i] ?? 1000; return s; }
function either(a, i) { const v = a[i]; return v === undefined ? "none" : typeof v; }
const wantInts = ints.reduce((s, x) => s + x, 0), wantDbls = dbls.reduce((s, x) => s + x, 0);
for (let turn = 0; turn < 3000; turn++) {
    const i = turn % (N + 40);
    if (get(ints, i) !== (i < N ? i * 3 - 7 : undefined)) throw Error("int " + i);
    if (get(dbls, i) !== (i < N ? i / 4 - 2 : undefined)) throw Error("double " + i);
    if (turn % 20 === 0) {
        if (count(ints) !== N || count(dbls) !== N) throw Error("count");
        if (total(ints, N + 5) !== wantInts + 5000 || total(dbls, N + 2) !== wantDbls + 2000) throw Error("total");
    }
    if (either(turn & 1 ? ints : turn & 2 ? dbls : vals, i) !== (i >= N ? "none" : turn & 3 && (turn & 1 || turn & 2) ? "number" : "string")) throw Error("either " + i);
}
if (get(ints, -1) !== undefined || get(ints, 1.5) !== undefined || get(dbls, 2 ** 31) !== undefined || get(ints, "length") !== N) throw Error("odd keys");
ints[-1] = 5;
for (let i = 0; i < 200; i++) if (get(ints, -1) !== 5 || get(ints, N) !== undefined) throw Error("a name");
Array.prototype[N + 1] = "proto";
for (let i = 0; i < 200; i++) if (get(ints, N + 1) !== "proto" || get(dbls, N + 1) !== "proto" || get(dbls, N) !== undefined || get(ints, 3) !== 2) throw Error("prototype");
delete Array.prototype[N + 1];
ints.length = 50;
for (let i = 0; i < 200; i++) if (get(ints, 60) !== undefined || get(ints, 49) !== 140) throw Error("shorter");
