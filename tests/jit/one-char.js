// Strings of one character: from a code, from a place in a string, below and above 256, and out of range.
const print = globalThis.print ?? console.log;
const t = "az\u00e9\u00ff\u0100\u20ac0 " + String.fromCharCode(0, 255, 256);
const from = c => String.fromCharCode(c), at = (s, i) => s[i], chr = (s, i) => s.charAt(i), cut = (s, i) => s.slice(1)[i];
function count(s) { const m = {}; let last = ""; for (let i = 0; i < s.length; i++) { const c = s[i]; m[c] = (m[c] | 0) + 1; if (c === "z") last += c; else if (c > last) last = c; } return JSON.stringify(m) + last; }
let h = 0;
for (let r = 0; r < 3000; r++) {
  for (let i = 0; i < t.length; i++) for (const s of [at(t, i), chr(t, i), cut(t, i) ?? "none", from(r * 37 + i)]) h = (h * 31 + s.charCodeAt(0) + s.length) | 0;
  if (r % 750 === 0) print(r, h, count(t + r), from(65.9), from(-1).charCodeAt(0), from(65536 + 66), from(1e10).charCodeAt(0), from("67"), String(at(t, 99)), chr(t, -1) === "", from(NaN).charCodeAt(0));
}
