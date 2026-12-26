// Matches with 9 to 17 groups, kept, changed and dropped, and replaces that only take off the ends.
function churn(n) { var a; for (var i = 0; i < n; i++) a = { i: i, a: [i, i + 1], s: "x" + i }; return a; }
var out = [], kept = [], i, n;
var url = /(((\w+):\/\/)([^\/:]*)(:(\d+))?)?([^#?]*)(\?([^#]*))?(#(.*))?/;
function run(re, s) { return re.exec(s); }
for (i = 0; i < 3000; i++) {
    var m = run(url, i % 3 ? "http://host" + i + ":80/path/file" + i + "?q=" + i + "#top" : "file" + i);
    if (i % 100 === 0) kept.push(m);
    if (i % 500 === 7) { m.push("more"); m.extra = i; m[1] = null; kept.push(m); }
}
churn(50000);
for (i = 0; i < kept.length; i++) out.push(kept[i].length + "|" + kept[i].index + "|" + kept[i].input + "|" + kept[i].join(",") + "|" + kept[i].extra + "|" + Object.keys(kept[i]).length);
for (n = 7; n <= 17; n++) {
    var re = new RegExp("(a)?".repeat(n - 1) + "b"), all = [];
    for (i = 0; i < 400; i++) all.push(run(re, "x" + "a".repeat(i % n) + "b" + i));
    churn(3000);
    var sum = 0;
    for (i = 0; i < all.length; i++) for (var j = 0; j < all[i].length; j++) sum += all[i][j] === undefined ? 1 : 10 * all[i][j].length;
    out.push(n + ":" + sum + ":" + all[399].length + ":" + JSON.stringify(all[n]) + all[5].groups + all[6].index);
    var o = { m: all[3] };
    o.m.length = 2; out.push(JSON.stringify(o));
}
var trim = /^\s+|\s+$/g, gaps = /\s*/g, texts = ["", " ", "a", " a", "a ", "  ab cd  ", "x".repeat(300) + "  ", "  " + "y".repeat(300), " " + "z".repeat(40) + " \u00e9 ", "\u20ac  "];
for (i = 0; i < texts.length; i++) {
    var t = texts[i].replace(trim, ""), u = texts[i].replace(gaps, ""), v = texts[i].replace(/x/g, ""), w = texts[i].replace(trim, "<>");
    out.push([t.length, t, u.length, u, v.length, w.length, t + "!", t === texts[i].trim()].join("/"));
    var grown = t; grown += "tail"; out.push(grown.length + grown.slice(-6) + t.length);
}
for (i = 0; i < 20; i++) out.push("0123456789abcdefghijklmnopq".substring(3, 3 + i) + "|" + "0123456789abcdefghijklmnopq".slice(-i));
if (typeof print === "undefined") print = console.log;
print(out.join("\n"));
