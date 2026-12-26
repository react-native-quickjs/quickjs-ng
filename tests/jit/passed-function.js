// A function handed to another one: built into it as a constant, and replaced, wrapped or thrown out of later.
function each(list, f) { var r = 0; for (var i = 0; i < list.length; i++) r += f(list[i], i, list); return r; }
function walk(node, visit, depth) { var r = visit(node, depth); for (var k of node.kids) r += walk(k, visit, depth + 1); return r; }
var list = [1, 2, 3, 4, 5], tree = { v: 1, kids: [{ v: 2, kids: [] }, { v: 3, kids: [{ v: 4, kids: [] }] }] };
function add(x) { return x; }
function times(x, i) { return x * i; }
function len(x, i, l) { return l.length; }
function self() { return this === undefined ? 1 : typeof this === "object" ? 2 : 3; }
function shrink(x, i, l) { if (l.length > 3) l.pop(); return x; }
function thrower(x) { if (x === 3) throw new Error("at " + x); return x; }
function value(n, d) { return n.v * 10 + d; }
var fs = [() => each(list, add), () => each(list, times), () => each(list, len), () => each(list, self), () => each(list.slice(), shrink),
          () => { try { return each(list, thrower); } catch (e) { return e.message; } }, () => walk(tree, value, 0), () => each(list, x => x + 1),
          () => { var n = 0; each(list, x => n += x); return n; }, () => each("abc", (c) => c.length)];
var seen = new Set();
for (var round = 0; round < 40; round++) {
    var r = [];
    for (var f of fs) { var v; for (var i = 0; i < 50; i++) v = f(); r.push(v); }
    seen.add(r.join());
}
print(seen.size, [...seen][0]);
add = function (x) { return -x; };
print(fs[0]());
for (var i = 0; i < 300; i++) { add = i & 1 ? times : len; v = fs[0](); }
print(v);
try { add = 5; fs[0](); } catch (e) { print(e instanceof TypeError, e.message.length > 0); }
