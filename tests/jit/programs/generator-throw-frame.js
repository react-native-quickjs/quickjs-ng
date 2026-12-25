var TRAIN = false;
var NL = String.fromCharCode(10);
function* badParam(a, { c } = { c: 7 }) { yield a + c; }
function* lateThrow(n) { yield n; if (n > 1) throw new Error("late" + n); yield n + 1; }
function* finallyThrow(n) { try { yield n; throw new Error("f" + n); } finally { LOG.push("fin" + n); } }
var LOG = [];
function run(n) {
  var h = 0, i, x, it, caught = 0;
  for (i = 0; i < n; i++) {
    try { for (x of badParam(i & 3, (i & 1) ? null : undefined)) h = (h * 31 + x) | 0; } catch (e) { caught++; }
    try { for (x of lateThrow(i & 3)) h = (h * 31 + x) | 0; } catch (e) { caught += 2; }
    try { for (x of finallyThrow(i & 3)) h = (h * 31 + x) | 0; } catch (e) { caught += 3; }
  }
  return h + ' ' + caught + ' ' + LOG.length;
}
var out = ['train ' + run(3000)];
if (!TRAIN) {
  out.push(run(3000));
  var g = lateThrow(5); var a = g.next(); var m = ''; try { g.next(); } catch (e) { m = e.message; } out.push(JSON.stringify([a, m, g.next()]));
  try { badParam(1, null).next(); } catch (e) { m = e.name; } out.push(m);
  out.push(LOG.length);
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
