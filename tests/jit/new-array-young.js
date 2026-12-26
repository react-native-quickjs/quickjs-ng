// new Array(n) of every size, filled from its start, from its end, in part or past its end; short-lived ones and ones that are kept.
const log = typeof print === "function" ? print : console.log;
function up(n, m) { const a = new Array(n); for (let i = 0; i < m; i++) a[i] = i % 5 ? i + 0.5 : { i }; return a; }
function down(n) { const a = new Array(n); for (let i = n - 1; i >= 0; i--) a[i] = i; return a; }
function matrix(r, c) { const m = new Array(r); for (let i = 0; i < r; i++) { m[i] = new Array(c); for (let j = 0; j < c; j++) m[i][j] = i * c + j; } return m; }
function mul(a, b) {
    const n = b.length, r = new Array(a.length), t = new Array(n);
    for (let i = 0; i < a.length; i++) r[i] = new Array(b[0].length);
    for (let j = 0; j < b[0].length; j++) {
        for (let k = 0; k < n; k++) t[k] = b[k][j];
        for (let i = 0; i < a.length; i++) { let s = 0; for (let k = 0; k < n; k++) s += a[i][k] * t[k]; r[i][j] = s; }
    }
    return r;
}
let h = 0;
const mix = a => { let s = a.length + ":" + Object.keys(a).length; for (let i = 0; i < a.length; i += 1 + (a.length >> 4)) s += "," + (i in a ? typeof a[i] === "object" ? a[i].i : a[i] : "-"); for (let i = 0; i < s.length; i++) h = (h * 33 + s.charCodeAt(i)) | 0; };
const kept = [];
for (const n of [0, 1, 7, 8, 9, 12, 13, 17, 31, 33, 100, 129, 511, 1023, 1024, 1025, 3000])
    for (let k = 0; k < 60; k++) {
        const all = [up(n, n), up(n, n >> 1), up(n, n + 3), down(n), up(n, 0)];
        all[1].push("end"); all[4].length = 2; all[3].unshift(-1); all[0].reverse(); all[2].splice(1, 1);
        if (k % 20 === 3) kept.push(...all);
        for (const a of all) mix(a);
    }
log(h, kept.length);
const m = matrix(20, 30), t = matrix(30, 12);
let p; for (let k = 0; k < 200; k++) p = mul(m, t);
log(p.length, p[19][11], p.map(r => r.reduce((a, b) => a + b)).join());
for (const a of kept) mix(a);
log(h, JSON.stringify(up(10, 3)), String(new Array(12)), new Array(12).concat([1]).indexOf(1));
