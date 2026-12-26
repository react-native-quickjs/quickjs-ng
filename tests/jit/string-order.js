// Strings are compared as their characters say, whatever their length and wherever the first difference is.
const log = typeof print === "function" ? print : console.log;
function order(a, b) {
    return (a < b ? 1 : 0) + (a <= b ? 2 : 0) + (a > b ? 4 : 0) + (a >= b ? 8 : 0) + (a === b ? 16 : 0) + (a == b ? 32 : 0);
}
function slowly(a, b) {
    let i = 0;
    while (i < a.length && i < b.length && a.charCodeAt(i) === b.charCodeAt(i))
        i++;
    const x = i < a.length ? a.charCodeAt(i) : -1, y = i < b.length ? b.charCodeAt(i) : -1;
    return x < y ? 3 : x > y ? 12 : 58;
}
const chars = ["\0", "a", "b", "\x7f", "\x80", "\xff", "\u0100", "\uffff"];
let bad = 0, n = 0;
for (let len = 0; len <= 20; len++) {
    const base = Array.from({ length: len }, (_, i) => String.fromCharCode(97 + i % 26));
    const same = [base.join(""), [...base].join("")];
    if (order(same[0], same[1]) !== 58)
        bad++;
    for (let at = 0; at < len; at++)
        for (const c of chars)
            for (const d of chars) {
                const a = [...base], b = [...base];
                a[at] = c;
                b[at] = d;
                if (at + 2 < len)
                    b[at + 1] = "z";            // a later difference says nothing
                const s = a.join(""), t = b.join(""), u = t.slice(0, at + 1);
                n += 3;
                bad += (order(s, t) !== slowly(s, t)) + (order(t, s) !== slowly(t, s)) + (order(s, u) !== slowly(s, u));
            }
}
log(n, "comparisons,", bad, "wrong");
