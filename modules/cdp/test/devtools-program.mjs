// The program that devtools-test.mjs looks at. Line numbers count there: add at the end.
class Point {
    #secret = 7;
    constructor(x, y) { this.x = x; this.y = y; }
    get length() { return Math.hypot(this.x, this.y); }
    move(dx) {
        const before = this.x;
        this.x += dx;
        return before + this.#secret;
    }
}
function inner(n, label) {
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += i;
    }
    const text = label + sum;
    return text;
}
function outer(n) {
    const point = new Point(3, n), list = [1, 2, { three: 3 }], map = new Map([["key", point]]);
    const moved = point.move(1);
    const text = inner(n, "sum ");
    return [point, list, map, moved, text];
}
function throwing() {
    const why = "on purpose";
    throw new TypeError("thrown " + why);
}
function catching() {
    try { throwing(); } catch (e) { return e.message; }
}
async function later(n) {
    await null;
    const doubled = n * 2;
    return doubled;
}
async function waiting(n) {
    const got = await later(n);
    return got;
}
function busyLoop(times) {
    let n = 1;
    for (let i = 0; i < times; i++)
        n = (n * 3 + i) | 0;
    return n;
}
function busyCalls(times) {
    let n = 0;
    for (let i = 0; i < times; i++) n += busyLoop(20000);
    return n;
}
class Leaked { constructor(i) { this.i = i; this.text = "leaked " + i; } }
const kept = [];
function leak(count) { for (let i = 0; i < count; i++) kept.push(new Leaked(i)); return kept.length; }

Object.assign(globalThis, { Point, outer, throwing, catching, waiting, busyLoop, busyCalls, leak, kept });
setInterval(function tick() {}, 1000);
console.log("ready");
