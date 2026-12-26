// `in` and hasOwnProperty with names that were put together, indexes as texts, and names nobody has used before.
function eq(a, b, m) { if (a !== b) throw new Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }
function has(k, o) { return k in o; }
function own(o, k) { return o.hasOwnProperty(k); }
function own2(o, k) { return Object.hasOwn(o, k); }
function made(s) { return [...s].join(""); }
var proto = { inherited: 1, 7: "seven" }, o = Object.create(proto), a = [1, , 3], big = "a longer name, that is not short", k, i;
o.first = 1; o[big] = 2; o[3] = 3; o["4294967294"] = 4; o["4294967295"] = 5; o["01"] = 6; o["\u20ac uro"] = 7; o[""] = 8; o["-1"] = 9;
var names = ["first", big, "3", "4294967294", "4294967295", "01", "\u20ac uro", "", "-1", "inherited", "7", "nothing", "1", "3.0", "00", "2147483647", "2147483648", "toString", "length"];
var ownO = [1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0], inO = [1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 0];
var ta = new Uint8Array(4), str = new String("abcd"), args = (function () { return arguments; })(1, 2);
for (k = 0; k < 400; k++) {
    for (i = 0; i < names.length; i++) {
        var n = made(names[i]);
        eq(own(o, n), !!ownO[i], "own " + n); eq(own2(o, n), !!ownO[i], "hasOwn " + n); eq(has(n, o), !!inO[i], "in " + n);
        eq(own(a, n), n === "length", "own of an array " + n); eq(has(n, a), n === "length" || n === "toString", "in an array " + n);
    }
    eq(own(a, "0") && own(a, 2) && !own(a, 1) && !own(a, "1") && own(a, "2") && !own(a, 3), true, "indexes of an array");
    eq(has("0", a) && has(2, a) && !has(1, a) && !has("1", a) && !has("3", a), true, "indexes in an array");
    eq(has("3", ta) && !has("4", ta) && has("3", str) && !has("4", str) && has("1", args) && !has("2", args), true, "others");
    eq(own(ta, "3") && !own(ta, "4") && own(str, "3") && !own(str, "4") && own(args, "1") && !own(args, "2"), true, "own of others");
    eq(has("never used " + k, o), false, "new name"); eq(own(o, "never used either " + k), false, "new name, own");
}
Array.prototype[1] = "hole";
for (k = 0; k < 100; k++) { eq(has("1", a), true, "behind a hole"); eq(own(a, "1"), false, "not its own"); }
delete Array.prototype[1];
var asked = [], px = new Proxy({}, { has: function (t, n) { asked.push(n); return n === "yes"; }, getOwnPropertyDescriptor: function () { asked.push("own"); } });
var under = Object.create(px);
for (k = 0; k < 100; k++) { eq(has(made("yes"), px), true, "proxy"); eq(has(made("no such"), under), false, "proxy under it"); eq(own(px, made("yes")), false, "own of a proxy"); }
eq(asked.length, 300, "the proxy was asked"); eq(asked[1], "no such", "the name it was asked");
function throws(f) { try { f(); } catch (e) { return e instanceof TypeError; } return false; }
eq(throws(function () { return has(made("a"), 1); }), true, "in a number"); eq(own(5, made("a")), false, "own of a number"); eq(throws(function () { own2(null, made("a")); }), true, "own of null");
