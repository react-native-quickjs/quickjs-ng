// A getter that only ever runs as a part of compiled code, and meets new kinds of objects all the time: what goes wrong in it has to be learned,
// or its callers are compiled again and again with the same mistake and are given up in the end.
const log = typeof print === "function" ? print : console.log;
class Kind { static get One() { return Kind._one; } }
Kind._one = Symbol("one"); Kind._two = Symbol("two");
class Arg {
    constructor(i) { this._kind = i & 1 ? Kind._one : Kind._two; this.n = i; }
    get isOne() { return this._kind == Kind.One; }
    forEach(what, a, b, f) { return what.forEach(this, a, b, f); }
}
class Slot { static forEach(arg, a, b, f) { if (!arg.isOne) return; f(arg.n + a + b); return arg.n % 3 ? undefined : arg; } }
class Inst {
    constructor(args) { this._args = args; }
    visit(i, f, ...r) { const to = f(this._args[i], ...r); if (to) this._args[i] = to; }
    each(what, f) { const n = this._args.length; for (let i = 0; i < n; i++) this.visit(i, (arg, a, b) => arg.forEach(what, a, b, f), i, 1); }
}
let sum = 0;
function make(k, i) { const o = new Arg(i); o["p" + k] = i; if (k % 3 === 0) delete o["p" + k]; return o; }
for (let k = 0; k < 60; k++) {
    const insts = [];
    for (let i = 0; i < 20; i++) insts.push(new Inst([make(k, i), make(k + 1, i + 1), make(k + 2, i + 2)]));
    for (let r = 0; r < 60; r++) for (const inst of insts) inst.each(Slot, v => { sum += v; });
}
log(sum);
