// at() of arrays and strings: from the front, from the end, outside, holes, a length above the elements, and what is no array
const a = [1, "two", 3.5, { x: 4 }, null], h = [1, , 3], t = [1, 2]; t.length = 5; const s = "text\u4e2d", ta = new Uint8Array([7, 8, 9]), al = { length: 2, 0: "p", 1: "q", at: Array.prototype.at };
const show = (v) => typeof v === "object" && v ? JSON.stringify(v) : typeof v + v, out = [];
function f0(o) { return o.at(0); } function f2(o) { return o.at(2); } function m1(o) { return o.at(-1); } function m3(o) { return o.at(-3); } function fi(o, i) { return o.at(i); } function none(o) { return o.at(); }
function one(o) { let r = ""; for (let i = -6; i < 6; i++) r += show(fi(o, i)); return r + [show(f0(o)), show(f2(o)), show(m1(o)), show(m3(o)), show(none(o)), show(fi(o, 1.7)), show(fi(o, "1")), show(fi(o, NaN)), show(fi(o, -0))].join(); }
for (const set of [[a], [a, [9, 8, 7, 6]], [s, "abc"], [a, h, t, s, ta, al]]) { let last; for (let k = 0; k < 600; k++) { const r = set.map(one).join("|"); if (r !== last) out.push(last = r); } }
const p = new Proxy([5, 6], {}); out.push(fi(p, -1)); a.length = 1; out.push(show(m1(a)), show(m3(a)), show(f2(a)));
(typeof print === "function" ? print : console.log)(out.join("\n"));
