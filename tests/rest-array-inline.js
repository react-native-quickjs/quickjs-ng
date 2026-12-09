// A short rest parameter (and every other short list js_create_array makes) is built with its elements in the array's own block.
// The array must behave as any other: grow past the inline room by push and by index, shrink, sort, hold holes, take a property.

function check(cond, what) {
    if (!cond)
        throw new Error("rest-array-inline: " + what);
}
function rest(...r) { return r; }
function restAfter(a, b, ...r) { return r; }

for (var n = 0; n <= 20; n++) {
    var args = [];
    for (var i = 0; i < n; i++) args.push(i * 2);
    var r = rest.apply(null, args);
    check(Array.isArray(r) && r.length === n && r.join() === args.join(), "rest of " + n);
    r.push(100, 101);
    for (i = 0; i < 20; i++) r.push(i);
    check(r.length === n + 22 && r[n] === 100 && r[n + 21] === 19, "push past the inline room " + n);
    r[r.length + 3] = "far";
    check(r.length === n + 26 && !(n + 23 in r), "a hole after an index store " + n);
    r.length = 1;
    check(r.length === 1 && (n === 0 ? r[0] === 100 : r[0] === 0), "shrunk " + n);
    var q = restAfter.apply(null, args);
    check(q.length === Math.max(0, n - 2) && q.join() === args.slice(2).join(), "rest after two " + n);
}
var s = rest(3, 1, 2, "x", { v: 1 });
s.sort(function (a, b) { return String(a) < String(b) ? -1 : 1; });
check(s[0] === 1 && s[4] === "x", "sorted");
s.extra = 5;
check(s.extra === 5 && Object.keys(s).join() === "0,1,2,3,4,extra", "a named property");
var o = {};
var held = rest(o, o);
check(held[0] === o && held[1] === o, "objects kept");
check(rest(1.5, -0)[1] === 0 && 1 / rest(1.5, -0)[1] === -Infinity, "minus zero kept");
var many = rest.apply(null, new Array(40).fill(7));
check(many.length === 40 && many[39] === 7, "a long rest list");
