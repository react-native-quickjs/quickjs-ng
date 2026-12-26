/* Functions that capture 9 to 32 variables: made in the nursery up to 30 of them, called, kept, given properties and dropped. */
function check(a, b) { if (a !== b) throw Error("got " + a + ", expected " + b); }

function make9(a, b, c, d, e, f, g, h, i) {
    return function (x) { a += x; return a + b + c + d + e + f + g + h + i; };
}
function make10(a, b, c, d, e, f, g, h, i, j) {
    return (x) => { j += x; return a + b + c + d + e + f + g + h + i + j; };
}
function make11(a, b, c, d, e, f, g, h, i, j) {
    /* the function itself is one of them */
    function l(x) { return x === 0 ? l.tag : a + b + c + d + e + f + g + h + i + j + x; }
    l.tag = a;
    return l;
}
function make12(a, b, c, d, e, f, g, h, i, j, k, l) {
    return function (x) { l = { v: x }; return a + b + c + d + e + f + g + h + i + j + k + l.v; };
}
function make14(a, b, c, d, e, f, g, h, i, j, k, l, m, n) {
    return function (x) { return a + b + c + d + e + f + g + h + i + j + k + l + m + n + x; };
}

/* 21, 30 and 32 of them, written by the function too */
const wide = [21, 30, 32].map((n) => {
    const names = Array.from({ length: n }, (_, i) => "v" + i);
    return new Function(...names, "return function (x) { v0 += x; return " + names.join("+") + "; }");
});
const args = Array.from({ length: 32 }, (_, i) => i);
let wides = 0;
const held = [];
for (let i = 0; i < 20000; i++) {
    for (let k = 0; k < 3; k++) {
        args[0] = i;
        const f = wide[k].apply(null, args);
        wides += f(1);
        if (i % 97 === 0)
            held.push([i, k, f, { i }]);
    }
}
check(wides, 20000 * (210 + 435 + 496 + 3) + 3 * (20000 * 19999 / 2));
for (const [i, k, f, o] of held)
    check(f(1), o.i + 2 + [210, 435, 496][k]);

const kept = [];
let sum = 0;
for (let i = 0; i < 60000; i++) {
    const p9 = make9(i, 1, 2, 3, 4, 5, 6, 7, 8), p10 = make10(i, 1, 2, 3, 4, 5, 6, 7, 8, 9);
    const p11 = make11(i, 1, 2, 3, 4, 5, 6, 7, 8, 9), p12 = make12(i, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11);
    const p14 = make14(i, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13);
    sum += p9(1) + p10(1) + p11(1) + p12(1) + p14(1);
    if (i % 97 === 0)
        kept.push([i, p9, p10, p11, p12, p14, "s" + i]);
    if (i % 1000 === 0)
        p9.prototype.x = i;
}
check(sum, 60000 * (37 + 46 + 46 + 56 + 92) + 5 * (60000 * 59999 / 2));
for (const [i, p9, p10, p11, p12, p14, s] of kept) {
    check(p9(1), i + 38);
    check(p10(1), i + 47);
    check(p11(0), i);
    check(p11(1), i + 46);
    check(p12(1), i + 56);
    check(p14(1), i + 92);
    check(p9.length + p9.name + p11.name + s, "1l" + "s" + i);
    check(new p12(1) instanceof p12, true);
    if (i % 1000 === 0)
        check(p9.prototype.x, i);
}
