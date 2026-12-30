// A call of eval in a `with` statement: a method of the object, called with it, or the direct eval.
import { assert } from "./assert.js";

const run = (body, ...names) => new Function(...names, body);
const o = { eval(...a) { return [this, ...a]; } };
for (const [args, want] of [['', []], ['1, 2', [1, 2]], ['...[1, 2], 3', [1, 2, 3]]]) {
    const r = run(`with (o) return eval(${args})`, 'o')(o);
    assert(r[0] === o, true, args);
    assert(r.slice(1).join(), want.join());
}
// the realm's own, from the scope or from the object, sees the variables around it
assert(run('var x = 5; with ({}) return eval("x")')(), 5);
assert(run('var x = 5; with ({ x: 6 }) return eval("x")')(), 6);
assert(run('var x = 5; with ({ eval, y: 1 }) return eval("x + y", 7)')(), 6);
assert(run('var x = 5; with ({ eval }) eval("var x = 8; var z = 9"); return x + z')(), 17);
assert(run('with ({}) return eval(...["1 + 1"])')(), 2);
assert(run('with ({}) return typeof eval()')(), 'undefined');
assert(run('var eval = function () { return this; }; with ({}) return eval() === globalThis')(), true);
// in a loop, so that it is compiled
const f = run('let n = 0; for (let i = 0; i < 3000; i++) with (o) n += eval(i); return n', 'o');
assert(f({ k: 2, eval(i) { return i * this.k; } }), 2999 * 3000);
