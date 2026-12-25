var TRAIN = true; 
function words(s) { var bin = Array(), i; for (i = 0; i < s.length * 8; i += 8) bin[i >> 5] |= (s.charCodeAt(i / 8) & 255) << (i % 32); return bin; }
function sparse(n) { var a = [], i; for (i = 0; i < n; i++) if (i % 5 !== 3) a[i] = i * 3; return a; }
function sum(a, n) { var s = 0, i, x; for (i = 0; i < n; i++) { x = a[i]; s = (s * 31 + (x === undefined ? 7 : x)) | 0; } return s; }
function bits(a, n) { var s = 0, i; for (i = 0; i < n; i++) s = (s << 1 ^ a[i] & 0xffff) | 0; return s; }
function bump(a, n) { var i; for (i = 0; i < n; i++) if (i % 5 !== 3 || (i & 7) === 0) a[i] = a[i] + 1; return a; }
function put(a, n, v) { var i; for (i = 0; i < n; i++) a[i] = v; return a; }
function small(k) { var a = new Array(4), b = new Array(4), i; for (i = 0; i < 4; i++) { a[i] = k + i; b[i] = a[i] << 1; } return a[0] ^ b[3] ^ a.length ^ b[1]; }
function code(s, i) { return s.charCodeAt(i) + s.length; }
function loop(n) {
  var h = 0, i, a, s = '';
  for (i = 0; i < 300; i++) s += 'part ' + i + ',';
  for (i = 0; i < n; i++) {
    a = sparse(24 + (i & 3));
    h = (h * 31 + sum(a, 26)) | 0; h = (h * 31 + bits(a, 26)) | 0; bump(a, 24); h = (h * 31 + sum(a, 24) + a.length) | 0;
    put(a, 9, i); h = (h * 31 + sum(a, 24) + small(i)) | 0; h = (h * 31 + sum(words('some text ' + i), 4)) | 0; h = (h * 31 + code(s, i % 900)) | 0;
  }
  return h;
}
var out = ['train ' + loop(1500)];
if (!TRAIN) {
  out.push(loop(500));
  var log = 0, P = Array.prototype;
  Object.defineProperty(P, 3, { get: function () { log++; return 1000; }, set: function (v) { log += 100; }, configurable: true });
  P[8] = 77;
  out.push(sum(sparse(26), 26), bits(sparse(26), 26), sum(bump(sparse(26), 26), 26), sum(put(sparse(26), 9, 5), 26), log);
  out.push(loop(20), log); delete P[3]; delete P[8]; out.push(loop(20));
  var fz = Object.freeze(sparse(12)); put(fz, 9, 1); out.push(sum(fz, 12), Object.keys(sparse(12)).join());
  var old = String.prototype.charCodeAt; String.prototype.charCodeAt = function (i) { return old.call(this, i) + 1; }; out.push(loop(20));
  String.prototype.charCodeAt = old; out.push(loop(20));
  delete String.prototype.charCodeAt; try { loop(1); } catch (e) { out.push(e.name); } String.prototype.charCodeAt = old;
}
globalThis.result = out.join(' / ');
