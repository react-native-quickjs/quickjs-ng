// JSON.parse reads text of 16-bit characters where it is: it accepts the same texts and gives the same values as for 8-bit text.
function assert(ok, msg) { if (!ok) throw Error("assertion failed: " + msg); }
let seed = 12345;
const rnd = n => (seed = (seed * 1103515245 + 12345) & 0x7fffffff, (seed >> 8) % n);
const strings = ["", "a", "ab", "seven77", "eight888", "nine99999", "a longer one with sixteen and more", "\n\t\"\\/\b\f\r", "\u00e9t\u00e9", "\u0000\u001f", "q\"", "\\", "x".repeat(300), "y".repeat(3000), "0", "12", "length", "__proto__"];
const spaces = ["", "", "", " ", "\n", "\t \r\n"];
const numbers = [0, -0, 1, -1, 7, 1234567890, 4294967296, 0.1, -1.5e300, 5e-324, 123456789012345680000, 1e21, 0.000001234, 2147483648, -2147483648];
const sp = () => spaces[rnd(spaces.length)];
function text(depth) {
    const k = rnd(depth > 0 ? 9 : 6);
    if (k < 2) return JSON.stringify(strings[rnd(strings.length)]);
    if (k < 4) return Object.is(numbers[rnd(2)], -0) ? "-0" : ["1E5", "1e+2", "-12.50e-1", "0", "10000000000000000000000001", String(numbers[rnd(numbers.length)])][rnd(6)];
    if (k === 4) return ["true", "false", "null"][rnd(3)];
    if (k === 5) return '"\\u00' + (16 + rnd(80)).toString(16) + 'z\\ud83d\\ude00"';
    const n = rnd(5), parts = [];
    for (let i = 0; i < n; i++)
        parts.push(sp() + (k < 7 ? "" : JSON.stringify(k === 7 ? "p" + i : strings[rnd(strings.length)]) + sp() + ":" + sp()) + text(depth - 1) + sp());
    return k < 7 ? "[" + (parts.join(",") || sp()) + "]" : "{" + (parts.join(",") || sp()) + "}";
}
const whole = s => JSON.parse(JSON.stringify([s]))[0];      // a string of one piece, not one that is put together
const show = v => JSON.stringify(v, (k, x) => Object.is(x, -0) ? "minus zero" : x);
function read(t) { try { return show(JSON.parse(t)); } catch (e) { assert(e instanceof SyntaxError, e + " for " + t); return "no"; } }
function same(t) {
    const narrow = read('["",' + t + "]"), wide = read('["\u20ac",' + t + "]");
    assert(read(whole('["\u20ac",' + t + "]")) === wide, "in one piece: " + t.slice(0, 200));
    assert(wide === (narrow === "no" ? "no" : '["\u20ac"' + narrow.slice(3)), t.slice(0, 200) + "\n" + narrow.slice(0, 200) + "\n" + wide.slice(0, 200));
    return narrow !== "no";
}
let good = 0, bad = 0;
for (let i = 0; i < 3000; i++) {
    const t = text(4);
    assert(same(t), "a text of this test is no JSON: " + t);
    for (let j = 0; j < 3; j++) {       // a character less, more, or another one
        const at = rnd(t.length + 1), c = '{}[]",:\\ 0-+.eEtrufalsn\u0001\n\u00ff'[rnd(28)];
        same(t.slice(0, at) + ["", c, c][j] + t.slice(at + (j !== 1))) ? good++ : bad++;
    }
}
assert(good > 200 && bad > 2000, good + " " + bad);
for (const t of ["", " ", "\u20ac", '"\u20ac', '"\u20ac"x', "[1,\u20ac]", "[1\u0131]", "tr\u0175e", '{"a\u20ac":1', '["\\u00\u0661\u0661"]', "[1]\u2003", '"\\', '"\u20ac\\u12', "\ufeff[]"])
    assert(read(t) === "no", "accepted: " + t);
// names that are not of 8 bits, a lone half of a pair, objects of one shape
const o = JSON.parse(' {"\u20ac":[{"a":1,"b":"\ud800"},{"a":2,"b":"\udc00x"},{"b":3,"a":"\u20ac"}],"n\\u20ac":{"\u20ac":null}} ');
assert(o["\u20ac"].length === 3 && o["\u20ac"][0].b === "\ud800" && o["\u20ac"][1].b === "\udc00x" && o["\u20ac"][2].a === "\u20ac" && o["n\u20ac"]["\u20ac"] === null, "names");
assert(Object.keys(o["\u20ac"][2]).join() === "b,a", "order");
// two pieces that were put together
assert(JSON.parse('["' + "\u20ac".repeat(500) + "a".repeat(400) + '"]')[0].length === 900, "a text of pieces");
