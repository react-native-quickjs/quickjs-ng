// Functions that capture variables of a function that still runs, and that live no longer than one call of an array method. A collection in such a call lets the
// function object stay in the nursery, and the next one finds it dead, with the only counted reference to a variable that is still in use.
// qjs --std -m tests/gc/open-variable-in-call.js, also with QJS_GC_PIECES=300 QJS_Y_KEEP=2
const list = Array.from({ length: 50 }, (_, i) => i);
let junk = [];
function runs(rounds) {
    let sum = 0, text = "", seen = { n: 0 };
    for (let r = 0; r < rounds; r++) {
        list.forEach(x => { sum = (sum + x) | 0; junk[x] = { x, a: [x, r] }; });
        sum = (sum + list.map(x => x + r).filter(x => x % 3 === 0).reduce((p, c) => p + c, 0)) | 0;
        if (!list.every(x => { seen.n++; return x < 50; })) throw Error("every");
        if (r % 100 === 0) [r].forEach(x => { text += x + ","; });
    }
    if (seen.n !== rounds * 50) throw Error("seen " + seen.n);
    return sum + " " + text.length;
}
function plain(rounds) {                    // the same without functions
    let sum = 0, text = "";
    for (let r = 0; r < rounds; r++) {
        for (let x = 0; x < 50; x++) { sum = (sum + x) | 0; if ((x + r) % 3 === 0) sum = (sum + x + r) | 0; }
        if (r % 100 === 0) text += r + ",";
    }
    return sum + " " + text.length;
}
for (const n of [20000, 5000, 5000, 5000]) {
    const a = runs(n), b = plain(n);
    if (a !== b) throw Error(a + " is not " + b);
}
print("ok");
