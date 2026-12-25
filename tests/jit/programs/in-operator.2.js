var TRAIN = true; 
var NL = String.fromCharCode(10);
function kIn(n, o, keys) {
  var i, h = 0;
  for (i = 0; i < n; i++) h = (h * 31 + (keys[i % keys.length] in o ? 1 : 0)) | 0;
  return h;
}
function kInV(n, o, keys) {
  var i, h = 0, r;
  for (i = 0; i < n; i++) { r = keys[i % keys.length] in o; h = (h * 31 + (r ? 3 : 5)) | 0; if (r === true) h ^= i; }
  return h;
}
function mk() { return { a: 1, b: 2, c: 3, 1: 4, 2: 5 }; }
var keys = ["a", "b", "c", 1, 2, "d", 7, "zz"];
var out = ['train ' + kIn(6000, mk(), keys) + ' ' + kInV(6000, mk(), keys)];
if (!TRAIN) {
  out.push(kIn(6000, mk(), keys), kInV(6000, mk(), keys));
  out.push(kInV(6000, [1, 2], [0, 1, 2, "length"]));
  /* a prototype chain, a getter, an array, a function, a Proxy, a string key built at run time, a negative and a fractional key, a symbol */
  var proto = { p: 1, 3: 3 }, ch = Object.create(proto); ch.own = 1;
  out.push(kIn(6000, ch, ["p", "own", 3, "q", 0, "toString", "hasOwnProperty"]));
  out.push(kIn(6000, { get a() { return 1; } }, ["a", "b"]));
  out.push(kIn(6000, [1, 2, 3], [0, 2, 3, "length", "1", "x", -1]));
  out.push(kIn(3000, function () {}, ["name", "length", "prototype", "call", 1]));
  out.push(kIn(6000, new Proxy({ a: 1 }, { has: function (t, k) { return k === "b"; } }), ["a", "b"]));
  out.push(kIn(6000, mk(), ["a" + "b", "c".repeat(1), 1.5, -1, 4294967296, "1", "01", Symbol.iterator]));
  var s = Symbol("s"), os = { a: 1 }; os[s] = 1;
  out.push(kIn(6000, os, [s, "a", Symbol("t")]));
  var t = ''; try { kIn(10, 5, ["a"]); } catch (e) { t = e.name; }
  out.push(t);
  t = ''; try { kIn(10, null, ["a"]); } catch (e) { t = e.name; }
  out.push(t);
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
