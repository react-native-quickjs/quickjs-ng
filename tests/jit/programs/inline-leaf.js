function Task(pri) { this.pri = pri; this.held = false; this.count = 0; }
Task.prototype.isHeld = function () { return this.held; };
Task.prototype.priority = function () { return this.pri; };
Task.prototype.bump = function () { this.count++; };
function step(list, n) {
  var s = 0;
  for (var i = 0; i < n; i++) {
    var t = list[i & 7];
    if (!t.isHeld()) { s += t.priority(); t.bump(); }
    if ((i & 15) == 0) t.held = !t.held;
  }
  return s;
}
var list = [];
for (var k = 0; k < 8; k++) list.push(new Task(k + 1));
var total = 0;
for (var r = 0; r < 400; r++) total += step(list, 2000);
print(total, list.map(function (t) { return t.count; }).join());
