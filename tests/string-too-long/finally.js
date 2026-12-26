// The error of a string that gets too long runs the finally block that it passes.
function f(n) {
  try {
    if (n < 3000) return n;
    var s = "x".repeat(1 << 29);
    s = s + s + s + s;
  } finally {
    if (n >= 3000) print("finally ran");
  }
}
try {
  for (var i = 0; i < 3001; i++) f(i);
} catch (e) {
  print("then " + e.name);
}
