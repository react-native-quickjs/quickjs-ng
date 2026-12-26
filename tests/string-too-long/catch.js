// A string that gets too long throws a RangeError, which is caught like any other, also by a function that ran often before.
function f(n) {
  try {
    if (n < 3000) throw new Error("plain");
    var s = "x".repeat(1 << 29);
    s = s + s + s + s;
    return "no error";
  } catch (e) {
    return "caught " + (e && e.name);
  }
}
var r = "";
for (var i = 0; i < 3001; i++) r = f(i);
print("reached the end: " + r);
