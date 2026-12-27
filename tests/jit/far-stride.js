// an index that starts near 2 ** 31 and goes up by more than one: how far it gets is more than an int, and no reason to leave the test of it out
function get(a, i, on) { return on ? a[i] : 1; }
function put(a, i, on) { if (on) a[i] = 7; }
function reads(a, n, on) {
    let s = 0;
    for (let i = -100000, j = 2147483600; i < n; i++, j += 2) s += get(a, j, on) === undefined ? 100 : 1;
    return s;
}
function writes(a, n, on) {
    for (let i = -100000, j = 2147483600; i < n; i++, j += 2) put(a, j, on);
    return a.length;
}
function less(a, n, on) {
    let s = 0;
    for (let i = 0, j = 2147483600; i < n; i++, j += 2) s += get(a, j - -90, on) === undefined ? 100 : 1;
    return s;
}
const out = [];
for (const make of [() => Array.from({ length: 400 }, (_, i) => i), () => new Int32Array(400), () => new Float64Array(400)]) {
    const a = make();
    for (let k = 0; k < 3000; k++) {
        get(a, k & 255, true);
        put(a, k & 255, true);
        reads(a, -99990, false);
        writes(a, -99990, false);
        less(a, 12, false);
    }
    out.push(reads(a, -99900, true), writes(a, -99900, true), less(a, 12, true));
}
(typeof print === "function" ? print : console.log)(out.join());
