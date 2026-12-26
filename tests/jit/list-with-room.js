/* Lists in brackets and argument lists that go on after a spread: every length, order, holes, iterators that run code, and what is thrown half way. */
function same(a, b, what) { if (String(a) !== String(b)) throw Error(what + ": " + String(a) + " and not " + String(b)); }
function n() { return arguments.length + ":" + Array.prototype.join.call(arguments); }
const one = (a) => n(1, ...a), both = (a) => n("x", ...a, "y"), two = (a, b) => n(0, ...a, ...b, 9), list = (a) => [1, 2, ...a, 3], keep = (a) => { const l = [7, ...a]; l.push(8); return l; };
const join = (...p) => p.flat().join();
const L = [0, 1, 2, 3, 5, 8, 13, 40, 300, 1500].map(k => Array.from({ length: k }, (_, i) => i % 2 ? { toString() { return "o" + i; } } : i));
let kept = [];
for (let t = 0; t < 60; t++)
    for (const a of L) {
        same(one(a), a.length + 1 + ":" + join(1, a), "one before"); same(both(a), a.length + 2 + ":" + join("x", a, "y"), "one on each side");
        same(two(a, L[t % 8]), a.length + L[t % 8].length + 2 + ":" + join(0, a, L[t % 8], 9), "two spreads");
        const l = list(a); same(l, join(1, 2, a, 3), "a list"); same(l.length, a.length + 3, "its length"); same(keep(a), join(7, a, 8), "one that grows on");
        if (t % 9 === 0) kept.push(l);
    }
for (const l of kept) { same(l[0], 1, "a list that was kept"); same(l[l.length - 1], 3, "its end"); }
const holes = [1, , 3]; for (let i = 0; i < 200; i++) { const l = list(holes); same(1 in l && 3 in l, true, "holes become undefined"); same(l, "1,2,1,,3,3", "a list of holes"); }
const it = { *[Symbol.iterator]() { yield "a"; for (let i = 0; i < 20; i++) yield [i]; } }; for (let i = 0; i < 60; i++) { same(one(it), "22:1,a," + [...Array(20).keys()], "an iterator"); same(one("text"), "5:1,t,e,x,t", "text"); }
const bad = { *[Symbol.iterator]() { yield 1; throw "bad"; } }; for (let i = 0; i < 60; i++) { let got = ""; try { list(bad); } catch (e) { got = e; } same(got, "bad", "thrown half way"); }
