// A binding pattern of plain names (`var [a, b] = arr`) reads a plain array directly only while no `return` exists on the array
// iterator's prototype chain: the iterator is closed after the pattern's last name unless it reported done, which an array iterator
// does only at the step after its last element. A `return` added later, to any object of the chain, must be called at once, also in
// code that ran (and was warmed) before it; removing it restores the direct read.

function check(cond, what) {
    if (!cond)
        throw new Error("destructure-iterator-return: " + what);
}
function one(arr) { var [x] = arr; return x; }
function two(arr) { let [x, y] = arr; return x + y; }
function three(arr) { const [x, y, z] = arr; return [x, y, z].join(); }
function warm() {
    for (var i = 0; i < 2000; i++) {
        check(one([i, 2]) === i, "warm one");
        check(two([1, 2, 3]) === 3, "warm two");
        check(three([1]) === "1,,", "warm three");
    }
}
warm();

var ArrayIteratorPrototype = Object.getPrototypeOf([][Symbol.iterator]());
var IteratorPrototype = Object.getPrototypeOf(ArrayIteratorPrototype);
var closed = [];

function addReturn(target, tag) {
    target.return = function () { closed.push(tag); return {}; };
}

addReturn(ArrayIteratorPrototype, "ai");
closed = [];
check(one([1, 2]) === 1, "one, longer array");
check(two([1, 2]) === 3, "two, exact array");
check(two([1, 2, 3]) === 3, "two, longer array");
check(three([1, 2]) === "1,2,", "three, shorter array");
var [g] = [7, 8];
check(g === 7, "top level");
// the iterator is not done after the pattern's last name, so every pattern above is closed except the shorter array's
check(closed.join() === "ai,ai,ai,ai", "closed by ArrayIteratorPrototype.return: " + closed.join());
delete ArrayIteratorPrototype.return;
closed = [];
warm();
check(closed.length === 0, "removed return");

addReturn(IteratorPrototype, "ip");
closed = [];
check(one([5, 6]) === 5, "one, return on %IteratorPrototype%");
check(closed.join() === "ip", "closed by %IteratorPrototype%.return: " + closed.join());
delete IteratorPrototype.return;
closed = [];
warm();
check(closed.length === 0, "removed %IteratorPrototype%.return");

addReturn(Object.prototype, "op");
closed = [];
check(two([1, 2, 3]) === 3, "two, return on Object.prototype");
check(closed.join() === "op", "closed by Object.prototype.return: " + closed.join());
delete Object.prototype.return;
closed = [];
warm();
check(closed.length === 0, "removed Object.prototype.return");
