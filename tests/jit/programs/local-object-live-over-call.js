let sink = null, seen = 0;
function churn(n) { for (let i = 0; i < n; i++) sink = { a: [i], b: "g" + i, c: { d: i } }; }
function tag(n, v) { churn(n); seen = v.length; return n + v.length; }
function text(n) { let s = ""; for (let i = 0; i < n; i++) s += "ab"; return s; }
function late(i, n) { const o = { s: text(5 + i % 3) }; const held = o.s; o.s += "TAIL" + i; tag(n, held); return tag(1, o.s) + o.s; }
function late2(i, n) { const o = { s: text(5 + i % 3) }; const held = o.s; o.s += "TAIL"; tag(n, held); tag(1, o.s); return o.s; }
function late3(i, n) { const o = { s: [i] }; const held = o.s; o.s = [i, held.length + 1, i]; tag(n, held); tag(1, o.s); return o.s.join(); }
let h = 0;
function mix(s) { for (let i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) | 0; }
for (let i = 0; i < 300; i++) { const n = i % 30 === 29 ? 60000 : 2; mix(late(i, n)); mix(late2(i, n)); mix(late3(i, n)); if (i % 30 === 29) print(i, h, late(i, n), late2(i, n), late3(i, n)); }
