// Garbage in a circle holds the last closure of a variable whose function still runs. The collector frees it while the function is open, and a new closure takes the
// variable again.
// qjs tests/gc/open-cells.js, with QJS_GC_PIECES=1000 QJS_GC_SMALL=1, with and without QJS_GC_THREAD=1
let sum = 0;
function deep(d) {
    let x = d, o = { d };
    o.f = () => x; o.self = o;
    o = null;
    if (d) deep(d - 1); else churn();
    sum += x;
    const again = () => x;
    x++;
    if (again() !== d + 1) throw Error("variable " + d);
}
function churn() {
    let keep = [];
    for (let i = 0; i < 150000; i++) {
        const a = { i }, b = { a }; a.b = b;
        keep.push({ i });
        if (keep.length > 20000) keep = [];
    }
}
for (let r = 0; r < 4; r++) deep(300);
if (sum !== 4 * 300 * 301 / 2) throw Error("sum " + sum);
console.log("ok");
