// A set of strings matches as its strings written as alternatives do, the longest first; and large character sets as a lookup in their list does.
let seed = 7;
const rnd = n => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % n;
const pick = a => a[rnd(a.length)];
const alphabet = ["a", "b", "c", "A", "B", "é", "\u0416", "\u0436", "\u{1f600}", "\u{1f1e9}", "\u{1f1ea}", "\u200d"];
const word = n => { let s = ""; while (n-- > 0) s += pick(alphabet); return s; };
const show = m => m === null ? "null" : m.index + ":" + JSON.stringify([...m]);
let bad = 0, n = 0;

for (let i = 0; i < 400; i++) {
    const strings = new Set();
    for (let k = 1 + rnd(12); k > 0; k--) strings.add(word(rnd(5)));
    const list = [...strings].sort((x, y) => [...y].length - [...x].length);
    const set = "[\\q{" + list.join("|") + "}]", alt = "(?:" + list.join("|") + ")";
    for (const shape of [x => x, x => "^" + x + "$", x => x + "+b", x => "(" + x + ")(" + x + "?)a", x => "(?<=" + x + ")c", x => "(?<=^" + x + ")", x => "(?<!" + x + ")b"])
        for (const flags of ["v", "vi", "vg"]) {
            const r1 = new RegExp(shape(set), flags), r2 = new RegExp(shape(alt), flags);
            for (let k = 0; k < 4; k++) {
                const s = word(rnd(4)) + pick(list) + pick(["b", "a", "c", ""]) + word(rnd(6));
                r1.lastIndex = r2.lastIndex = 0;
                const a = show(r1.exec(s)), b = show(r2.exec(s));
                n++;
                if (a !== b && bad++ < 5) print("differs", r1, JSON.stringify(s), a, b);
            }
        }
}

for (const r of [/\p{L}/u, /\p{Lu}/u, /[\p{Script=Greek}\p{N}]/u, /\P{L}/u, /\p{Emoji}/u, /[^\p{L}\p{N}]/u, /\p{sc=Han}/u, /[\u0100\u0102\u0104\u0106\u0108\u010a\u010c\u0200-\u02ff\ue000-\uffff]/]) {
    const run = new RegExp("^(?:" + r.source + ")+$", r.flags), either = new RegExp("(?:" + r.source + "|q)x", r.flags);
    for (let c = 0; c < 0x110000; c += c < 0x3400 ? 1 : 1 + rnd(97)) {
        const s = r.unicode ? String.fromCodePoint(c) : String.fromCharCode(c);
        const one = r.test(s + "\u0100"[0].slice(1));
        n++;
        if ((run.test(s + s) !== one || either.test(s + "x") !== (one || s === "q")) && bad++ < 5) print("differs", r, c.toString(16), one);
    }
}

for (let i = 0; i < 30; i++) {
    const s = "a\u{1f468}\u200d\u{1f469}\u200d\u{1f467}b\u{1f468}\u200d\u{1f469}c\u{1f1e9}\u{1f1ea}\u{1f1e9}d#\ufe0f\u20e3 1 \u2764\ufe0f";
    const t = s.replace(/\p{RGI_Emoji}/gv, m => "<" + m.length + ">");
    if (t !== "a<8>b<2>\u200d<2>c<4>\u{1f1e9}d<3> 1 <2>" && bad++ < 5) print("differs", t);
}
if (bad) throw new Error(bad + " of " + n + " differ");
print("ok", n);
