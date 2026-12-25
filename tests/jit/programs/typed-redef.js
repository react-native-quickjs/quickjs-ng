var wipRoot = 0, wipLanes = 0, wipPhase = 0, ctxDepth = 0, renderStart = 0, didSchedule = 0, rootExit = 0, pendingCount = 0;
function ms5(x) { return wipRoot + x + ctxDepth; }
function ms4(x) { ctxDepth++; var r = ms5(x) + renderStart; ctxDepth--; return r; }
function ms3(x) { if (wipPhase === 2) didSchedule = (didSchedule + 1) | 0; return ms4(x) + wipLanes; }
function ms2(x) { var prev = rootExit; rootExit = x & 3; var r = ms3(x) ^ rootExit; rootExit = prev; return r; }
function ms1(x) { pendingCount = (pendingCount + 1) | 0; return ms2(x) + pendingCount; }
function k_var_module_state(n) {
  var i, h = 0;
  wipRoot = 7; wipLanes = 3; wipPhase = 0; ctxDepth = 0; renderStart = 11; didSchedule = 0; rootExit = 0; pendingCount = 0;
  for (i = 0; i < n; i++) {
    wipPhase = i & 3;
    h = (h * 31 + ms1(i & 255)) | 0;
  }
  return (h + didSchedule + pendingCount) | 0;
}
var r = [k_var_module_state(30000), k_var_module_state(30000), k_var_module_state(5)];
var text = r.map(String).join(','), hsh = 0, j;
for (j = 0; j < text.length; j++) hsh = (hsh * 31 + text.charCodeAt(j)) | 0;
globalThis.result = hsh;
print(text);
