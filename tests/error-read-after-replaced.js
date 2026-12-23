/* The position of an error is looked up when its stack is read. The function can have another program by then: the position stays that of the
   one that threw. */
import { assert } from "./assert.js";

const errs = [];
const f = (0, eval)(`(function (x, y) {
  var a = x.k, b = [x, y, a], c = { p: a, q: b };
  if (y > 3)
    a = b.length + c.q.length;

  c.p = a + 1;
  return x.a.b.c + c.p;
})`);
for (let i = 0; i < 4; i++) {
    try {
        f({ k: i }, i);
    } catch (e) {
        errs.push(e);
    }
}
assert(errs.length, 4);
for (const e of errs)
    assert(e.stack.split("\n")[0].replace(/^.*?(\d+:\d+)\)$/, "$1"), "7:10");
