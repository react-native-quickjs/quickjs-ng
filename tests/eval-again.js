// a text given to eval or Function again gives what the first evaluation gave, with objects and functions of its own
function assert(a, b, m) { if (!Object.is(a, b)) throw Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }
var ev = eval, i, r, seen = new Set();
globalThis.n = 0;

for (i = 0; i < 6; i++) {
    r = ev("({ a: [1, 2], f: function () { return this.a.length; }, r: /x/g })");
    assert(r.f(), 2); r.a.push(i); assert(r.r.lastIndex, 0); r.r.lastIndex = 5;
    assert(seen.has(r), false); seen.add(r); seen.add(r.f);
}
assert(seen.size, 12, "own objects");
for (i = 0; i < 6; i++) {
    var f = new Function("a", "b", "return a * b + (this === globalThis ? 1 : 0)");
    assert(f(3, i), 3 * i + 1); assert(seen.has(f), false); seen.add(f); f.tag = i;
    assert(Object.keys(f).length, 1); assert(f.toString(), "function anonymous(a,b\n) {\nreturn a * b + (this === globalThis ? 1 : 0)\n}");
}
// template objects are one for each evaluation
globalThis.tag = s => s;
var one = ev("tag`x${1}y`"), two = ev("tag`x${1}y`"), three = ev("tag`x${1}y`");
assert(one !== two && two !== three && one !== three, true, "template objects");
// var, let and function declarations each time
for (i = 0; i < 5; i++) {
    delete globalThis.zz;
    assert(ev("var zz = 1; let q = zz + 1; function zf() { return q++; } zf(); zf()"), 3);
    assert(zz, 1); assert(zf(), 4);
}
// an exception, a syntax error, strict code and one text inside another
for (i = 0; i < 5; i++) {
    try { ev("n++; throw n"); } catch (e) { assert(e, i + 1); }
    try { ev("var 1x"); assert(0, 1); } catch (e) { assert(e instanceof SyntaxError, true); }
    assert(ev("'use strict'; (function () { return this; })()"), undefined);
    assert(ev("eval('1 + ' + 'n * 0 + 1') + (0, eval)('1 + 1')"), 4);
}
globalThis.nest = 0; globalThis.again = again; for (i = 0; i < 5; i++) { nest = 0; assert(ev("nest++ < 4 ? (0, eval)(\"again()\") : nest"), 5); }
function again() { return ev("nest++ < 4 ? (0, eval)(\"again()\") : nest"); }
// the surroundings change between two evaluations
globalThis.g1 = 1; for (i = 0; i < 4; i++) { assert(ev("typeof g1"), i & 1 ? "undefined" : "number"); if (i & 1) globalThis.g1 = 1; else delete globalThis.g1; }
// generators, classes, async, wide text; more texts than are kept
for (i = 0; i < 4; i++) {
    assert([...ev("(function* () { yield 1; yield 2; })()")].join(), "1,2");
    var C = ev("(class { static #c = 0; static up() { return ++this.#c; } })"); assert(C.up() * 10 + C.up(), 12);
    assert(ev("'\u4e2d\u6587'.length + '\u00e9'.length"), 3);
    for (var k = 0; k < 40; k++) assert(ev("(" + k + " + 1)"), k + 1);
}
(typeof print === "function" ? print : console.log)("ok");
