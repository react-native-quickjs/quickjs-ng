/* A function of the engine that is written in JavaScript has the text of a native function. */
import { assert } from "./assert.js";

for (const f of [Array.fromAsync, Iterator.zip, Iterator.zipKeyed, Array.from])
    if (f !== undefined)
        assert(/^function \w+\(\) \{\s*\[native code\]\s*\}$/.test(f.toString()), true, f.name);
