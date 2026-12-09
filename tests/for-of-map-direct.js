// for-of over a Map or Set steps the iterator's records directly when `next` is the collection iterator's own. Deletes and adds
// during the loop, clear, break, keys/values/entries and a mismatched `next` (a Set iterator's next on a Map iterator, which
// throws) must behave as the iterator protocol does.

function check(cond, what) {
    if (!cond)
        throw new Error("for-of-map-direct: " + what);
}
function run() {
    var m = new Map([[1, "a"], [2, "b"], [3, "c"]]), s = new Set([1, 2, 3]), out = [], k, v;
    for ([k, v] of m) { out.push(k + v); if (k === 1) { m.delete(2); m.set(4, "d"); } }
    check(out.join() === "1a,3c,4d", "map entries with delete and add: " + out.join());
    out = [];
    for (k of m.keys()) out.push(k);
    for (v of m.values()) out.push(v);
    check(out.join() === "1,3,4,a,c,d", "keys and values: " + out.join());
    out = [];
    for (v of s) { out.push(v); if (v === 1) s.clear(); }
    check(out.join() === "1", "set cleared in the loop");
    s = new Set([5, 6, 7]);
    out = [];
    for (v of s) { out.push(v); if (v === 6) break; }
    check(out.join() === "5,6", "break");
    out = [];
    for (v of s.entries()) out.push(v[0] + "=" + v[1]);
    check(out.join() === "5=5,6=6,7=7", "set entries");
    return true;
}
for (var r = 0; r < 300; r++) run();

var setNext = Object.getPrototypeOf(new Set().values()).next;
var threw = false;
try { for (var x of { [Symbol.iterator]: function () { var it = new Map([[1, 1]]).entries(); it.next = setNext; return it; } }) {} }
catch (e) { threw = e instanceof TypeError; }
check(threw, "a Set's next on a Map iterator throws");
