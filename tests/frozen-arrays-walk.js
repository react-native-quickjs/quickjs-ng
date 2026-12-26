/* Loops, spreads and patterns over frozen arrays give what they give for any other array, also when the walk is changed on the way. */
function same(a, b, what) { if (String(a) !== String(b)) throw Error(what + ": " + String(a) + " and not " + String(b)); }
const mk = (n) => { const a = []; for (let i = 0; i < n; i++) a.push(i % 3 ? i : "s" + i); return a; };
function walk(a) { let r = ""; for (const x of a) r += x + ","; return r; }
function at(a, n) { let r = ""; for (let i = -1; i < n; i++) r += a[i] + ","; return r; }
function list(a) { return [1, ...a, ...a, 2].join(); }
function take(a) { const [x, , y = "none", ...z] = a; return x + "|" + y + "|" + z; }
function call(a) { return Math.max(...a.map(x => +x || 0)) + String.prototype.concat.call(...["-"], ...a); }
for (let turn = 0; turn < 60; turn++)
    for (const n of [0, 1, 2, 3, 8, 33]) {
        const a = mk(n), b = Object.freeze(mk(n));
        for (const f of [walk, x => at(x, n + 2), list, take, call]) same(f(b), f(a), f.name + " " + n);
    }
/* holes: a frozen array with holes reads the prototype */
const h = [1, , 3]; Object.freeze(h);
same(walk(h), "1,undefined,3,", "a hole"); same([...h].length, 3, "holes spread"); same(1 in [...h], true, "a hole becomes undefined");
/* a sealed one and one that only cannot grow */
same(walk(Object.seal(mk(5))), walk(mk(5)), "sealed"); same(walk(Object.preventExtensions(mk(5))), walk(mk(5)), "not extensible");
/* frozen in the middle of the walk, and emptied before that */
let c = mk(6), seen = ""; for (const x of c) { seen += x + ","; if (x === 1) Object.freeze(c); } same(seen, walk(mk(6)), "frozen on the way");
c = mk(6); seen = ""; for (const x of c) { seen += x + ","; if (x === 1) { c.length = 3; Object.freeze(c); } } same(seen, "s0,1,2,", "cut and frozen on the way");
/* an own iterator and a changed next */
const own = mk(3); own[Symbol.iterator] = function* () { yield "mine"; }; Object.freeze(own); same(walk(own), "mine,", "an own iterator"); same([...own], "mine", "an own iterator spread");
const P = Object.getPrototypeOf([][Symbol.iterator]()), next = P.next; let calls = 0;
P.next = function () { calls++; return next.call(this); };
same(walk(Object.freeze(mk(4))), "s0,1,2,s3,", "a changed next"); same(calls, 5, "calls of the changed next"); P.next = next;
class Sub extends Array { *[Symbol.iterator]() { yield "sub"; } }
same(walk(Object.freeze(Sub.from([1, 2]))), "sub,", "a subclass");
