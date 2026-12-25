function frames(e) { return e.stack.split("\n").filter((l) => /\(/.test(l)).map((l) => l.trim().replace(/^at (.*?) \(.*?:(\d+):\d+\)$/, "$1@$2")).join(" "); }
function boom() { throw new Error("boom"); }
var getter = { get x() { return boom(); } }, setter = { set x(v) { boom(); } };
var conv = { valueOf() { return boom(); }, toString() { return boom(); } };
var direct = { get x() { throw new Error("getter"); }, set x(v) { throw new Error("setter"); }, valueOf() { throw new Error("valueOf"); } };
function readX(o) { return o.x; }
function writeX(o) { o.x = 1; }
function addOne(o) { return o + 1; }
function toText(o) { return `${o}`; }
function less(o) { return o < 3; }
function elem(o) { var k = "x"; return o[k]; }
function storeElem(o) { var k = "x"; o[k] = 2; }
function inner(o) { return addOne(o) + 1; }
function outer(o) { return inner(o) * 2; }
function getterCase() { return readX(direct); }
function setterCase() { return writeX(direct); }
function valueOfCase() { return addOne(direct); }
function nestedCase() { return outer(direct); }
function callbackCase() { return [1].map(function each() { return inner(conv); }); }
class A { constructor(o) { this.v = readX(o); } }
class B extends A { constructor(o) { super(o); } }
function newCase() { return new B(getter); }
var cases = [[readX, getter], [writeX, setter], [addOne, conv], [toText, conv], [less, conv], [elem, getter], [storeElem, setter], [outer, conv],
  [getterCase], [setterCase], [valueOfCase], [nestedCase], [callbackCase], [newCase]];
for (var c of cases) {
  var seen = [];
  for (var i = 0; i < 30; i++) {
    try { c[0](c[1]); } catch (e) { var t = frames(e); if (!seen.includes(t)) seen.push(t); }
  }
  print(c[0].name, seen.length, seen.join(" / "));
}
