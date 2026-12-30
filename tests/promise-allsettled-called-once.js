// The two functions that Promise.allSettled hands to an element's then: only the first call of either counts.
import { assert } from "./assert.js";

for (const [first, second] of [['f', 'r'], ['r', 'f'], ['f', 'f'], ['r', 'r']]) {
    const got = [], C = function (run) { run(v => { got.push(v); return 'end'; }, () => assert(true, false)); }, at = [];
    C.resolve = v => v;
    const element = i => ({ then(f, r) { at[i] = { f, r }; } });
    Promise.allSettled.call(C, [element(0), element(1)]);
    assert(at[0][first]('a'), undefined);
    assert(at[0][second]('b'), undefined);
    assert(got.length, 0);
    assert(at[1].f('c'), 'end');
    assert(at[1].r('d'), undefined);
    assert(got.length, 1);
    assert(JSON.stringify(got[0]), JSON.stringify([first === 'f' ? { status: 'fulfilled', value: 'a' } : { status: 'rejected', reason: 'a' }, { status: 'fulfilled', value: 'c' }]));
}
