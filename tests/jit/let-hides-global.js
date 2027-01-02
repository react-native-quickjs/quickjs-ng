// The first `let` of a script hides a global of that name. It is the first property of the object with the variables of scripts, so its place and the
// object may have one address: code that is saved has to tell them apart.
globalThis.parts = function () { return 1; };
function hid(n) { var s = 0; for (var i = 0; i < n; i++) s += parts(); return s; }
console.log(hid(4000), hid(4000));
if (typeof std !== "undefined" && std.evalScript) std.evalScript("let parts = function () { return 3; }, other = { a: 5 }"); else (0, eval)("var parts = function () { return 3; }, other = { a: 5 }");
function both(n) { var s = 0; for (var i = 0; i < n; i++) s += parts() + other.a; return s; }
console.log(hid(4000), hid(4000), both(4000), both(4000));
