import { assert } from "./assert.js";

// The call sites that Error.prepareStackTrace gets say the same as the text of the stack: names, lines and columns, of the innermost call and
// of its callers, and which of them were made by `new`.

function both(f) {
    const old = Error.prepareStackTrace, got = [];
    for (const prepare of [undefined, (_, s) => s]) {
        Error.prepareStackTrace = prepare;
        try { got.push(f()); } finally { Error.prepareStackTrace = old; }
    }
    const text = got[0].split("\n").map((l) => l.trim()).filter((l) => l), sites = got[1];
    assert(Array.isArray(sites), true);
    assert(sites.length, text.length);
    sites.forEach((c, i) => {
        const at = c.getFileName() === null ? "native" : `${c.getFileName()}:${c.getLineNumber()}:${c.getColumnNumber()}`;
        assert(`at ${c.getFunctionName() ?? "<anonymous>"} (${at})`, text[i]);
        assert(c.isNative(), at === "native");
    });
    return sites;
}

const stack = () => new Error("x").stack;
function add(a, b) { const s = stack(); return s; }
function outer(n) {
    const a = [n, 1];
    if (n > 0) {
        const r = outer(n - 1); a.push(r); return r;
    }
    return add(a, 2);
}
class Base { constructor(f) { this.s = f(); } }
class Derived extends Base { constructor(f) { super(f); this.t = 1; } get g() { return stack(); } static #p() { return stack(); } static p() { return Derived.#p(); } }
function Old(f) { this.s = f(); }
function* gen() { yield 1; yield stack(); }
const withArguments = function () { return arguments[0](); };

for (let i = 0; i < 3; i++) {
    both(() => outer(3));
    both(() => [1].map(() => add(1, 2))[0]);
    both(() => new Derived(stack).g);
    both(() => Derived.p());
    both(() => [...gen()][1]);
    both(() => withArguments(stack));
    both(() => withArguments.call(null, () => stack()));
    both(() => Reflect.apply(outer, null, [1]));
    both(() => JSON.parse("[1]", function () { return this.x = stack(); }));
    both(() => (0, eval)("(function late(f) { let r;\n  r = f(); return r; })")(stack));

    const made = (sites) => sites.map((c) => `${c.getFunctionName()}${c.isConstructor() ? "!" : ""}`).slice(1, 3).join();
    assert(made(both(() => new Old(stack).s)), "Old!,null");
    assert(made(both(() => new Derived(stack).s)), "Base!,Derived!");
    assert(made(both(() => Reflect.construct(Old, [stack]).s)), "Old!,construct");
    assert(made(both(() => { const o = {}; Old.call(o, stack); return o.s; })), "Old,null");
}

// a function that got another program while it ran
const src = `(function (n, probe) {
  const o = {
    f(n) { let a = [n, n + 1, 2.5], s = "k" + n;
      if (n === 0) return probe();
      const r = this.f(n - 1);
      a.push(s, r);
      return r; } };
  return o.f(n);
})`;
both(() => (0, eval)(src)(3, stack));
