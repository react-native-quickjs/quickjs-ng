// the iterating methods of arrays with a second argument: functions that look at `this` and functions that do not
const a = []; for (let i = 0; i < 50; i++) a.push(i); const o = { k: 3 }, out = [];
const arrow = (v) => v === 30, plain = function (v) { return v === 31; }, uses = function (v) { return v === this.k; }, field = function (v) { return this.k + v > 40; },
    loose = function (v) { return typeof this === "object" && v > 48; }, inner = function (v) { return (() => this.k === v)(); }, viaEval = function (v) { return eval("this.k") === v; },
    strict = function (v) { "use strict"; return this === undefined ? v > 10 : v === this; };
function run(f, t) { return [a.some(f, t), a.every(f, t), a.find(f, t), a.findIndex(f, t), a.filter(f, t).length, a.map(f, t).indexOf(true), a.findLast(f, t), a.findLastIndex(f, t)].join(); }
function each(f, t) { let n = 0; a.forEach((v, i, x) => { if (f.call(t, v)) n += i + x.length; }, t); return n; }
let last = {};
for (let k = 0; k < 400; k++) for (const [n, f] of Object.entries({ arrow, plain, uses, field, loose, inner, viaEval, strict })) {
    if (n === "viaEval" && k % 40) continue;
    const r = run(f, o) + "/" + run(f, k % 2 ? o : { k: 5 }) + "/" + each(f, o) + (n === "strict" ? run(f) + run(f, 7) : "");
    if (last[n + k % 2] !== r) out.push(n + " " + (last[n + k % 2] = r));
}
try { a.some(uses); } catch (e) { out.push(e.name); } try { a.some(1, o); } catch (e) { out.push(e.name); }
(typeof print === "function" ? print : console.log)(out.join("\n"));
