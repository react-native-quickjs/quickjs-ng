// A function in a block does not replace a parameter of its name, also one from a pattern.
import { assert } from "./assert.js";

const run = (params, arg, body = '') => new Function(`return (function (${params}) { ${body} { function x() {} } return typeof x; })(${arg})`)();
for (const [params, arg] of [['x', '1'], ['x = 1', ''], ['{ x }', '{ x: 1 }'], ['[[x]]', '[[1]]'], ['...[x]', '1'], ['a, { b: { x } }', '0, { b: { x: 1 } }'], ['{ x = 1 }', '{}']]) {
    assert(run(params, arg), 'number');
    assert(run(params, arg, 'var x;'), 'number');
}
assert(run('{ y }', '{ y: 1 }'), 'function');
assert(run('[y] = []', ''), 'function');
assert(run('', '', 'var x = 1;'), 'function');
