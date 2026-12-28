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

// text that another tool has made, with a map to what it was made from
(0, eval)("globalThis.mapped=function mapped(a){const b=a*2;return b+1};" + "\n//# sourceURL=small.js\n//# source" + "MappingURL=data:application/json;base64,eyJ2ZXJzaW9uIjozLCJzb3VyY2VzIjpbImJlZm9yZS5qcyJdLCJzb3VyY2VzQ29udGVudCI6WyIvLyB0aGUgdGV4dCBiZWZvcmUgaXQgd2FzIG1hZGUgc21hbGxcbmdsb2JhbFRoaXMubWFwcGVkID0gZnVuY3Rpb24gbWFwcGVkKHZhbHVlKSB7XG4gICAgY29uc3QgZG91YmxlZCA9IHZhbHVlICogMjtcbiAgICByZXR1cm4gZG91YmxlZCArIDE7XG59O1xuIl0sIm5hbWVzIjpbInZhbHVlIiwiZG91YmxlZCJdLCJtYXBwaW5ncyI6IkFBQ0Esa0JBQW9CLGdCQUFnQkEsR0FDaEMsTUFBTUMsRUFBVUQsSUFDaEIsT0FBT0MsR0FDWCJ9");
class Rich {
    #hidden = 1; static made = 2;
    get late() { return "asked for"; }
    get bad() { throw new Error("no value"); }
    set only(v) {}
    constructor() { this.self = this; this.fn = later; this[Symbol("s")] = 3; this.list = Array.from({ length: 250 }, (_, i) => i); this.buffer = new Uint8Array([1, 2, 3]).buffer; }
    async method() {}
}
// $twice(n) calls imported(n) and then $spin(n), which counts down
const bytes = Uint8Array.from(atob("AGFzbQEAAAABBgFgAX8BfwIHAQFxAWYAAAMDAgAABwkBBXR3aWNlAAIKiAECfQEBfwEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEDQCABIABqIQEgAEEBayIADQALIAELCAAgABAAEAELABUEbmFtZQEOAgEEc3BpbgIFdHdpY2U="), c => c.charCodeAt(0));
const loadWasm = () => { globalThis.twice = new WebAssembly.Instance(new WebAssembly.Module(bytes), { q: { f: function imported(n) { return n; } } }).exports.twice; return "loaded"; };
function wasmCalls(times) { for (let i = 0; i < times; i++) twice(3e6); return "called"; }
Object.assign(globalThis, { Rich, loadWasm, wasmCalls });
