// A string that a loop makes longer is one string for as long as only the loop knows it. Every other value keeps the characters it had.
const print = globalThis.print ?? console.log;
const N = 300, ch = i => String.fromCharCode(97 + i % 26);
function plain(n) { let s = ""; for (let i = 0; i < n; i++) s += ch(i); return s; }
function kept(n) { let s = "", k = ""; for (let i = 0; i < n; i++) { s += ch(i); if (i === 200) k = s; } return k + "|" + s; }
function older(n) { let s = "", o = ""; for (let i = 0; i < n; i++) { o = s; s += ch(i); } return o.length + "|" + s.length + "|" + o.slice(-3); }
function stored(n) { let s = "", a = []; for (let i = 0; i < n; i++) { s += ch(i); if (i % 90 === 80) a.push(s); } return a.map(x => x.length + x.slice(-2)).join() + s.length; }
function twice(n) { let s = ""; for (let i = 0; i < n; i++) { s += ch(i); s += "-"; if (i % 3 === 0) s += "\u20ac"; } return s; }
function wide(n) { let s = "\u20ac"; for (let i = 0; i < n; i++) s += i % 7 === 6 ? "\u4e2d" : ch(i); return s; }
function ways(n) { let s = ""; for (let i = 0; i < n; i++) { if (i % 4 === 1) s += "<" + ch(i) + ">"; else if (i % 4 === 2) s += i; else s += ch(i); } return s; }
function from(start, n) { let s = start; for (let i = 0; i < n; i++) s += ch(i); return s; }
function chain(n) { const a = from("", n), b = from(a, 5), c = from(a, 7); return a.length + "," + b.slice(-6) + "," + c.slice(-8) + "," + a.slice(-3); }
function two(n) { let s = ""; for (let i = 0; i < n; i++) s += ch(i); let t = s; for (let i = 0; i < 9; i++) t += "x"; for (let i = 0; i < 4; i++) s += "y"; return s + "|" + t; }
function nested(n) { let s = "", out = []; for (let j = 0; j < 4; j++) { for (let i = 0; i < n / 3; i++) s += ch(i + j); const keep = s; s += "|"; out.push(keep); } return out.map(x => x.length + x.slice(-2)).join() + s.slice(-4); }
function key(n) { let s = "", m = {}; for (let i = 0; i < n; i++) { s += ch(i); if (i > 100 && i < 104) m[s] = i; } return Object.keys(m).map(k => k.length + k.slice(-1)).join() + m[s.slice(0, 102)]; }
function self(n) { let s = "ab"; for (let i = 0; i < 9; i++) s += s; return s.length + s.slice(-3); }
function leave(n) { let s = "", p = ""; for (let i = 0; i < n; i++) { if (i === n - 2) return p + "/" + s; p = s.length > 150 && p === "" ? s : p; s += ch(i); } return s; }
function empty(n) { let s = plain(100), z = s; for (let i = 0; i < n; i++) s += i > 50 ? "q" : ""; return z.length + "," + s.length; }
function other(n, x) { let s = ""; for (let i = 0; i < n; i++) s += i === 250 ? x : ch(i); return s; }
function caught(n) { let s = ""; try { for (let i = 0; i < n; i++) { s += ch(i); if (i === 222) null.x; } } catch (e) { s += "!"; } return s; }
function sum(n) { let h = 0, s = ""; for (let i = 0; i < n; i++) { s += ch(i); h = (h * 31 + s.length + s.charCodeAt(s.length - 1)) | 0; } return h; }
const o = { toString() { return "OBJ"; } };
for (let r = 0; r < 60; r++) {
  const v = [plain(N), kept(N), older(N), stored(N), twice(N), wide(N), ways(N), chain(N), two(N), nested(N), key(N), self(N), leave(N), empty(N),
             other(N, r > 40 ? (r % 3 ? o : 1.5) : "z"), caught(N), sum(N), from(plain(90), 30), from(12, 80)];
  let h = 0; const t = v.join("\n"); for (let i = 0; i < t.length; i++) h = (h * 33 + t.charCodeAt(i)) | 0;
  if (r === 0) print(t);
  print(r, h, t.length);
}
