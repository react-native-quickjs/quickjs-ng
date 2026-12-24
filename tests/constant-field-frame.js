// A field that cannot be defined: the error is thrown in the function that initializes the fields, also when their values are constants.
import { assert } from "./assert.js";

class Base {
    constructor() { Object.defineProperty(this, "n", { value: 1, writable: false, configurable: false }); }
}
class Constant extends Base { m = 6; n = 7; }
class Computed extends Base { m = [6]; n = 7; }

function frames(C) {
    try {
        new C();
    } catch (e) {
        assert(e instanceof TypeError);
        return e.stack.split("\n").filter((l) => l).length;
    }
}

for (let i = 0; i < 300; i++)
    assert(frames(Constant), frames(Computed));
