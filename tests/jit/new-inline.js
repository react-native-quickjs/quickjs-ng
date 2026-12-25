/* Array literals of up to nine elements, objects of up to forty fields and bound functions, made in place: their contents, what keeps them alive, and what they do once they are changed. */
function check(c, m) { if (!c) throw Error(m); }
var kept = [], modvar = null;

function arrays(i) {
    var o = { i: i };
    var a1 = [o], a2 = [i, o], a3 = [i, 1.5, "s" + i], a8 = [i, o, a1, null, undefined, true, 0.5, "x"], a9 = [1, 2, 3, 4, 5, 6, 7, 8, i];
    if (i % 97 === 0) kept.push(a1, a2, a3, a8, a9);
    a2.push(i + 1);
    a3[5] = i;
    a8.length = 3;
    return a1[0].i + a2[2] + a2.length + a3.length + (a3[4] === undefined ? 1 : 0) + a8.length + a8[2][0].i + a9[8] + a9.length;
}
function Big(i, o) {
    this.a = i; this.b = o; this.c = null; this.d = undefined; this.e = i + 0.5; this.f = "f"; this.g = o; this.h = 1; this.j = 2; this.k = 3;
    this.l = 4; this.m = 5; this.n = 6; this.o = i;
}
function big(i) {
    var o = { i: i };
    var p = new Big(i, o);
    var q = { a: i, b: o, c: 1, d: 2, e: 3, f: 4, g: 5, h: 6, i: 7, j: 8, k: 9, l: 10, m: 11, n: 12, o: 13, p: 14, q: 15, r: 16, s: 17, t: 18, u: p };
    var r = { a: i, b: o, c: 1, d: 2, e: 3, f: 4, g: 5, h: 6, i: 7, j: 8, k: 9, l: 10, m: 11, n: 12, o: 13, p: 14, q: 15, r: 16, s: 17, t: 18, u: p, v: 1, w: 2, x: q, y: 4 };
    var s = { a: i, b: o, c: 1, d: 2, e: 3, f: 4, g: 5, h: 6, i: 7, j: 8, k: 9, l: 10, m: 11, n: 12, o: 13, p: 14, q: 15, r: 16, s: 17, t: 18, u: p, v: 1, w: 2, x: q, y: 4,
        z: 5, a1: 6, a2: 7, a3: 8, a4: 9, a5: 10, a6: 11, a7: 12, a8: 13, a9: r };
    if (i % 89 === 0) kept.push(p, q, r, s);
    p.more = i;
    q.more = p;
    modvar = q;
    return p.more + p.g.i + q.u.o + r.x.more.a + s.a9.x.b.i + (p.d === undefined ? 1 : 0) + Object.keys(q).length + Object.keys(s).length;
}
function target(a, b, c) { return this.k + a + b + (c === undefined ? 100 : c); }
function other() { return 1; }
function binds(i) {
    var t = { k: i };
    var f = target.bind(t, i), g = target.bind(t, i, 2, 3, 4), h = f.bind(null, 7);
    if (i % 101 === 0) kept.push(f, g, h);
    return f(1) + g() + h(2) + f.length + g.length + h.length + (h.name === "bound bound target" ? 1 : 0) + (f.name === "bound target" ? 1 : 0) + other.bind(null).length;
}
var i, s1 = 0, s2 = 0, s3 = 0, N = 6000;
for (i = 0; i < N; i++) { s1 += arrays(i); s2 += big(i); s3 += binds(i); }
var T = N * (N - 1) / 2;
/* arrays: i + (i + 1) + 3 + 6 + 1 + 3 + i + i + 9 */
check(s1 === 4 * T + 23 * N, "arrays " + s1);
/* big: 5 i + 1 + 22 + 35 */
check(s2 === 5 * T + 58 * N, "big " + s2);
/* binds: (2i + 101) + (2i + 5) + (2i + 9) + 2 + 0 + 1 + 1 + 1 + 0 */
check(s3 === 6 * T + 120 * N, "binds " + s3);
var n = 0;
for (i = 0; i < N; i += 97) {
    check(kept.some(function (x) { return Array.isArray(x) && x.length === 1 && x[0].i === i; }) === true, "kept " + i);
    n++;
}
check(modvar.a === N - 1 && modvar.more.o === N - 1 && modvar.b.i === N - 1, "last");
delete target.name;
check(target.bind(null).name === "bound ", "no name");
Object.defineProperty(target, "length", { value: 9 });
check(target.bind(null, 1).length === 8, "length");
print("ok");
