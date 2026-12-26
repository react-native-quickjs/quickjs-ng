// names read on strings and on functions with properties of their own: absent ones, ones of Object.prototype, and what changes that later
const texts = ["a", "bc", "long text " + Math.floor(3.5), "\u4e2d"], out = [];
function kind(o) { return o.$$typeof; }
function own(o) { return o.hasOwnProperty; }
function name(o) { return o.displayName || o.name || "none"; }
const fns = [];
for (let i = 0; i < 40; i++) { const f = new Function("a", "return a+" + i); if (i & 1) f["p" + i] = i; if (i % 3 === 0) f.displayName = "D" + i; f.defaultProps = i % 5 ? undefined : { i }; fns.push(f); }
function run(tag) {
    let n = 0, same = 0, s = "", d = 0;
    for (let i = 0; i < 20000; i++) {
        if (kind(texts[i & 3]) !== undefined) n++;
        if (own(texts[i & 3]) === Object.prototype.hasOwnProperty) same++;
        const f = fns[i % 40];
        if (f.$$typeof !== undefined) n += 100000;
        if (f.defaultProps) d += f.defaultProps.i;
        if (i < 200) s += name(f);
    }
    out.push(tag + " " + n + " " + same + " " + d + " " + s.length);
}
run("plain");
Object.prototype.$$typeof = 1; run("on Object.prototype"); delete Object.prototype.$$typeof; run("gone");
String.prototype.$$typeof = 2; run("on String.prototype"); delete String.prototype.$$typeof; run("gone");
Function.prototype.$$typeof = 3; run("on Function.prototype"); delete Function.prototype.$$typeof; run("gone");
Object.defineProperty(Object.prototype, "$$typeof", { get() { return typeof this; }, configurable: true }); run("getter"); delete Object.prototype.$$typeof;
fns[3].displayName = "other name"; delete fns[6].displayName; run("changed");
const p = Object.getPrototypeOf(String.prototype); Object.setPrototypeOf(String.prototype, { $$typeof: 5, __proto__: p }); run("between"); Object.setPrototypeOf(String.prototype, p); run("gone");
(typeof print === "function" ? print : console.log)(out.join("\n"));
