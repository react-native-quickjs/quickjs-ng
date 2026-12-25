function hashOf(key) {
  switch (typeof key) {
  case "undefined":
    return 0;
  case "object":
    if (!key)
      return 0;
  case "function":
    return key.hashCode();
  case "boolean":
    return key | 0;
  case "number":
    if ((key | 0) == key)
      return key;
    key = "" + key;
  case "string":
    var h = 0;
    for (var i = 0; i < key.length; i++)
      h = (((31 * h) | 0) + key.charCodeAt(i)) | 0;
    return h;
  default:
    throw new Error("bad type");
  }
}
function put(t, key) {
  var hash = hashOf(key);
  var index = hash & (t.length - 1);
  t[index] = (t[index] | 0) + 1;
  return index;
}
var t = new Array(64).fill(0), s = 0;
for (var n = 0; n < 200000; n++) s += put(t, n);
s += put(t, "key") + put(t, 1.5) + put(t, true) + put(t, undefined) + put(t, null);
print(s, t.join());
