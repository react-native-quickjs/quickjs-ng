/* Each pattern on each subject often enough to be compiled; the output must not depend on the mode. */
const patterns = [/a+b/, /a*?b/, /[^"]*"/, /(a|ab)(c|bcd)(d*)/, /(?:foo|bar|baz)\d{2,4}/, /\bword\b/i, /^\s*(\w+)\s*=\s*(.*)$/m, /(\w+) \1/, /(?<=\$)\d+/,
    /(?<!a)b/, /a(?=b)(b?)/, /a(?!b)./, /x{3}/, /[a-z]{2,5}?z/, /(a{0,2}b)*c/, /((a)|b)*/, /.\n?$/, /[é-ü]+/i, /\u2028|\s$/, /(?:a|b|c|dd)+e/, /()|x/, /(?:(x)|y)+/, /k/i,
    /(z)((a+)?(b+)?(c))*/];
const subjects = ["", "aaab", "aaaa", "say \"hi\"", "abcd", "foo12 bar1 baz12345", "a Word here", "  key = value \nnext=1", "hey hey you", "cost $42", "bab", "ab", "xxxx",
    "abcz", "aabbbc", "éÜß", "a\u2028", "abcdde", "yxy", "\u212a", "zaacbbbcac", "日本 hey hey", "x".repeat(300) + "é"];
for (const p of patterns)
    for (let round = 0; round < 3; round++) {
        const out = [];
        for (const s of subjects)
            for (let k = 0; k < 5; k++) {
                const m = p.exec(s);
                if (k === 4) out.push(m ? m.index + ":" + Array.from(m, x => x === undefined ? "-" : x.length > 20 ? x.length : x).join("/") : "no");
            }
        if (round !== 1) print(p.source, out.join(" ").replace(/\n/g, "\\n"));
    }
/* classes with limits on both sides of 256 */
{
    const text = "aZ09_-é\u0100\u2028\uffff\n";
    for (const r of [/[a-z]/g, /[^a-z]/g, /[\u0000-\u00ff]/g, /[\u0080-\uffff]/g, /[a\u0100-\u0200]/g, /[^\n]/g, /\S/g, /\u0100/g, /[\u{10000}-\u{10ffff}a]/gu]) {
        let n = 0;
        for (let i = 0; i < 40; i++)
            n += (text.match(r) || []).length + ("plain a".match(r) || []).length;
        print(r.source, n);
    }
}
