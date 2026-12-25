/* An error has a stack, and the positions of the source, after a function was first parsed at its first call. */
import { assert } from "./assert.js";

const f = (0, eval)(`(function () {
  function guesses(a) { const g = ({ x = 1 }, [y] = [2]) => x + y; return g({}) + (a, 1); }
  function throws() {
    const local = (a) => a;
      undefinedFunction(local(1));
  }
  const nested = { get value() { return (() => { null.x; })(); } };
  return { guesses, throws, nested };
})`)();
const stack = (g) => { try { g(); } catch (e) { return e.stack; } return "none"; };

assert(f.guesses(0), 4);
const s = stack(f.throws);
assert(s.includes("throws") && s.includes(":5:7"), true, s);
assert(stack(() => f.nested.value).includes(":7:"), true);
assert(typeof new Error("x").stack, "string");
