/* The UTF-8 bytes of one name are the characters of another: é is C3 A9, and
   "Ã©" is those two characters. Each way to make a name keeps them apart,
   whichever of the two came first. */
import { assert } from "./assert.js";

const pairs = [["\u00e9", "\u00c3\u00a9"], ["\u00fcber", "\u00c3\u00bcber"], ["na\u00efve", "na\u00c3\u00afve"],
               ["\u4e2d", "\u00e4\u00b8\u00ad"], ["\u{1d4d0}", "\u00f0\u009d\u0093\u0090"], ["x\u0100", "x\u00c4\u0080"]];

for (const [name, bytes] of pairs) {
    const first = { [bytes]: 1 };               // now the second name exists
    assert(Object.keys(first)[0], bytes);
    assert(eval(`({ ${JSON.stringify(bytes)}: 1 })`)[name], undefined);
    assert(eval(`(o) => o.${name}`)(first), undefined);
    assert(eval(`(o) => o.${name}`)({ [name]: 2, [bytes]: 1 }), 2);
    assert(Object.keys(eval(`({ ${name}: 3 })`))[0], name);
    assert(eval(`let ${name} = 4; (() => ${name})()`), 4);
    assert(eval(`class A { #${name} = 5; get() { return this.#${name}; } } new A().get()`), 5);
    assert(eval(`(function ${name}() {}).name`), name);
    for (const text of [`{"${bytes}":1}`, `[{"${bytes}":1},{"${bytes}":1}]`]) {
        JSON.parse(text);
        JSON.parse(text, (k, v) => v);
    }
    const [a, b, c] = JSON.parse(`[{"${bytes}":1,"k":0},{"${name}":2,"k":0},{"${bytes}":3,"k":0}]`);
    assert(Object.keys(a)[0], bytes);
    assert(Object.keys(b)[0], name);
    assert(Object.keys(c)[0], bytes);
    assert(Symbol.for(name) !== Symbol.for(bytes));
    assert(Symbol(name).description, name);
    assert(new RegExp(`(?<g>${name})`).exec(name).groups.g, name);
}
assert(({ "\u00c3\u00a9": 1 }).é, undefined);
assert(/(?<é>a)/.exec("a").groups.é, "a");
assert(Object.keys(/(?<é>a)/.exec("a").groups)[0], "\u00e9");
assert((function (Ã, é) { return é; })(1, 2), 2);
