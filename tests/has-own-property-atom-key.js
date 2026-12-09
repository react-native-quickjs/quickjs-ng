// hasOwnProperty with an ordinary object and a key that is an atom's own string reads the object's shape directly. Its answer must
// equal Object.getOwnPropertyDescriptor's for data, accessor, non-enumerable, deleted, inherited and absent keys, on frozen and
// non-extensible objects, and the exotic objects (arrays, strings, proxies, arguments) keep the general path.

function check(cond, what) {
    if (!cond)
        throw new Error("has-own-property-atom-key: " + what);
}
var hasOwn = Object.prototype.hasOwnProperty;
function agree(o, k, what) {
    var want = Object.getOwnPropertyDescriptor(o, k) !== undefined;
    check(hasOwn.call(o, k) === want, what + " " + k);
    check(o.hasOwnProperty === hasOwn ? o.hasOwnProperty(k) === want : true, what + " method " + k);
}

var proto = { inherited: 1 };
var o = Object.create(proto);
o.data = 1;
o.gone = 2;
Object.defineProperty(o, "hidden", { value: 3, enumerable: false });
Object.defineProperty(o, "acc", { get: function () { return 4; }, enumerable: true });
delete o.gone;
var keys = ["data", "gone", "hidden", "acc", "inherited", "absent", "length"];
for (var r = 0; r < 3; r++) {
    for (var i = 0; i < keys.length; i++) agree(o, keys[i], "plain");
    for (var k in proto) agree(o, k, "for-in key of the prototype");
    for (var k2 in o) agree(o, k2, "for-in key");
}
var f = Object.freeze({ a: 1 });
agree(f, "a", "frozen");
agree(f, "b", "frozen");
var ne = Object.preventExtensions({ a: 1 });
agree(ne, "a", "non-extensible");
var arr = [1, 2];
agree(arr, "length", "array");
agree(arr, "0", "array");
agree(new String("ab"), "length", "string object");
check(hasOwn.call(new Proxy({}, { getOwnPropertyDescriptor: function () { return { value: 1, configurable: true }; } }), "x"),
      "proxy trap");
(function () { agree(arguments, "length", "arguments"); agree(arguments, "callee", "arguments"); })(1);
check(hasOwn.call("abc", "length") && !hasOwn.call("abc", "foo"), "primitive receiver");
var threw = false;
try { hasOwn.call(null, "x"); } catch (e) { threw = e instanceof TypeError; }
check(threw, "null receiver throws");
