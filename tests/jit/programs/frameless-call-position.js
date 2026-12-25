function viaArgs() { return arguments[0].f(); }
function col(st) { var m = /viaArgs \(.*?:(\d+):(\d+)\)/.exec(st); return m ? m[1] + ':' + m[2] : 'none'; }
function stk(f) { try { f(); } catch (e) { return e.stack; } return ''; }
var log = [];
for (var i = 0; i < 1500; i++) {
  try { viaArgs({ f: function () { return null.x; } }); } catch (e) { if (i == 0 || i == 1499) log.push(col(e.stack)); }
}
log.push(col(stk(function () { return viaArgs({ f: function () { return null.x; } }); })));
globalThis.result = (log[0] !== 'none' && log[0] === log[1] && log[1] === log[2]) ? 1501 : 0;
