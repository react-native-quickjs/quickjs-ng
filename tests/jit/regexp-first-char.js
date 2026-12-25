// A pattern whose first character cannot match fails quickly; lastIndex and a replaced exec behave as always.
const log = typeof print === "function" ? print : console.log;
function run(re, s) { let n = 0; for (let i = 0; i < 3000; i++) { re.lastIndex = 1; if (re.test(s)) n++; } return n + ":" + re.lastIndex; }
function ex(re, s) { let r; for (let i = 0; i < 3000; i++) { re.lastIndex = 1; r = re.exec(s); } return r + ":" + re.lastIndex; }
function start(re, s) { let r; for (let i = 0; i < 3000; i++) r = re.exec(s); return String(r); }
function tryit(f) { try { return f(); } catch (e) { return e.name; } }
const a = /[a-c]x/y;
log(run(a, "zz"), run(a, "zax"), ex(a, "zz"), ex(a, "zax"), start(/^[a-c]/, "zz"), start(/^[a-c]/, ""), start(/^$/, ""), start(/^a?/, "z"));
const f = Object.freeze(/[a-c]x/y);
function froz(s) { return f.test(s); }
for (let i = 0; i < 3000; i++) tryit(() => froz("zz"));
log(tryit(() => froz("zz")), tryit(() => froz("ax")));
const g = /[a-c]x/y;
function t(re, s) { re.lastIndex = 0; return re.test(s); }
for (let i = 0; i < 3000; i++) t(g, "zz");
log(t(g, "zz"));
g.exec = function () { return { own: 1 }; };
log(t(g, "zz"));
const h = /[a-c]y/y;
for (let i = 0; i < 3000; i++) t(h, "zz");
class R extends RegExp { exec() { return [1]; } }
log(t(new R("[a-c]z", "y"), "zz"));
// more patterns than the table of known ones has places for
const many = [];
for (let i = 0; i < 700; i++) many.push(new RegExp((i & 1 ? "^" : "") + "[" + String.fromCharCode(97 + i % 26) + "]" + i, i % 3 ? "" : "y"));
let hits = 0;
for (let r = 0; r < 12; r++) for (let i = 0; i < 700; i++) { many[i].lastIndex = 0; if (many[i].test(String.fromCharCode(97 + (i + (r & 1)) % 26) + i)) hits++; }
log(hits);
const old = RegExp.prototype.exec;
RegExp.prototype.exec = function () { return null; };
log(t(h, "ay"));
RegExp.prototype.exec = function (s) { return [s]; };
log(t(h, "zz"));
RegExp.prototype.exec = old;
log(t(h, "ay"), t(h, "zz"));
