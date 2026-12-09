// A string that is an atom's own text (a key Object.keys or for-in hands out) is turned back into that atom directly by
// hasOwnProperty, `in`, delete and Reflect. The answer must equal the one for an equal string built at run time, and a key that
// reads as an array index must still reach the element.

function check(cond, what) {
    if (!cond)
        throw new Error("property-key-atom-string: " + what);
}

var o = { alpha: 1, beta: undefined, 10: "ten" };
var keys = Object.keys(o);
check(keys.join() === "10,alpha,beta", "keys " + keys.join());
for (var i = 0; i < keys.length; i++) {
    var k = keys[i], built = k.split("").join("");
    check(Object.prototype.hasOwnProperty.call(o, k) === Object.prototype.hasOwnProperty.call(o, built), "hasOwn " + k);
    check((k in o) === (built in o), "in " + k);
    check(Reflect.has(o, k) && Reflect.getOwnPropertyDescriptor(o, k).value === o[built], "reflect " + k);
}
var arr = ["x", "y"];
for (var key in arr)
    check(Object.prototype.hasOwnProperty.call(arr, key) && arr[key] === (key === "0" ? "x" : "y"), "array index key " + key);
var d = { gone: 1, kept: 2 };
for (var kk in d)
    if (kk === "gone") delete d[kk];
check(Object.keys(d).join() === "kept", "delete through a key string");
check(!Object.prototype.hasOwnProperty.call({}, Object.keys(o)[1]), "absent key");
