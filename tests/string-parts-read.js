// Single characters read from a string that was put together from parts, before and after it is made flat.
function check(c, what) { if (!c) throw new Error(what); }

function made(n, wide) {
    let s = "", t = [];
    for (let i = 0; i < n; i++) {
        const part = String.fromCharCode(97 + i % 26).repeat(600 + i % 7) + (wide && i === n - 1 ? "\u1234" : i);
        s += part;
        t.push(part);
    }
    return [s, t.join("")];
}
for (const wide of [false, true]) {
    const [s, flat] = made(150, wide);

    for (let k = 0; k < 3; k++) {
        for (let i = 0; i < flat.length; i += 7)
            check(s[i] === flat[i], `character ${i}`);
        check(s[flat.length] === undefined && s[-1] === undefined && s[1.5] === undefined && s["3"] === flat[3], "outside");
    }
    check(s === flat, "the same text");
}
// what is outside is looked for in the prototypes
{
    const [s, flat] = made(20, false);

    Object.defineProperty(String.prototype, flat.length + 2, { get() { "use strict"; return typeof this; }, configurable: true });
    check(s[flat.length + 2] === "string" && s[flat.length + 1] === undefined && "ab"[flat.length + 2] === "string", "a getter for an index");
    check(s[0] === flat[0], "a character is its own");
    delete String.prototype[flat.length + 2];
}
// appending and looking at the end by turns
{
    let s = "";

    for (let i = 0; i < 30000; i++) {
        s += "part of a text " + i % 10;
        check(s[s.length - 1] === String(i % 10) && s[0] === "p", `after ${i}`);
    }
}
(typeof print === "function" ? print : console.log)("ok");
