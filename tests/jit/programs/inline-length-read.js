function last(stack) { return stack[stack.length - 1]; }
function f(stack, node) {
  var r = 0;
  var lic = last(stack);
  if (stack.length > 0 && lic.t && lic.t[0] >= node) r = 1;
  return r;
}
var h = 0, k, errk = -1, msg = "";
for (k = 0; k < 3000; k++) {
  try {
    var st = (k % 3) ? [{ t: [k] }] : [];
    h = (h * 31 + f(st, k % 5)) | 0;
  } catch (e) { errk = k; msg = String(e); break; }
}
globalThis.result = errk < 0 ? 0 : errk * 1000 + msg.length;
