/* Names are looked up where they are in the source, and strings are copied in runs: what ends a run counts at each place, and at each length. */
import { assert } from "./assert.js";

const run = (0, eval);
const error = (source) => { try { run(source); } catch (e) { return e.name + ": " + e.message; } return "none"; };

const plain = "abcdefghijklmnopqrstuvwxyz0123456789 ABCDEF";
for (let length = 0; length <= 40; length++) {
    const text = plain.slice(0, length);
    assert(run(`'${text}'`), text);
    assert(run(`"${text}"`), text);
    assert(run("`" + text + "`"), text);
    for (let at = 0; at <= length; at++) {
        const a = text.slice(0, at), b = text.slice(at);
        assert(run(`'${a}\\n${b}'`), a + "\n" + b);
        assert(run(`'${a}\\'${b}'`), a + "'" + b);
        assert(run(`'${a}"${b}'`), a + '"' + b);
        assert(run(`"${a}'${b}"`), a + "'" + b);
        assert(run(`'${a}$\`${b}'`), a + "$`" + b);
        assert(run(`'${a}\u00e9${b}'`), a + "\u00e9" + b);
        assert(run(`'${a}\u4e2d${b}\\t'`), a + "\u4e2d" + b + "\t");
        assert(run(`'${a}\t\0${b}'`), a + "\t\0" + b);
        assert(run(`'${a}\\\n${b}'`), a + b);
        assert(run(`'${a}\u2028${b}'`), a + "\u2028" + b);
        assert(run("`" + a + "$" + b + "`"), a + "$" + b);
        assert(run("`" + a + "${1}" + b + "`"), a + "1" + b);
        assert(run("`" + a + "\r\n" + b + "`"), a + "\n" + b);
        assert(run("String.raw`" + a + "\\u" + b.replace(/[^g-z]/g, "") + "`"), a + "\\u" + b.replace(/[^g-z]/g, ""));
        assert(error(`'${a}\n${b}'`), "SyntaxError: unexpected end of string");
        assert(error(`"${a}\r${b}"`), "SyntaxError: unexpected end of string");
    }
    assert(error(`'${text}`), "SyntaxError: unexpected end of string");
    assert(error(`'${text}"`), "SyntaxError: unexpected end of string");
    /* a name of the length, by itself, with an escape and with a letter that is not ASCII at each place */
    const name = "$" + text.replace(/ /g, "_");
    assert(run(`(function () { var ${name} = 7; return ${name}; })()`), 7);
    for (let at = 0; at <= length; at += 5) {
        const a = name.slice(0, at + 1), b = name.slice(at + 1);
        assert(run(`(function () { var ${a}\\u0061${b} = 8; return ${a}a${b}; })()`), 8);
        assert(run(`(function () { var ${a}\u00e9${b} = 9; return ${a}\\u{e9}${b}; })()`), 9);
        assert(Object.keys(run(`({ ${a}\u00e9${b}: 1 })`))[0], a + "\u00e9" + b);
    }
}
/* the last token of the source */
assert(run("var lastName = 5; lastName"), 5);
assert(run("typeof x"), "undefined");
/* a keyword is one in some functions only, and never with an escape */
assert(run("(function () { var await = 1, yield = 2, let = 3, static = 4, using = 5, async = 6; return await + yield + let + static + using + async; })()"), 21);
for (const word of ["yield", "let", "static", "public", "implements"])
    assert(error(`(function () { "use strict"; var ${word}; })`).startsWith("SyntaxError"));
assert(error("async function f() { var await; }").startsWith("SyntaxError"));
assert(error("function* f() { var yield; }").startsWith("SyntaxError"));
assert(error("var v\\u0061r").startsWith("SyntaxError"));
assert(run("({ v\\u0061r: 3 }).var"), 3);
/* the position of what follows a string that has lines in it */
let where = "";
try { run("'a\\\nb'; `c\nd`;\n  null.x"); } catch (e) { where = e.stack; }
assert(/:4:\d+/.test(where), true, where);
