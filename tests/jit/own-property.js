// hasOwnProperty, directly and through call, and Object.hasOwn, of every kind of object and key; and what stands in for them.
const log = typeof print === "function" ? print : console.log;
const has = Object.prototype.hasOwnProperty;
function direct(o, k) { return o.hasOwnProperty(k); }
function called(o, k) { return has.call(o, k); }
function of(o, k) { return Object.hasOwn(o, k); }
function other(f, o, k) { return f.call(o, k); }
function count(o) { let n = 0; for (const k in o) if (has.call(o, k)) n++; return n; }
const sym = Symbol("s"), seen = [];
const proto = { inherited: 1, get g() { return 1; } };
const plain = Object.create(proto, { a: { value: 1, enumerable: true }, hidden: { value: 2 }, [sym]: { value: 3 }, 7: { value: 4, enumerable: true } });
const objects = [plain, [1, , 3], "text", new String("text"), new Uint8Array(4), function f(a, b) {}, 5, true,
    new Proxy({ x: 1 }, { getOwnPropertyDescriptor(t, k) { seen.push(String(k)); return Reflect.getOwnPropertyDescriptor(t, k); } }), Object.assign(Object.create(null), { a: 0 })];
const keys = ["a", "hidden", "inherited", "g", sym, 7, "7", "length", 0, 1, "1", -0, "name", "x", undefined, null, { toString() { return "a"; } }, "a".repeat(1) + "", 1.5];
let line = "";
for (let k = 0; k < 400; k++) {
    line = "";
    seen.length = 0;
    for (const o of objects) {
        let n = 0;
        for (const key of keys) {
            const c = called(o, key), h = of(o, key);
            n = n * 2 + c;
            if (c !== h || (o === null || Object.getPrototypeOf(Object(o)) !== null) && direct(o, key) !== c) line += "!";
        }
        line += n + " ";
    }
}
log(line, seen.length, count(plain), count([1, 2]));
const err = f => { try { return f(); } catch (e) { return e.name; } };
log(err(() => called(null, "a")), err(() => called(undefined, { toString() { throw new RangeError(); } })), err(() => of(null, { toString() { throw new RangeError(); } })), err(() => called({}, { toString() { throw new RangeError(); } })));
// the function behind call changes after the code was made
for (let k = 0; k < 400; k++) other(has, plain, "a");
log(other(has, plain, "a"), other(Object.prototype.propertyIsEnumerable, plain, "hidden"), other(function (k) { return this === plain && k; }, plain, "a"), other(Object.hasOwn, plain, plain), err(() => other(5, plain, "a")), err(() => other({ call: 1 }, plain, "a")));
Object.prototype.hasOwnProperty = () => "mine";
log(direct({}, "a"), called({ a: 1 }, "a"));
