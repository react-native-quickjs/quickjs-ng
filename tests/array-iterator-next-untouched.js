// %ArrayIteratorPrototype%.next is made on first touch. A spread, an array literal spread or a for-of over a plain array reads the
// elements directly while the array iterator is the original one, which includes a `next` not made yet; once `next` or
// Array.prototype[Symbol.iterator] is replaced, every one of them goes through the iterator, also in code that ran (and was warmed)
// before; restoring them restores the direct read.

function check(cond, what) {
    if (!cond)
        throw new Error("array-iterator-next-untouched: " + what);
}
function sum3(a, b, c) { return "" + a + b + c; }
function spreadCall(arr) { return sum3(...arr); }
function spreadLit(arr) { return [0, ...arr].join(); }
function forOf(arr) { var s = ""; for (var x of arr) s += x; return s; }
function run(arr) { return spreadCall(arr) + "|" + spreadLit(arr) + "|" + forOf(arr); }
var a = [1, 2, 3], i;
for (i = 0; i < 2000; i++)
    check(run(a) === "123|0,1,2,3|123", "warm " + run(a));
var ip = Object.getPrototypeOf([][Symbol.iterator]());
var desc = Object.getOwnPropertyDescriptor(ip, "next");
var onext = desc.value;
check(typeof onext === "function" && desc.writable && desc.configurable && !desc.enumerable, "descriptor");
ip.next = function () { var r = onext.call(this); if (!r.done) r.value = "n" + r.value; return r; };
check(run(a) === "n1n2n3|0,n1,n2,n3|n1n2n3", "patched next " + run(a));
ip.next = onext;
check(run(a) === "123|0,1,2,3|123", "restored next " + run(a));
var oit = Array.prototype[Symbol.iterator];
Array.prototype[Symbol.iterator] = function* () { yield "x"; yield "y"; yield "z"; };
check(run(a) === "xyz|0,x,y,z|xyz", "patched iterator " + run(a));
Array.prototype[Symbol.iterator] = oit;
for (i = 0; i < 2000; i++)
    check(run(a) === "123|0,1,2,3|123", "rewarm " + run(a));
