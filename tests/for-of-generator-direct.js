// for-of over a generator takes the generator as its own iterator and the original next with no lookup, when nothing is defined on
// the generator object or its function's prototype and %GeneratorPrototype% and %IteratorPrototype% hold the originals. Every
// change below must take effect at once in a loop that ran (warm) before it, and the original behaviour must come back.

function check(cond, what) {
    if (!cond)
        throw new Error("for-of-generator-direct: " + what);
}
function* g3(n) { yield n; yield n + 1; yield n + 2; }
function sum(it) { var s = 0; for (var x of it) s += x; return s; }
function firstOnly(it) { for (var x of it) return x; }
function warm() { for (var i = 0; i < 2000; i++) check(sum(g3(1)) === 6, "warm"); }
warm();

var GP = Object.getPrototypeOf(g3.prototype), IP = Object.getPrototypeOf(GP);
var origNext = GP.next, origReturn = GP.return, origIter = IP[Symbol.iterator];

var own = g3(1);
own.next = function () { return { done: true, value: undefined }; };
check(sum(own) === 0, "own next on the generator");
warm();

g3.prototype.next = function () { return { done: true, value: undefined }; };
check(sum(g3(1)) === 0, "next on the function's prototype");
delete g3.prototype.next;
check(sum(g3(1)) === 6, "after delete (a deleted entry is still counted by the shape)");
warm();

g3.prototype[Symbol.iterator] = function () { return [7][Symbol.iterator](); };
check(sum(g3(1)) === 7, "Symbol.iterator on the function's prototype");
delete g3.prototype[Symbol.iterator];
warm();

GP.next = function () { return { done: true, value: undefined }; };
check(sum(g3(1)) === 0, "replaced GeneratorPrototype.next");
GP.next = origNext;
warm();

IP[Symbol.iterator] = function () { return [9, 9][Symbol.iterator](); };
check(sum(g3(1)) === 18, "replaced IteratorPrototype[Symbol.iterator]");
IP[Symbol.iterator] = origIter;
warm();

GP[Symbol.iterator] = function () { return [4][Symbol.iterator](); };
check(sum(g3(1)) === 4, "Symbol.iterator on GeneratorPrototype");
delete GP[Symbol.iterator];
warm();

var returned = 0;
GP.return = function (v) { returned++; return origReturn.call(this, v); };
check(firstOnly(g3(5)) === 5 && returned === 1, "an early exit calls the replaced return");
GP.return = origReturn;

var it = g3(1);
check(it.next().value === 1 && sum(it) === 5, "a generator already started continues");
check(sum(it) === 0, "a finished generator yields nothing");

function* inner() { yield* g3(10); }
check(sum(inner()) === 33, "yield* through a generator");
