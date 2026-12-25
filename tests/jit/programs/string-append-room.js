function assert(a, b) { if (!Object.is(a, b)) throw new Error("got " + String(a).slice(0, 80) + ", expected " + String(b).slice(0, 80)); }
function build(n, piece) { let s = ""; for (let i = 0; i < n; i++) s += piece(i); return s; }
let passes = 0;
// every length around the block sizes, against a join
for (let n = 0; n < 700; n++) {
    const p = (i) => String.fromCharCode(97 + i % 26);
    const a = []; for (let i = 0; i < n; i++) a.push(p(i));
    assert(build(n, p), a.join(""));
}
// a Map hash taken between appends does not outlive the append
{
    const m = new Map(); let s = "";
    for (let i = 0; i < 300; i++) { s += "k" + i % 10; m.set(s, i); assert(m.get(s), i); }
    assert(m.size, 300); let t = "";
    for (let i = 0; i < 300; i++) { t += "k"; t += i % 10; assert(m.get(t), i); }
}
// the earlier value stays as it was
{
    let s = "ab"; s += "c"; const keep = []; for (let i = 0; i < 100; i++) { keep.push(s); s += "x"; }
    for (let i = 0; i < 100; i++) assert(keep[i], "abc" + "x".repeat(i));
    let u = "q"; u += "r"; let v = u; u += "s"; assert(v, "qr"); assert(u, "qrs");
}
// a wide piece after narrow ones, a narrow one after wide ones
{
    let s = ""; for (let i = 0; i < 200; i++) { s += i % 50 === 49 ? "\u1234" : "a"; }
    let e = ""; for (let k = 0; k < 4; k++) e = e + "a".repeat(49) + "\u1234";
    assert(s, e); assert(s.length, 200);
}
// itself, empty pieces, numbers and objects
{
    let s = "ab"; s += "c"; for (let i = 0; i < 6; i++) s += s; assert(s, "abc".repeat(64));
    let e = "x"; for (let i = 0; i < 50; i++) { e += ""; e += i; e += null; e += { toString() { return "o"; } }; }
    let j = "x"; for (let i = 0; i < 50; i++) j = [j, i, "nullo"].join(""); assert(e, j);
}
// used as a property name and appended to again
{
    const o = {}; let s = "p"; for (let i = 0; i < 100; i++) { s += "a"; o[s] = i; } let i = 0;
    for (const k in o) { assert(k, "p" + "a".repeat(i + 1)); assert(o[k], i++); }
}
globalThis.result = "append room passed";
