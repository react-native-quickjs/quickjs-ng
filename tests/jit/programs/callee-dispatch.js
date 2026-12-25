var Disp = null;
function mountF(x) { return x + 1; }
function updateF(x) { return x * 2; }
function mountG(x) { return x - 3; }
function updateG(x) { return x ^ 5; }
function otherF(x) { return x + 100; }
var OnMount = { f: mountF, g: mountG };
var OnUpdate = { f: updateF, g: updateG };
var Third = { f: otherF, g: updateG };
function k_callee_dispatch(n, mode) {
  var i, h = 0;
  for (i = 0; i < n; i++) {
    Disp = (i & 1) === 0 ? OnMount : OnUpdate;
    
    h = (h + Disp.f(i) + Disp.g(i)) | 0;
  }
  return h;
}
var r = [k_callee_dispatch(30000, 0), k_callee_dispatch(30000, 0)];

var text = r.map(String).join(','), hsh = 0, j;
for (j = 0; j < text.length; j++) hsh = (hsh * 31 + text.charCodeAt(j)) | 0;
globalThis.result = hsh;
print(text);
