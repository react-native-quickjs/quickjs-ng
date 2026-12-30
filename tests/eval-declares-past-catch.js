// A var or function that a direct eval in a catch clause declares belongs to the scope around it, also if it is called like the catch parameter.
import { assert, assertThrows } from "./assert.js";

const run = body => new Function(body)();
for (const code of ['var x', 'var x = 1', 'function x() {}'])
    assertThrows(SyntaxError, () => run(`let x; try { throw 0; } catch (x) { eval(${JSON.stringify(code)}); }`));
assertThrows(SyntaxError, () => run('try { throw { x: 0 }; } catch ({ x }) { eval("var x"); }'));
// the initializer stores to the catch parameter, a function does not
assert(run('try { throw 0; } catch (x) { eval("var x = 5"); if (x !== 5) return 0; } return typeof x'), 'undefined');
assert(run('try { throw 0; } catch (x) { eval("function x() {}"); if (x !== 0) return 0; } return typeof x'), 'function');
assert(run('var x = 1; try { throw 0; } catch (x) { eval("function x() {}"); if (x !== 0) return 0; } return typeof x'), 'function');
assert(run('var x = 1; try { throw 0; } catch (x) { eval("var x = 5"); } return x'), 1);
assert(run('try { throw 0; } catch (x) { try { throw 1; } catch (x) { eval("var x = 5"); } return x; }'), 0);
// in global code
const global = globalThis.eval;
global('try { throw 0; } catch (pastCatch1) { eval("var pastCatch1 = 5"); }');
assert(Object.hasOwn(globalThis, 'pastCatch1') && pastCatch1 === undefined, true);
global('try { throw 0; } catch (pastCatch2) { eval("function pastCatch2() {}"); }');
assert(typeof pastCatch2, 'function');
