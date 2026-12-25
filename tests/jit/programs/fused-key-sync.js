function make() {
  var _a = { "default": function (n) { for (var j = 0; j < 3; j++) if (n.k === 1 + j * 100) return { c: "a" }; return null; } };
  var _b = { "default": function (n) { for (var j = 0; j < 3; j++) if (n.k === 2 + j * 100) return { c: "b" }; return null; } };
  var _c = { "default": function (n) { for (var j = 0; j < 3; j++) if (n.k === 3 + j * 100) return { c: "c" }; return null; } };
  var seen = {};
  var a0 = _a["default"], a1 = function (n) { for (var j = 0; j < 3; j++) if (n.k === 1 + j * 100) return { c: "a" }; return null; };
  function swap(i) { _a["default"] = (i & 1) ? a1 : a0; }
  function enter(node, parent) {
    var m;
    if (m = (0, _a["default"])(node)) {
      seen[m.c] = { node: node, parent: parent };
    } else if (m = (0, _b["default"])(node)) {
      seen[m.c] = { node: node, parent: parent };
    } else if (m = (0, _c["default"])(node)) {
      seen[m.c] = { node: node, parent: parent };
    }
    return m ? 1 : 0;
  }
  return { enter: enter, seen: seen, swap: swap };
}

function run() {
  var v = make();
  var s = 0;
  for (var i = 0; i < 30000; i++) {
    v.swap(i);
    var junk = [i, { x: i }, "s" + (i & 7)];
    s += v.enter({ k: i % 7 === 0 ? 3 : 0 }, junk);
  }
  return s + ":" + Object.keys(v.seen).join(",");
}

print(run());
