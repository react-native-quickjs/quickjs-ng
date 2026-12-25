// a regexp's fast way is over as soon as anything it relies on in RegExp.prototype is changed, however that is done
function t(re, s) { return re.test(s); } function ex(re, s) { const m = re.exec(s); return m ? m[0] : null; } function rp(s, re) { return s.replace(re, "-"); }
function run(n) { let a = 0, b = "", c = ""; for (let i = 0; i < n; i++) { a += t(/b+/, "abbc"); b = ex(/b+/g, "abbc"); c = rp("a1b2", /\d/g); } return a + b + c; }
const P = RegExp.prototype, exec = P.exec, out = [run(4000)];
P.exec = function (s) { return exec.call(this, "xx" + s); }; out.push(run(3000)); P.exec = function () { return null; }; out.push(run(3)); P.exec = exec; out.push(run(3000));
Object.defineProperty(P, "exec", { value: () => null, configurable: true, writable: true }); out.push(run(3)); P.exec = exec; out.push(run(3000));
Object.defineProperty(P, "flags", { get() { return ""; }, configurable: true }); out.push(run(3)); delete P.exec; try { run(1); } catch (e) { out.push(e.name); } P.exec = exec;
Reflect.set(P, Symbol.replace, function () { return "R"; }); out.push(run(3000)); Object.setPrototypeOf(P, { zz: 1 }); out.push(/a/.zz, run(3));
console.log(out.join("\n"));
