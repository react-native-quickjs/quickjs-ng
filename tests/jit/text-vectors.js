// Text that is handled 8 or 16 characters at a time: every length up to 40, with the character that decides at each place.
const print = globalThis.print ?? console.log;
const wide = "\u4e2d", odd = ["\u00e9", "\u07ff", "\u0800", "\u4e2d", "\ud83d\ude00", "\ud800", "\udc00", "\u0080", "\u007f", "\uffff"];
let bad = 0, n = 0; const ok = (c, ...w) => { n++; if (!c && ++bad < 10) print("bad", ...w.map(x => JSON.stringify(x))); };
const base = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJ", eval2 = eval;
for (let len = 0; len <= 40; len++) for (let at = 0; at < len; at++) {
  const l = base.slice(0, at), r = base.slice(at + 1, len);
  for (const o of odd) {
    const s = l + o + r;
    ok(JSON.parse(JSON.stringify(s)) === s, "json", len, at, o);
    if (o !== "\ud800" && o !== "\udc00") ok(eval2(JSON.stringify(s)) === s && decodeURIComponent(encodeURIComponent(s)) === s, "source", len, at, o);
    ok(s.indexOf(o) === at && s.indexOf(o, at) === at && s.indexOf(o[0], at + 1) === -1 && s.includes(o), "find", len, at, o);
    ok((wide + s).indexOf("#") === -1 && (wide + s + "#").indexOf("#") === s.length + 1, "find narrow in wide", len, at, o);
  }
  // equal up to `at`, wide with wide and wide with narrow
  const a = l + "\u4e2d" + r, b = l + "\u4e2e" + r, c = l + "d" + r, w = (wide + l + "d" + r).slice(1);
  ok(a < b && b > a && a !== b && a === l + "\u4e2d" + r && (a < c) === false && c < a, "order", len, at);
  ok(w === c && w <= c && w >= c && !(w < c), "wide equals narrow", len, at);
  const u = (wide + l + "\u0001" + r).slice(1); ok(u < c && c > u && u !== c, "wide below narrow", len, at);
  const m = [a, b, c, u, w].sort(); ok(m[0] === u && m[1] === c && m[3] === a && m[4] === b, "sort", len, at);
}
// keys of up to 18 characters that are expected again, and one that differs in one place
for (let len = 1; len <= 18; len++) { const k = base.slice(0, len), row = q => `{"${q}":1,"z":2}`;
  for (let at = 0; at < len; at++) { const d = k.slice(0, at) + "_" + k.slice(at + 1), v = JSON.parse(`[${row(k)},${row(k)},${row(k)},${row(d)},${row(k)},${row(k + "x")},${row(k.slice(0, -1) || "y")}]`);
    ok(Object.keys(v[2])[0] === k && Object.keys(v[3])[0] === d && Object.keys(v[4])[0] === k && Object.keys(v[5])[0] === k + "x" && Object.keys(v[6])[0] === (k.slice(0, -1) || "y"), "key", len, at); } }
// arrays whose one counted value sits at each place, kept alive while others are freed
for (let len = 1; len <= 20; len++) for (let at = 0; at < len; at++) { const x = Array.from({ length: len }, (_, i) => i === at ? { i } : i); let y = [x, x.slice()]; y[0] = null; for (let i = 0; i < 20; i++) y[1].concat([i]); ok(y[1][at].i === at && x[at] === y[1][at], "array", len, at); }
print(n, bad);
