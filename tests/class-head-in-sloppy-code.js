// The heritage and the computed names of a class are strict code, also in a sloppy function: they do not make global variables.
import { assert, assertThrows } from "./assert.js";

const run = body => new Function(body)();
for (const code of ['class C { [noSuchName = 0]() {} }', 'class C { static get [noSuchName = 0]() {} }', 'class C extends (noSuchName = Object) {}', 'return class { [noSuchName = 1] = 2 }',
                    'class C { [class { [noSuchName = 0]() {} }.name]() {} }'])
    assertThrows(ReferenceError, () => run(code));
assert('noSuchName' in globalThis, false);
assert(run('var a; class C { [a = "k"]() { return a; } } return new C().k()'), 'k');
assert(run('let a = 1; class C { [a += 1]() {} } return a + Object.getOwnPropertyNames(C.prototype).join()'), '22,constructor');
assert(run('class C { [(() => { let b; b = 3; return b; })()]() {} } after = 4; return delete globalThis.after'), true);
