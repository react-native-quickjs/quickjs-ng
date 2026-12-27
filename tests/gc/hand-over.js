// Objects go from one table to another one that names them twice, while a collection in pieces is open. If that happens after the look at the object, and the table
// that it leaves is found to be live only later, the object has got two references and lost one: its count never fell to zero, so nothing told the collection,
// which has seen it without a count. Run it with QJS_GC_PIECES=300 QJS_GC_LOCAL=0, also with QJS_GC_PIECES_CHECK=1, and without.
const N = 60000;
function table(things) {
    const rows = [];
    for (let i = 0; i < N; i += 100) rows.push(Array.from({ length: 100 }, (_, k) => ({ a: things && things[i + k], b: null })));
    return { rows };
}
// Only a local variable has what these return, so that it is no part of a collection. What it names is, and only the look at it tells that it is live. The two
// tables are found one after the other for that reason, and in the other order the next time.
const first = () => ({ root: table(Array.from({ length: N }, (_, i) => ({ id: i, twice: 2 * i }))) });
const second = () => ({ root: table(null) });
let seed = 1, junk = null;
const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return (seed >>> 8) % n; };
const place = (w, i) => w.root.rows[i / 100 | 0][i % 100];
function move(v, w) {
    const i = rnd(N), p = place(v, i), q = place(w, i), from = p.a ? p : q, to = p.a ? q : p;
    if (from.b) from.b = null;                                                  // held once again
    else { const x = from.a; to.a = x; to.b = x; from.a = null; }
}
function litter(n) {
    const q = { r: null, junk: n & 15 ? junk : null, pad: [n, n] };             // garbage in cycles, so that collections begin
    q.r = q; junk = q;
}
function check(v, w) {
    for (let i = 0; i < N; i++) {
        const p = place(v, i), q = place(w, i), x = p.a ?? q.a;
        if (x.id !== i || x.twice !== 2 * i || p.a && q.a || p.b && p.b !== x || q.b && q.b !== x) throw Error("a live object was freed");
    }
}
function run() {
    const v = first(), w = second();
    for (let n = 1; n <= 3e6; n++) {
        litter(n);
        if (n % 10 === 0) move(v, w);
        if (n % 5e5 === 0) check(v, w);
    }
}
run();
print("ok");
