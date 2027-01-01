// every place of every short text in random texts of 2 letters, against a plain search; both widths, starts from everywhere
function plain(s, t, from) { for (let i = from; i + t.length <= s.length; i++) { let k = 0; while (k < t.length && s.charCodeAt(i + k) === t.charCodeAt(k)) k++; if (k === t.length) return i } return -1 }
let seed = 7; const r = m => (seed = (seed * 1103515245 + 12345) & 0x7fffffff, (seed >> 8) % m);
for (let round = 0; round < 6000; round++) for (const w of ["", "\u20ac"]) {
  let s = "", t = ""; const a = round % 3 ? "ab" + w : "aaaaaaab" + w, L = r(70), M = 1 + r(round & 1 ? 4 : 40);
  for (let i = 0; i < L; i++) s += a[r(a.length)]; if (round & 4 && L > M) { const q = r(L - M); t = s.slice(q, q + M) } else for (let i = 0; i < M; i++) t += a[r(a.length)];
  const f = r(L + 2), want = plain(s, t, Math.min(f, L));
  if (s.indexOf(t, f) !== want || s.includes(t, f) !== (want >= 0)) throw Error(JSON.stringify([s, t, f, want, s.indexOf(t, f)]));
}

