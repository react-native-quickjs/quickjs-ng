// a computed key of an object literal: compiled for strings, then other values come
function make(k, v) { return { [k]: v }; }
const log = [];
const key = { toString() { log.push("key"); return "o"; } };
function order(k) { return { [k]: log.push("value") }; }
let sum = 0;
for (let i = 0; i < 20000; i++) {
    sum += make("a" + (i & 3), i)["a" + (i & 3)];
    order("s");
}
if (sum !== 199990000) throw Error("sum " + sum);
const sym = Symbol();
for (let r = 0; r < 300; r++) {
    for (const [k, name] of [["x", "x"], [5, "5"], [-0, "0"], [1.5, "1.5"], [null, "null"], [undefined, "undefined"], [true, "true"], [10n, "10"], [["q"], "q"], [key, "o"], ["a" + r, "a" + r]]) {
        const o = make(k, 7);
        if (Object.keys(o).join() !== name || o[name] !== 7) throw Error(name + " and not " + Object.keys(o));
    }
    if (make(sym, 7)[sym] !== 7) throw Error("symbol");
    log.length = 0;
    order(key);
    if (log.join() !== "key,value") throw Error(log.join());
}
let caught = 0;
for (let r = 0; r < 300; r++) try { make({ toString() { throw 1; } }, 1); } catch (e) { caught += e; }
if (caught !== 300) throw Error("caught " + caught);
