var words = ['div','span','class','href','style','id','onclick','data-x'];
var built = []; for (var q = 0; q < 8; q++) built.push(('x' + words[q]).slice(1));
function cmp(a, b) { var h = 0; if (a === b) h += 3; if (a !== b) h += 1; if (b == 'class') h ^= 5; if (a !== 'div' && a !== 'span') h += 2; return h; }
function eqv(a, b) { var e1 = a == b, e2 = a === b, e3 = a != b, e4 = a !== b; return (e1 | 0) + (e2 | 0) * 2 + (e3 | 0) * 4 + (e4 | 0) * 8; }
function loopE(n, arr) { var h = 0, k; for (k = 0; k < n; k++) h = (h + eqv(arr[k & 7], arr[(k >> 1) & 7]) * (k & 3)) | 0; return h; }
var TRAIN = false;
var out = [], t = 0, i;
function loop(n, mode) { var ws = ["div", "span", "class", "href", "style", "id", "onclick", "data-x"], bs = [], h = 0, a, b, k;
  for (k = 0; k < 8; k++) bs.push(("x" + ws[k]).slice(1));
  if (mode == 1) { bs[2] = "cl"; bs[2] += "ass"; ws[3] = "hr"; ws[3] += "ef"; }
  if (mode == 2) { bs[2] = "cl\u0101ss"; ws[5] = "\u0101"; }
  if (mode == 3) { bs[5] = 5; bs[6] = null; ws[1] = undefined; }
  if (mode == 4) { bs[3] = { toString() { return "href"; } }; }
  for (k = 0; k < n; k++) { a = ws[k & 7]; b = bs[(k >> 1) & 7]; if (a === b) h = (h + 3) | 0; if (a !== b) h = (h + 1) | 0; if (b == "class") h = (h ^ 5) | 0; if (a !== "div" && a !== "span") h = (h + 2) | 0; } return h; }
for (i = 0; i < 40; i++) t = (t + loop(2000, 0) + cmp(words[i & 7], built[(i >> 1) & 7])) | 0;
for (i = 0; i < 400; i++) t = (t + loopE(200, [1, 2, 3, 3, 1, 5, 6, 7]) + loopE(200, ['a', 'ab', 'a', 'b', 'ab', 'x', 'y', 'z'])) | 0;
out.push('train ' + t);
if (!TRAIN) {
  function tr(a, b) { try { return String(cmp(a, b)); } catch (e) { return e.constructor.name; } }
  var rope = 'cl'; rope += 'ass'; var rope2 = 'sp'; rope2 += 'an';
  out.push(tr(rope, 'class') + tr('class', rope) + tr(rope2, rope) + tr(rope, rope));
  out.push(tr('cl\u0101ss', 'class') + tr('class', 'cl\u0101ss') + tr('\u0101', '\u0101') + tr('\u0101b', '\u0101c'));
  out.push(tr('', '') + tr('', 'a') + tr('a', 'a') + tr('ab', 'ac') + tr('abcdefghijklmnopq', 'abcdefghijklmnopq') + tr('abcdefghijklmnopq', 'abcdefghijklmnopr'));
  out.push(tr(1, 'class') + tr('class', 1) + tr(null, 'div') + tr(undefined, 'class') + tr({}, 'class') + tr('div', {toString() { return 'div'; }}) + tr(true, 'span') + tr(Symbol.iterator, 'x'));
  out.push(tr(new String('div'), 'div') + tr('class', new String('class')) + tr(10n, 'class'));
  out.push(loop(64, 1) + ' ' + loop(64, 2) + ' ' + loop(64, 3) + ' ' + loop(64, 4) + ' ' + loop(64, 0));
  for (i = 0; i < 8; i++) out.push(tr(words[i], built[(i + 3) & 7]));
  var mixes = [1, 1.5, NaN, 0, -0, '1', 'a', 'a' + 'b', 'ab', '', true, false, null, undefined, {}, [], Symbol.iterator, 10n, new String('ab'), { valueOf() { return 1; } }];
  var rs = [];
  for (i = 0; i < mixes.length; i++) for (var j = 0; j < mixes.length; j++) { try { rs.push(eqv(mixes[i], mixes[j])); } catch (e) { rs.push('E'); } }
  out.push(rs.join(''));
  for (i = 0; i < mixes.length - 7; i++) { try { out.push(loopE(64, mixes.slice(i, i + 8))); } catch (e) { out.push('E'); } }
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
