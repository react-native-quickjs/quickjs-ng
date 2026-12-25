var TRAIN = true; 
var LONG = "a long constant string that does not fit the short string forms of the constant pool, repeated: " + "xyz".repeat(40);
function kind(v) { return v === "" ? 0 : v === "key" ? 1 : v == "n" ? 2 : v === LONG ? 3 : 4; }
function label(i) { return i % 5 === 0 ? "" : i % 5 === 1 ? "key" : i % 5 === 2 ? "n" : "other" + (i & 3); }
function tagOf(i) {
  var s = "", t = "";
  s = i & 1 ? "a long constant string that does not fit the short string forms of the constant pool, repeated: xyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyzxyz" : "";
  t = i & 2 ? "" : "key";
  return s.length + t.length + kind(label(i)) + (kind(s) === 3 ? 100 : 0);
}
function drive(n) { var i, h = 0; for (i = 0; i < n; i++) h = (h * 31 + tagOf(i)) | 0; return h; }
var out = ['train ' + drive(6000)];
if (!TRAIN) { out.push(drive(6000)); out.push(kind(5)); out.push(kind(null)); out.push(kind(undefined)); out.push(kind(0)); out.push(kind(LONG)); out.push(kind("n")); out.push(kind(new String("key"))); out.push(kind({ toString: function () { return "n"; } })); }
var text = out.join('\n'), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
