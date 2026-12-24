/* A function can have more blocks than 16 bits count: every name is still found in the scope it was written in. */
import { assert } from "./assert.js";

const repeat = (n, f) => Array.from({ length: n }, (_, i) => f(i)).join("");
const make = (src) => (0, eval)("(" + src + ")");
const N = 65534; /* the scopes around the blocks reach 65536 in the runs below */

for (const n of [N - 4, N, N + 1, N + 2, N + 3, 2 * N + 10]) {
    const f = make(`function (x) { let t = 0; ${repeat(n, () => "if (x > 9) t++;")} return t; }`);
    assert(f(1), 0);
    assert(f(10), n);
}

/* blocks after the 65536th, with names that hide those of the function, of the parameters and of an early block */
const g = make(`function (x) {
    let t = "outer"; const seen = [];
    { let t = "early"; seen.push(t); }
    ${repeat(N + 5, () => "{;}")}
    { let t = "late", x = "inner"; seen.push(t, x, eval("t + x"), (() => t)()); t = 1; seen.push(t); }
    { class C { #p = 5; static has(o) { return #p in o; } get p() { return this.#p; } set p(v) { this.#p = v; } }
      const c = new C; c.p += 2; seen.push(c.p, C.has(c)); }
    try { throw "thrown"; } catch (t) { seen.push(t); }
    try { { u; let u = 1; } } catch (e) { seen.push(e.name); }
    for (let i = 0, fs = []; i < 2; i++) { fs.push(() => i); if (i) seen.push(fs[0](), fs[1]()); }
    with ({ w: "with" }) { seen.push(w, typeof t); w = t; seen.push(w); }
    seen.push(t, x, eval("t"));
    return seen.join();
}`);
assert(g("arg"), "early,late,inner,lateinner,late,1,7,true,thrown,ReferenceError,0,1,with,string,outer,outer,arg,outer");

/* a function in a block whose \`var\` a later declaration takes back */
const h = make(`function () {
    ${repeat(N + 5, () => "{;}")}
    { { function k() { return "block"; } var r = k(); } let k = "let"; r += k; }
    { function m() { return "var"; } }
    return r + typeof k + m();
}`);
assert(h(), "blockletundefinedvar");

/* a name read in a scope whose number, cut to 16 bits, is that of a scope with a variable of the same name: it is the outer one, not yet initialized */
for (let n = N - 6; n < N + 4; n++) {
    const early = make(`function () {
        function f() { { let x = "own"; { let y = x; } } ${repeat(n, () => "{;}")} { { { return x; } } } }
        let r;
        try { r = "read " + f(); } catch (e) { r = e.name; }
        let x = "outer";
        return r + " " + f();
    }`);
    assert(early(), "ReferenceError outer");
}
