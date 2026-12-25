function cold(x) { return x * 7 + 1; }
function run(flag, n) {
  var s = 0;
  for (var i = 0; i < n; i++) {
    s = (s + i) | 0;
    if (flag) s = (s + cold(i)) | 0;
  }
  return s;
}
print("cold", run(1, 20000));
