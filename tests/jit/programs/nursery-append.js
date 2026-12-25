function mk(i) { return { a: i, b: i + 1 }; }
function build(n) { var keep = mk(n), s = '', j = 0; while (j < n) s += String.fromCharCode(65 + j++ % 26); return keep.a === n ? s : ''; }
// young objects hold snapshots of the string while it grows: each must keep the text it was given
function snaps(n) { var s = '', j = 0, held = [], k, t = ''; while (j < n) { s += String.fromCharCode(97 + j++ % 26); if (j % 997 === 0) held.push({ v: s }); }
  for (k = 0; k < held.length; k++) t += held[k].v.length + ':' + held[k].v.charCodeAt(held[k].v.length - 1) + ' '; return t + s.length; }
function sum(s) { var t = 0, i; for (i = 0; i < s.length; i++) t = (t + s.charCodeAt(i)) | 0; return t; }
var out = [], k, r = 0;
for (k = 0; k < 40; k++) r = (r + sum(build(20000))) | 0;
out.push('total ' + r);
out.push('short ' + sum(build(10)) + ' empty ' + sum(build(0)));
for (k = 0; k < 3; k++) out.push('snaps ' + snaps(12000));
var text = out.join('\n'), hsh = 0;
for (k = 0; k < text.length; k++) hsh = (hsh * 31 + text.charCodeAt(k)) | 0;
globalThis.dump = text;
globalThis.result = hsh;
