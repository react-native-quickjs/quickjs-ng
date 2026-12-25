var TRAIN = true; 
function Box(v) { this.v = v; }
Box.prototype.read = function () { return this.v; };
function run(n, b) { var s = 0, i; for (i = 0; i < n; i++) { s = b.read(); s = b.read(); } return s; }
var out = [], i, t = 0;
function drive(f, a, b, c, d) { var r = 0, i; for (i = 0; i < 5; i++) r = f(a, b, c, d); return r; }
t = drive(run, 500000, new Box(3));
out.push('train ' + t);
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name; } }
  out.push(show(function () { return run(10, new Box(5)); }));
  out.push(show(function () { var b = new Box(6); b.extra = 1; return run(10, b); }));
  out.push(show(function () { var b = new Box(2); Object.defineProperty(b, 'v', { get: function () { return 11; } }); return run(10, b); }));
  out.push(show(function () { var b = new Box(2); b.v = 'x'; return run(10, b); }));
  out.push(show(function () { return run(0, new Box(1)); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
