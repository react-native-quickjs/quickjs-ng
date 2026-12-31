out = (function () {
    let s = "", w = "\u4e2d";
    for (let i = 0; i < 60; i++) { s += i; w += "x" + i; s = s + "-" + `<${i}>`; }
    const t = s.split("-").map((x) => x.toUpperCase().padStart(6, "."));
    const big = "ab".repeat(3000), m = new Map(); m.set(s, 1); m.set(s.slice(0, -1) + s.at(-1), 2);
    return [s.length, w.slice(3, 40), t[7], big.indexOf("ba", 2001), m.size, s.replaceAll("<", "(").length, w.normalize("NFD").length, [..."a\u{1f600}b"].length, encodeURIComponent(w.slice(0, 9)), String.raw`a${1}b`, s.localeCompare(w), parseInt("77") + (12.5).toFixed(3), 255n ** 20n + ""].join("|");
})();
