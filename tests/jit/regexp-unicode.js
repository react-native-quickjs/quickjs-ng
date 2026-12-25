/* Unicode mode on 16-bit subjects: characters of two units, and halves that stand alone. The output must not depend on the mode. */
const C = "\u{1f0a1}\u{1f0b1}\u{1f0c1}\u{1f0d1}\u{1f0ae}\u{1f0be}\u{1f0a5}\u{1f0a6}\u{1f0a7}\u{1f0a8}\u{1f0a9}";
const hi = "\ud83c", lo = "\udca1";
const subjects = ["", "abc", "é日本x", "日\u2028本\n", C, "a" + C + "b" + C, hi, lo, hi + hi + lo, hi + lo + lo, lo + hi, "日" + hi, hi + "日" + lo, "\u{10400}\u{10428}k\u212a\u017fS", C + C.slice(1),
    C.slice(0, -1), "\u{1f0a1}\u{1f0a1}x\u{1f0a1}", "日 word \u{1f600}word", "\u{10ffff}\uffff\u{10000}", "\u{1f0a1}\u{1f0b1}".repeat(40) + "!", "日" + "ab".repeat(20)];
const patterns = [/./gu, /[^]/gu, /[^a]/gu, /\u{1f0a1}/gu, /[\u{1f0a1}-\u{1f0ae}]/gu, /[\u{1f0a1}\u{1f0b1}\u{1f0c1}\u{1f0d1}]{2,4}/gu, /([\u{1f0a5}-\u{1f0a9}]{5})|([\u{1f0b1}-\u{1f0be}]{2})/gu,
    /(?:\u{1f0a1}\u{1f0b1}|\u{1f0c1}\u{1f0d1}\u{1f0ae}|\u{1f0a5})/gu, /(?:\u{1f0a1}\u{1f0b1}\u{1f0a1}|\u{1f0c1}|\u{1f0b1}{2,3})/gu, /(?:日本|日\u2028|ab)/gu, /[\u{1f0a1}-\u{1f0d1}]*\u{1f0a8}/gu, /[\u{1f0a1}-\u{1f0d1}]*?\u{1f0a8}/gu,
    /.*\udca1/gu, /\ud83c/gu, /\ud83c+/gu, /[\ud800-\udbff]/gu, /[\udc00-\udfff]+/gu, /(?<=\u{1f0a1})./gu, /(?<=.)\udca1/gu, /(?<!\u{1f0a1})[^]/gu, /(?<=(.)(.))x/gu, /(.)\1/gu, /(?<=\1(.))./gu, /\S+/gu, /[^\s]{3}/gu, /\s/gu,
    /[\u{10400}-\u{10427}]/giu, /k|s/giu, /[ks]+/giu, /\u{10428}/giu, /\bword\b/giu, /\w+/giu, /\W+/gu, /^.|.$/gmu, /.{2,3}\udca1/gu, /[^]{3,}?!/gu, /[^]{70,90}!/gu, /(?=[^]\u{1f0b1})./gu, /(?!\u{1f0a1})./gu, /\p{Lu}/gu,
    /\p{L}+/gu, /[\u0100-\uffff]/gu, /[a\u{10000}-\u{10ffff}]+/gu, /[a-c\u0100-\u0200\u3000-\uffff\u{1f0a1}\u{1f0a5}\u{1f0b1}]+/gu, /(?:a|\u{1f0a1})+/gu, /(?:[a日]|\u{1f0a1}b)+/gu,
    /[\u0101\u0103\u0105\u0107\u0109\u010b\u010d\u010f\u0111\u{1f0a5}]/gu, /\u{1f0a1}+?\u{1f0b1}/gu, /(?:.\u{1f0b1}){2}/gu, /[\u{1f0a1}-\u{1f0d1}]{2,}[\u{1f0a9}]/gsu];
const show = s => Array.from(s, c => c.codePointAt(0).toString(36)).join(",");
for (const p of patterns)
    for (let round = 0; round < 2; round++) {
        let out = [];
        for (const s of subjects)
            for (let k = 0; k < 8; k++) {
                p.lastIndex = 0;
                let m, r = [], n = 0;
                while ((m = p.exec(s)) && n++ < 100) {
                    r.push(m.index + ":" + m.map(x => x === undefined ? "-" : show(x)).join("/"));
                    if (m[0] === "") p.lastIndex++;
                }
                if (k === 7) out.push(r.length > 12 ? r.length + "x" + r.slice(-3).join(";") : r.join(";"));
            }
        if (round) print(p.source.length, p.flags, out.join(" | "));
    }
/* a start inside of a pair */
for (const p of [/./uy, /\udca1/uy, /[^]+/uy])
    for (let i = 0; i < 30; i++)
        for (const at of [1, 2, 3]) {
            p.lastIndex = at;
            const m = p.exec("\u{1f0a1}\u{1f0b1}a");
            if (i === 29) print(p.source, at, m ? m.index + ":" + show(m[0]) : "no", p.lastIndex);
        }
/* the same limits without unicode mode */
for (const p of [/[\u0100-\u0200\u3000-\u4000]/g, /[a\u65e5]+/g, /(?:日本|日a)/g, /\ud83c[\udca1-\udcae]{1,2}/g])
    for (let i = 0; i < 40; i++) {
        const m = subjects.map(s => (s.match(p) || []).length).join();
        if (i === 39) print(p.source.length, m);
    }
