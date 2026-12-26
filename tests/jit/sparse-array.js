// arrays with a given length and few elements: reads, `in`, copies, growing, shrinking, holes that the prototype answers for
const N = 100000, out = [], a = new Array(N), up = new Array(5000), down = new Array(5000), huge = new Array(1 << 20);
for (let i = 0; i < N; i += 100) a[i] = i;
for (let i = 0; i < 5000; i += 1000) { up[i] = "u" + i; down[4999 - i] = { i }; huge[i * 200] = i; }
function count(x) { let c = 0, s = 0; for (let i = 0; i < x.length; i++) { if (i in x) c++; const v = x[i]; if (v !== undefined) s += typeof v === "number" ? v : 1; } return c + "/" + s; }
for (let k = 0; k < 3; k++) out.push(count(a), count(up), count(down), count(huge.slice(0, 200001)));
out.push(a.slice().length, count(a.slice()), [...a].length, count([...up]), count([].concat(down)), count(a.concat(up, 1)), Object.keys(a).length, Object.keys(huge).length);
let n = 0; a.forEach(() => n++); for (const k in down) n += +k; out.push(n, a.indexOf(300), a.indexOf(undefined), a.includes(undefined), a.lastIndexOf(99900));
out.push(JSON.stringify(up.slice(0, 5)), up.join("").length, a.filter((x) => x % 1000 === 0).length, a.map((x) => x + 1)[500], a.reduce((x, y) => x + y));
Array.prototype[7] = "p"; out.push(a[7], 7 in a, count(up), up.slice(5, 9).join()); delete Array.prototype[7]; out.push(a[7], 7 in a);
a.length = 250; out.push(count(a), a.length); a[100000] = 5; out.push(count(a), a.length); a.push(6); out.push(a.length, a.pop(), a.shift(), a.length, a[99]);
up.sort(); out.push(up.length, up[0], up[4], up[5], 5 in up); down.reverse(); out.push(count(down), typeof down[0], 1 in down);
const f = new Array(1000); Object.freeze(f); try { "use strict"; f[5] = 1; } catch (e) { out.push(e.name); } out.push(5 in f);
const nw = new Array(1000); Object.defineProperty(nw, "length", { writable: false }); nw[999] = 1; nw[5] = 2; try { nw[1000] = 3; } catch (e) { out.push(e.name); } out.push(count(nw), nw.length);
const setter = new Array(1000); let hit = 0; Object.defineProperty(Array.prototype, 500, { set(v) { hit = v; }, configurable: true }); setter[500] = 9; out.push(hit, 500 in setter, setter.hasOwnProperty(500)); delete Array.prototype[500]; setter[500] = 8; out.push(setter[500], setter.hasOwnProperty(500));
(typeof print === "function" ? print : console.log)(out.join("\n"));
