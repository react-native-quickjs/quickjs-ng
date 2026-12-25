function f(n, o) {
  var stack = [o, '+', o];
  var acc = 0;
  for (var i = 0; i < 6; i++) {
    var a = stack.pop();
    var b = stack.pop();
    var c = stack.pop();
    acc += b.length;
    stack.push(c);
    stack.push(b);
    stack.push(a);
  }
  return acc + stack.length;
}
var h = 0, o = { z: 1 };
for (var k = 0; k < 200000; k++) h = (h * 31 + f(k & 63, o)) | 0;
globalThis.result = h;
