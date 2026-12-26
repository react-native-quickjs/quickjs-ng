// Code that reads an array by a pattern or a loop without an iterator, and a `return` that shows up on any object of the iterator's chain afterwards.
const log = typeof print === "function" ? print : console.log;
const AI = Object.getPrototypeOf([][Symbol.iterator]()), IP = Object.getPrototypeOf(AI);
const one = a => { const [x] = a; return x; }, lit = (a, b) => { const [x, y] = [b, a, 1]; return x - y; }, swap = (a, b) => { [a, b] = [b, a]; return a; };
const first = a => { for (const v of a) return v; }, brk = a => { let s = 0; for (const v of a) { s += v; if (v === 2) break; } return s; }, all = a => { let s = 0; for (const v of a) s += v; return s; };
const inner = a => { let s = 0; for (const [k, v] of a) s += k * v; return s; }, litloop = n => { for (const v of [n, 2, 3]) if (v > 0) return v; };
const pairs = [[1, 2, 3], [4, 5, 6]], nums = [1, 2, 3];
let closed = 0;
const run = n => { let s = 0; for (let i = 0; i < n; i++) s += one([i, 1]) + lit(i, 5) + swap(i, 2) + first(nums) + brk(nums) + all(nums) + inner(pairs) + litloop(3); return s; };
log(run(3000), closed);
for (const [name, o] of [["ArrayIterator", AI], ["Iterator", IP], ["Object", Object.prototype]]) {
    o.return = function () { closed++; return {}; };
    const a = run(1), b = closed; const c = run(2000);
    log(name, a, b, c, closed); closed = 0;
    delete o.return; log(name, run(3000), closed);
    Object.defineProperty(o, "return", { get() { closed++; }, configurable: true }); log(name, "getter", run(3), closed); closed = 0; delete o.return;
    log(run(3000), closed);
}
// other changes of Object.prototype change nothing, and an object put into the chain counts
Object.prototype.zzz = 1; log(run(3000), closed); delete Object.prototype.zzz;
const between = Object.create(Object.prototype, { return: { value() { closed++; return {}; }, configurable: true } });
Object.setPrototypeOf(IP, between); log(run(1), closed); closed = 0; Object.setPrototypeOf(IP, Object.prototype); log(run(3000), closed);
