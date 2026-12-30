// flat() of ordinary short arrays, copies of arrays and `replace` with a function take short ways; each has the result of the long one.
function same(a, b, what) {
    a = String(a); b = String(b);
    if (a !== b) throw Error(what + ": " + a + " instead of " + b);
}
const j = JSON.stringify;
for (let i = 0; i < 200; i++) {
    same(j([1, [2, 3], [], [[4]], "x", null, undefined, 1.5].flat()), '[1,2,3,[4],"x",null,null,1.5]', "flat");
    same([].flat().length, 0, "nothing");
    same([[], []].flat().length, 0, "nothing in two");
    same(j([1, , [2, , 3]].flat()), "[1,2,3]", "holes are left out");
    same(j([[[1]]].flat(2)) + j([[1]].flat(0)) + j([[[1]]].flat(undefined)), "[1][[1]][[1]]", "depth");
    const many = Array.from({ length: 70 }, (_, k) => [k, k]);
    same(many.flat().length + "," + many.flat()[139], "140,69", "a long one");
    same(Array.from({ length: 64 }, (_, k) => k).flat().length, 64, "as many as fit");
    same([Array.from({ length: 64 }, (_, k) => k), 1].flat().length, 65, "one more");
    same(j([1, new Proxy([2, 3], {})].flat()), "[1,2,3]", "a proxy for an array");
    same(j([Object.freeze([1, 2]), [3]].flat()), "[1,2,3]", "a frozen one");
    same(j([{ length: 1, 0: 1 }].flat()), '[{"0":1,"length":1}]', "no array");
    const o = {}, f = [[o], o].flat(); o.kept = 1;
    same(f[0] === o && f[1] === o, true, "the objects themselves");
    f.push(7); same(f.length, 3, "it can grow");
    same(j(Array.prototype.flat.call({ length: 2, 0: [1], 1: 2 })), "[1,2]", "not of an array");
}
const long = [1, 2]; long.length = 4;
same([long].flat().length, 2, "a length without elements");

class Mine extends Array {}
same(Mine.from([[1], 2]).flat() instanceof Mine, true, "a class of its own");
const own = [[1]]; own.constructor = { [Symbol.species]: Mine };
same(own.flat() instanceof Mine, true, "a constructor of its own");

const esc = (s) => s.replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
for (let i = 0; i < 200; i++) {
    same(esc('a<b>&"c"'), "a&lt;b&gt;&amp;&quot;c&quot;", "a function");
    same(esc("nothing"), "nothing", "no place");
    same(esc("<".repeat(3000)).length, 12000, "many places");
    same("a1b22".replace(/([a-z])(\d+)/g, function (m, l, d, at, all) { return `[${this === undefined || this === globalThis}${arguments.length}${d}${l}${at}${all}]`; }),
         "[true51a0a1b22][true522b2a1b22]", "what it is given");
    same("a-b".replaceAll(/-/g, () => "$&"), "a$&b", "no patterns in what a function returns");
    same("aab".replace(/a/, () => "\u4e00"), "\u4e00ab", "wide");
    same("aXb".replace(/(?<n>X)/, (...a) => a[a.length - 1].n + "!"), "aX!b", "a named group");
    same("aa".replace(/a/y, () => "b"), "ba", "a sticky one");
    same("abc".replace(/b/, () => undefined) + "abc".replace(/b/, () => 1), "aundefinedca1c", "no string");
}
try { "a".replaceAll(/a/, () => ""); same(0, 1, "no error"); } catch (e) { same(e instanceof TypeError, true, "replaceAll without g"); }
try { "abc".replace(/b/g, () => { throw 5; }); same(0, 1, "no error"); } catch (e) { same(e, 5, "an error of the function"); }
const rx = /b/g; rx[Symbol.replace] = (s, f) => s + typeof f;
same("abc".replace(rx, () => "x"), "abcfunction", "a method of its own");
const seen = /b/g; let depth = 0;
same("abab".replace(seen, () => { depth++; seen.lastIndex = 1; return "abb".replace(seen, () => "c"); }) + depth, "aaccaacc2", "one in another");

// what the short ways look at is changed, and put back
const ctor = Object.getOwnPropertyDescriptor(Array.prototype, "constructor");
const arr = [[1], 2, 3];
Array.prototype.constructor = Mine;
same([arr.flat() instanceof Mine, arr.map((x) => x) instanceof Mine, arr.slice(1) instanceof Mine], "true,true,true", "another constructor");
Object.defineProperty(Array.prototype, "constructor", ctor);
same(arr.flat() instanceof Mine, false, "the old one");
delete Array.prototype.constructor;
same(arr.flat().length, 3, "none");
Object.defineProperty(Array.prototype, "constructor", { get() { return Mine; }, configurable: true });
same([arr.flat() instanceof Mine, arr.map((x) => x) instanceof Mine], "true,true", "a getter");
Object.defineProperty(Array.prototype, "constructor", ctor);
same(arr.map((x) => x) instanceof Mine, false, "the old one again");
const sp = Object.getOwnPropertyDescriptor(Array, Symbol.species);
Object.defineProperty(Array, Symbol.species, { get() { return Mine; }, configurable: true });
same([arr.flat() instanceof Mine, arr.map((x) => x) instanceof Mine, arr.slice(1) instanceof Mine], "true,true,true", "another species");
delete Array[Symbol.species];
same(arr.flat().length, 3, "no species");
Object.defineProperty(Array, Symbol.species, sp);
same([arr.flat() instanceof Mine, arr.map((x) => x) instanceof Mine], "false,false", "the old species");
