// A global whose value compiled code has taken for constant, written by code that was compiled before and after, and in other ways.
const log = typeof print === "function" ? print : console.log;
const g = globalThis;
const ev = (0, eval);
ev("var count = 1; var fn = function () { return 1; }; var flag = false; var text = 'a';");
const read = ev("(function () { return count + ':' + fn() + ':' + flag + ':' + text; })");
const wcount = ev("(function (v) { count = v; })"), wfn = ev("(function (v) { fn = v; })"), wflag = ev("(function (v) { flag = v; })");
function many(f, n, a) { let r; for (let i = 0; i < n; i++) r = f(a); return r; }
// the writers have code first
many(wcount, 3000, 2); many(wflag, 3000, true);
log(many(read, 4000));
wcount(3); log(read()); wflag(false); log(read());
log(many(read, 4000));
wfn(function () { return 2; }); log(read());
many(wfn, 3000, function () { return 3; }); log(read());
log(many(read, 4000));
// the readers have code first
g.text = "b"; log(read());
log(many(read, 4000));
Object.defineProperty(g, "text", { value: "c", writable: true, configurable: true }); log(read());
log(many(read, 4000));
g["te" + "xt"] = "d"; log(read());
Reflect.set(g, "text", "e"); log(read());
log(many(read, 4000));
Object.assign(g, { text: "f" }); log(read());
Object.defineProperty(g, "text", { get() { return "got"; }, configurable: true }); log(many(read, 3000));
delete g.text;
try { log(read()); } catch (e) { log(e.name); }
g.text = "again"; log(many(read, 3000));
// written inside a function the reader calls, in the middle of the loop that reads it
ev("var step = 1; function bump(i) { if (i === 2500) step = 10; return i; }");
const sum = ev("(function (n) { let s = 0; for (let i = 0; i < n; i++) { bump(i); s += step; } return s; })");
log(sum(1000), sum(1000), sum(5000), sum(100));
ev("function helper(x) { return x + 1; }");
const use = ev("(function (n) { let s = 0; for (let i = 0; i < n; i++) s += helper(i); return s; })");
log(use(3000)); ev("function helper(x) { return x + 2; }"); log(use(3000)); ev("helper = x => x * 2"); log(use(3000));
