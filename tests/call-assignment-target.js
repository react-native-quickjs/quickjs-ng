// In sloppy code a call as the target of an assignment is made, and then throws a ReferenceError. In strict code it is a SyntaxError.
import { assert, assertThrows } from "./assert.js";

const sloppy = (body, ...names) => new Function(...names, body);
for (const code of ['f() = g()', 'f() += g()', 'f()++', '--f()', 'for (f() in {a: 1}) g()', 'for (f() of [1]) g()', 'o.f() = g()', '(f()) = g()',
                    'f(...[1]) = g()', 'switch (f() = 1) { default: g() }', 'eval("f()") = g()', 'with ({}) f() = g()']) {
    let calls = 0, later = 0;
    const f = () => { calls++; return {}; }, g = () => { later++; };
    assertThrows(ReferenceError, () => sloppy(code, 'f', 'g', 'o')(f, g, { f }));
    assert(calls, 1, code);
    assert(later, 0, code);
    assertThrows(SyntaxError, () => sloppy('"use strict"; ' + code, 'f', 'g', 'o'));
}
for (const code of ['new f() = 1', 'f`x` = 1', 'f`x`++', 'o?.f() = 1', 'f?.() = 1', '[f()] = [1]', '({a: f()} = {})', 'f() &&= 1', 'f() ??= 1', 'new f(...[]) = 1',
                    '(1, f()) = 1', 'f() => 1', 'o?.f(...[]) = 1'])
    assertThrows(SyntaxError, () => sloppy(code));
// it is only an error when it is reached
assert(sloppy('return 1; f() = 2')(), 1);
assert(sloppy('if (0) f() = 2; return 3')(), 3);
// calls after tagged templates and optional chains go on as before
assert(sloppy('return f`a`.x + o?.f().x + o?.f`` ?? 1'.replace(' + o?.f``', ''), 'f', 'o')(() => ({ x: 2 }), { f: () => ({ x: 3 }) }), 5);
