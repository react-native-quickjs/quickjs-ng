// characters of strings also outside of them: before the start, at the end, in halves of pairs, short and wide text, with the index constant and not
const S = ["", "a", "text", "\u4e2d\u6587!", "x\ud83d\ude00y\ud83d", "\xe9\xff"], out = [];
function c(s, i) { return s.charAt(i); } function d(s, i) { return s.charCodeAt(i); } function p(s, i) { return s.codePointAt(i); } function a(s, i) { return s.at(i); }
function k0(s) { return [s.charAt(3), s.charCodeAt(3), s.codePointAt(3), s.at(3), s.charAt(-1), s.charCodeAt(-1), s.codePointAt(-1), s.at(-1), s.at(-2), s.at(0)]; }
function sum(s) { let t = 0, n = 0; for (let i = -2; i < s.length + 2; i++) { const x = s.charCodeAt(i); if (x === x) t += x; else n++; } return t + "," + n; }
function words(s) { let r = ""; for (let i = 0, ch; (ch = s.charAt(i)) !== ""; i++) r = ch + r; return r; }
function until(s) { let n = 0; for (let i = 0; ; i++) { const x = s.codePointAt(i); if (x === undefined) return n; n += x; } }
function note(s) { if (s !== out[out.length - 1]) out.push(s); }
const show = (v) => typeof v === "string" ? escape(v) + "'" : String(v);
for (const set of [["text"], S, ["a"], S]) for (let n = 0; n < 400; n++) {
    note(set.map((s) => { let r = ""; for (let i = -7; i < 8; i++) r += [c(s, i), d(s, i), p(s, i), a(s, i)].map(show) + ";"; return r + k0(s).map(show) + sum(s) + escape(words(s)) + until(s); }).join("|"));
}
for (const i of [1.5, "1", undefined, null, NaN, -0, 2147483647, -2147483648, 4294967296, Infinity]) for (let n = 0; n < 60; n++) note([c("text", i), d("text", i), p("text", i), a("text", i)].map(show).join());
(typeof print === "function" ? print : console.log)(out.join("\n"));
