// import() in code from eval or a Function constructor is relative to the module that calls it, not to the working directory.
import { assert } from "./assert.js";

const text = "import('./fixture_tla.js')", want = await import('./fixture_tla.js');
const of = {
    eval: () => eval(text),
    indirect: () => (0, eval)(text),
    nested: () => eval(`eval(${JSON.stringify(text)})`),
    Function: () => new Function('return ' + text)(),
    argument: () => new Function('s', 'return import(s)')('./fixture_tla.js'),
    async: () => (async () => {}).constructor('return ' + text)(),
    both: () => new Function(`return eval(${JSON.stringify(text)})`)(),
    callback: () => ['return ' + text].map(s => Function(s))[0](),
};
for (const k in of) assert(await of[k]() === want, true, k);
// in compiled code
const f = new Function('i', "if (i === 2999) return import('./fixture_tla.js')");
let last;
for (let i = 0; i < 3000; i++) last = f(i);
assert(await last === want, true);
