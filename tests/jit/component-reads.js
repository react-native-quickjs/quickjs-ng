// names read from many functions, and from strings: a shape shared between functions, names nobody has, and names that appear later
function assert(a, b) { if (a !== b) throw Error("got " + String(a) + ", expected " + String(b)); }
var fns = []; for (var i = 0; i < 24; i++) { fns.push(new Function("a", "b", "return " + i)); fns[i].prototype; }
function look(t) { return t && t.defaultProps; }
function name(t) { return t.displayName || t.name || null; }
function own(t) { return t.prototype.constructor === t; }
for (i = 0; i < 6000; i++) {
    var f = fns[i % 24];
    assert(look(f), undefined); assert(look("div"), undefined); assert(name(f), "anonymous"); assert(own(f), true); assert(f(), i % 24); assert("div".$$typeof, undefined);
}
fns[3].defaultProps = 5; fns[4].displayName = "four"; Object.defineProperty(fns[5], "name", { value: "five" }); delete fns[6].name; fns[7].prototype = { constructor: fns[7], z: 1 };
for (i = 0; i < 6000; i++) {
    var k = i % 24;
    assert(look(fns[k]), k === 3 ? 5 : undefined); assert(name(fns[k]), k === 4 ? "four" : k === 5 ? "five" : k === 6 ? null : "anonymous"); assert(own(fns[k]), true);
}
assert(Object.getOwnPropertyNames(fns[8]).filter(function (n) { return n !== "arguments" && n !== "caller"; }).join(), "length,name,prototype"); assert(fns[7].prototype.z, 1);
String.prototype.defaultProps = "s"; assert(look("div"), "s"); assert(look(fns[9]), undefined); delete String.prototype.defaultProps; assert(look("div"), undefined);
Object.prototype.defaultProps = "o"; assert(look("div"), "o"); assert(look(fns[9]), "o"); delete Object.prototype.defaultProps; assert(look("div"), undefined); assert(look(fns[9]), undefined);
Function.prototype.defaultProps = "f"; assert(look(fns[9]), "f"); delete Function.prototype.defaultProps; assert(look(fns[9]), undefined);
