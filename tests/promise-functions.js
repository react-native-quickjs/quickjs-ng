// The two functions a promise is settled with: only the first call of either counts, each has its own properties, and they may outlive one another.
function check(v, w, m) { if (v !== w) throw new Error(m + ": " + String(v) + " and not " + String(w)); }
const out = [];
for (let i = 0; i < 3; i++) {
    let f, g;
    const p = new Promise((a, b) => { f = a; g = b; });
    check(Object.getOwnPropertyNames(f).join(), "length,name", "names");
    check(f.length + g.length, 2, "length");
    check(f.name + g.name, "", "name");
    check(Object.getPrototypeOf(f), Function.prototype, "prototype");
    f.x = i; f.y = 2; f.z = 3; f.w = 4; f.v = 5;
    check(g.x, undefined, "their own");
    delete f.name; delete f.length;
    check(Object.keys(f).join(), "x,y,z,w,v", "keys");
    if (i == 1) g("no"), f("late"); else f("yes" + i), g("late"), f("later");
    p.then(v => out.push(v), e => out.push(e));
}
let keep;
(function () { new Promise((a, b) => { keep = b; }).catch(e => out.push("kept " + e)); })();
if (typeof gc === "function") gc();
keep("alone");
// a promise that only its own functions name
for (let i = 0; i < 2000; i++) { let r; const p = new Promise((a, b) => { r = a; b.back = a; a.back = b; }); r.p = p; p.r = r; if (i & 1) r(p.r === r); }
class Q extends Promise {}
new Q((a, b) => b("sub")).catch(e => out.push(e));
new Promise(() => { throw "thrown"; }).catch(e => out.push(e));
new Promise((a, b) => { a("first"); throw "ignored"; }).then(e => out.push(e));
Promise.resolve().then(() => 0).then(() => 0).then(() => 0).then(() => { check(out.join(), "yes0,no,yes2,kept alone,sub,thrown,first", "order"); print("ok"); });
