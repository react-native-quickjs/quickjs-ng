function isLetOrConst(kind) { return kind === "let" || kind === "const"; }
function isNotVar(kind) { return kind !== "var"; }
function hot(n) { var s = 0; for (var i = 0; i < n; i++) s += i & 3; return s; }
var kinds = ["let", "var", "const", "le" + "t", 3, null], c = 0, d = 0;
for (var i = 0; i < kinds.length; i++) { if (isLetOrConst(kinds[i])) c++; if (isNotVar(kinds[i])) d++; }
print(c, d, hot(300000));
