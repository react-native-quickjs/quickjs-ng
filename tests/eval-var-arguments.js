// `var arguments` in the code of a direct eval is the variable that the function has already.
import { assert } from "./assert.js";

const run = body => new Function(body);

assert(run('eval("var arguments = 42;"); return arguments')(), 42);
assert(run('eval("var arguments;"); return arguments.length')(1, 2), 2);
assert(run('eval("var arguments = 1; arguments = 2"); return eval("arguments")')(), 2);
assert(run('eval("var other = 3;"); return other + arguments.length')(1), 4);
assert(run('eval("function arguments() { return 5; }"); return arguments()')(), 5);
assert(run('return (() => { eval("var arguments = 6;"); return arguments; })()')(), 6);
assert(run('(() => { eval("var arguments = 7;"); })(); return arguments.length')(1), 1);
