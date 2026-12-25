function targetFn(a, b) { return (a * 3 + b + (this === null ? 0 : this.k)) | 0; }
function fwdCall(a, b) { return targetFn.call(this, a, b); }
function fwdApply() { return targetFn.apply(this, arguments); }
function k_forward_apply(n, o) {
  var self = o || { k: 5, fwdCall: fwdCall, fwdApply: fwdApply }, i, h = 0;
  for (i = 0; i < n; i++) {
    h = (h * 31 + self.fwdCall(i, 1) + self.fwdApply(i, 2)) | 0;

  }
  return h;
}
var r = [k_forward_apply(30000), k_forward_apply(30000)];

var text = r.map(String).join(','), hsh = 0, j;
for (j = 0; j < text.length; j++) hsh = (hsh * 31 + text.charCodeAt(j)) | 0;
globalThis.result = hsh;
print(text);
