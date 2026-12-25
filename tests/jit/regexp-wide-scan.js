// The scan for a match's first character in a 16-bit string finds what a test at each position finds.
let seed = 3, bad = 0, n = 0;
const rnd = k => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % k;
const units = [0x20, 0x41, 0x7a, 0xa0, 0xb5, 0xff, 0x100, 0x101, 0x17f, 0x3bc, 0x416, 0x1680, 0x2000, 0x2005, 0x2028, 0x2615, 0x2728, 0x3000, 0x4e00, 0x9fff, 0xd83d, 0xdca9, 0xdfff, 0xfeff, 0xffff];
const lit = c => "\\u" + c.toString(16).padStart(4, "0");
for (let i = 0; i < 500; i++) {
    let cls = "";
    for (let k = 1 + rnd(9); k > 0; k--) { const a = units[rnd(units.length)], b = units[rnd(units.length)]; cls += rnd(3) ? lit(a) : lit(Math.min(a, b)) + "-" + lit(Math.min(a, b) + rnd(4)); }
    const shapes = ["[" + cls + "]", "(?:[" + cls + "]|\\s)", "[" + cls + "]+x?", "(?:q|(" + lit(units[rnd(units.length)]) + "|[" + cls + "]))", "[" + cls + "]{2}"];
    const src = shapes[rnd(shapes.length)], flags = rnd(4) ? "" : "i";
    const re = new RegExp(src, flags), at = new RegExp(src, flags + "y"), all = new RegExp(src, flags + "g");
    const pool = rnd(2) ? [0x4e01, 0x62, 0x2616] : [0x4e01];
    let s = "";
    for (let k = rnd(120); k > 0; k--) s += String.fromCharCode(pool[rnd(pool.length)]);
    s += String.fromCharCode(units[rnd(units.length)], units[rnd(units.length)], 0x4e02);
    let want = -1;
    for (let k = 0; k < s.length && want < 0; k++) { at.lastIndex = k; if (at.test(s)) want = k; }
    const m = re.exec(s); n++;
    if ((m ? m.index : -1) !== want && bad++ < 5) print("differs", re, want, m && m.index, s.length);
    let c1 = 0, c2 = 0; for (const x of s.repeat(3).matchAll(all)) c1++;
    { const t = s.repeat(3); for (let k = 0; k < t.length;) { at.lastIndex = k; if (at.test(t)) { c2++; k = Math.max(at.lastIndex, k + 1); } else k++; } }
    if (c1 !== c2 && bad++ < 5) print("count differs", re, c1, c2);
}
if (bad) throw new Error(bad + " differ");
print("ok", n);
