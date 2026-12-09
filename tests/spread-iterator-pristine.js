// Spread and for-of read a plain array directly while Array.prototype[Symbol.iterator] and %ArrayIteratorPrototype%.next are the
// originals; the answer is kept until a prototype changes. Each change below must take effect at once, in code that ran (and was
// warmed) before it, and the original behaviour must come back when the original is put back.

function check(cond, what) {
    if (!cond)
        throw new Error("spread-iterator-pristine: " + what);
}
function sum3(a, b, c) { return a + b + c; }
function spreadCall(a) { return sum3(...a); }
function spreadArray(a, b) { return [...a, ...b]; }
function forOf(a) { var s = 0; for (var x of a) s += x; return s; }
function warm() {
    for (var i = 0; i < 2000; i++) {
        check(spreadCall([1, 2, 3]) === 6, "warm call");
        check(spreadArray([1], [2, 3]).join() === "1,2,3", "warm array");
        check(forOf([1, 2, 3]) === 6, "warm for-of");
    }
}
warm();

var ArrayIteratorPrototype = Object.getPrototypeOf([][Symbol.iterator]());
var origIter = Array.prototype[Symbol.iterator], origNext = ArrayIteratorPrototype.next;

Array.prototype[Symbol.iterator] = function* () { yield 10; yield 20; yield 30; };
check(spreadCall([1, 2, 3]) === 60, "replaced iterator, call");
check(spreadArray([1], [2]).join() === "10,20,30,10,20,30", "replaced iterator, array");
check(forOf([1]) === 60, "replaced iterator, for-of");
Array.prototype[Symbol.iterator] = origIter;
warm();

ArrayIteratorPrototype.next = function () {
    this.n = (this.n || 0) + 1;
    return this.n > 2 ? { done: true, value: undefined } : { done: false, value: 5 };
};
check(spreadCall([1, 2, 3]) !== 6 && spreadArray([1, 2, 3], []).join() === "5,5,5,5", "replaced next (the empty array too)");
ArrayIteratorPrototype.next = origNext;
warm();

delete Array.prototype[Symbol.iterator];
var threw = false;
try { spreadCall([1, 2, 3]); } catch (e) { threw = e instanceof TypeError; }
check(threw, "deleted iterator throws");
Object.defineProperty(Array.prototype, Symbol.iterator, { value: origIter, writable: true, configurable: true });
warm();

var calls = 0;
Object.defineProperty(Array.prototype, Symbol.iterator, {
    get: function () { calls++; return origIter; }, configurable: true
});
check(spreadCall([1, 2, 3]) === 6 && calls === 1, "an accessor iterator runs");
Object.defineProperty(Array.prototype, Symbol.iterator, { value: origIter, writable: true, configurable: true });
warm();

var own = [1, 2, 3];
own[Symbol.iterator] = function* () { yield 7; };
check(spreadArray(own, [1]).join() === "7,1", "an array with its own iterator");

var merged = spreadArray([1, 2, 3, 4, 5], [6, 7, 8, 9, 10, 11]);
check(merged.length === 11 && merged[10] === 11, "a merge past the first room");
merged.push(12);
check(merged.length === 12 && merged.join() === "1,2,3,4,5,6,7,8,9,10,11,12", "push after a merge");

// the same replacement made by a store the field cache has seen many times
function setNext(proto, f) { proto.next = f; }
for (var w = 0; w < 2000; w++) setNext(ArrayIteratorPrototype, origNext);
warm();
setNext(ArrayIteratorPrototype, function () { return { done: true, value: undefined }; });
check(spreadArray([1, 2], [3]).length === 0 && forOf([1, 2]) === 0, "next replaced by a cached store");
setNext(ArrayIteratorPrototype, origNext);
warm();
function setIter(proto, f) { proto[Symbol.iterator] = f; }
for (w = 0; w < 2000; w++) setIter(Array.prototype, origIter);
setIter(Array.prototype, function* () { yield 1; });
check(spreadArray([5, 6], [7]).join() === "1,1", "iterator replaced by a cached store");
setIter(Array.prototype, origIter);
warm();
