// indexOf, includes, split and replace of texts of every length around the width of a vector, 8-bit and 16-bit, against a plain loop.
function slow(h, n, from) { outer: for (var i = from; i + n.length <= h.length; i++) { for (var j = 0; j < n.length; j++) if (h.charCodeAt(i + j) !== n.charCodeAt(j)) continue outer; return i; } return -1; }
var seed = 7; function rnd(n) { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return (seed >> 8) % n; }
function text(len, letters) { var s = ""; for (var i = 0; i < len; i++) s += letters[rnd(letters.length)]; return s; }
var sets = ["ab", "abc", "a", "ab\u0394", "\u0394\u0395", "xyz\xe9"], n = 0;
for (var r = 0; r < 6000; r++) {
  var h = text(rnd(70), sets[rnd(6)]), m = 1 + rnd(r & 1 ? 4 : 24), at = rnd(h.length + 1), nd = r % 3 ? h.substr(at, m) : text(m, sets[rnd(6)]), from = rnd(4) ? 0 : rnd(h.length + 1);
  var want = nd === "" ? from : slow(h, nd, from), got = h.indexOf(nd, from);
  if (got !== want) throw Error("indexOf(" + JSON.stringify([h, nd, from]) + "): " + got + " instead of " + want);
  if (h.includes(nd, from) !== (want >= 0)) throw Error("includes " + JSON.stringify([h, nd, from]));
  if (nd !== "" && h.split(nd).join(nd) !== h) throw Error("split " + JSON.stringify([h, nd]));
  if (nd !== "" && h.replace(nd, "") !== ((want = slow(h, nd, 0)) < 0 ? h : h.slice(0, want) + h.slice(want + nd.length))) throw Error("replace " + JSON.stringify([h, nd]));
  n += got;
}
// pieces of joined strings of every length
for (var i = 0; i < 40; i++) { var p = "0123456789abcdefghijklmnopqrstuvwxyzABCD".slice(0, i); for (var k = 0; k < 60; k++) { var j = `<${p}|${k}|${p}>`; if (j.length !== 4 + 2 * i + String(k).length || j !== "<" + p + "|" + k + "|" + p + ">" || j.charAt(i + 1) !== "|") throw Error("joined " + j); } }
print("str-search: ok " + n);
