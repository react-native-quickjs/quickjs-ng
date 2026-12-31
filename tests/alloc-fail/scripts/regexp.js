out = (function () {
    const s = "2024-01-02 and 2025-11-30, a@b.cd; " + "xyz ".repeat(20), r = [];
    for (const m of s.matchAll(/(?<y>\d{4})-(?<m>\d\d)-(\d\d)/g)) r.push(m.groups.y + m[3] + m.index);
    r.push(s.replace(/(\w+)@(\w+)/, "$2 at $1").length, s.split(/[ ,;]+/).length, /(a+)+b/.test("aaaaaaaaaaaac"), /\p{L}+/u.exec("  \u00e9t\u00e9 ")[0], new RegExp("(?<=a)" + "b".repeat(3), "gi").source);
    r.push("aBcAbC".replace(/b/gi, (x) => x + x), s.search(/;/), JSON.stringify(/(x)(y)?/d.exec("ax").indices));
    return r.join("|");
})();
