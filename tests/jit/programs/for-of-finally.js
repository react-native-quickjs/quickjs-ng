var out = [];
function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name + ':' + e.message; } }
function fa(a) { var s = ''; for (var x of a) { try { s += x; } finally { s += 'f'; } } return s; }
function fb(a) { var s = ''; for (var x of a) { try { if (x === 2) break; s += x; } finally { s += 'f'; } } return s; }
function fc(a) { var s = ''; for (var x of a) { try { if (x === 2) continue; s += x; } finally { s += 'f'; } } return s; }
function fd(a) { var s = ''; for (var x of a) { try { s += x; } catch (e) { s += 'c'; } } return s; }
function fe(a) { var s = ''; for (var x of a) { try { if (x === 2) throw 1; s += x; } catch (e) { s += 'c'; } finally { s += 'f'; } } return s; }
function ff(a) { for (var x of a) { try { if (x === 2) return 'r' + x; } finally { LOG.push(x); } } return 'end'; }
function fg(a) { var s = ''; for (var x of a) { for (var y of a) { try { s += x + '' + y; } finally { s += ','; } } } return s; }
function fh(a) { var s = ''; try { for (var x of a) { try { s += x; if (x === 2) throw new Error('t'); } finally { s += 'f'; } } } catch (e) { s += 'C'; } return s; }
var LOG = [], i, t = 0;
for (i = 0; i < 3000; i++) t = (t + fa([1, 2, 3]).length + fb([1, 2, 3]).length + fc([1, 2, 3]).length + fd([1, 2, 3]).length + fe([1, 2, 3]).length + ff([1, 2, 3]).length + fg([1, 2]).length + fh([1, 2, 3]).length) | 0;
out.push('train ' + t);
LOG = [];
out.push(show(function () { return fa([1, 2, 3]); }));
out.push(show(function () { return fb([1, 2, 3]); }));
out.push(show(function () { return fc([1, 2, 3]); }));
out.push(show(function () { return fd([1, 2, 3]); }));
out.push(show(function () { return fe([1, 2, 3]); }));
out.push(show(function () { return ff([1, 2, 3]) + ':' + LOG.join(); }));
out.push(show(function () { return fg([1, 2]); }));
out.push(show(function () { return fh([1, 2, 3]); }));
out.push(show(function () { return fa('abc') + fa(new Set([7, 8])); }));
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
