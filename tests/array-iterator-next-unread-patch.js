// %ArrayIteratorPrototype%.next replaced before anything read it: a spread call, an array literal spread and a for-of over a plain
// array, warmed while `next` was still the builtin's untouched entry, must call the replacement.

function check(cond, what) {
    if (!cond)
        throw new Error("array-iterator-next-unread-patch: " + what);
}
function sum3(a, b, c) { return "" + a + b + c; }
function spreadCall(arr) { return sum3(...arr); }
function spreadLit(arr) { return [0, ...arr].join(); }
function forOf(arr) { var s = ""; for (var x of arr) s += x; return s; }
function run(arr) { return spreadCall(arr) + "|" + spreadLit(arr) + "|" + forOf(arr); }
var a = [1, 2, 3], i, calls = 0;
for (i = 0; i < 2000; i++)
    check(run(a) === "123|0,1,2,3|123", "warm " + run(a));
Object.getPrototypeOf(Object.getPrototypeOf([][Symbol.iterator]())).constructor;
var ip = Object.getPrototypeOf([][Symbol.iterator]());
ip.next = function () { calls++; return { done: true, value: undefined }; };
check(run(a) === "undefinedundefinedundefined|0|", "patched " + run(a));
check(calls === 6, "calls " + calls);
