// A list that is an `arguments` has as many elements as its length says, not as many as the call had arguments.
import { assert } from "./assert.js";

function show() { return `${arguments.length}:${[].join.call(arguments)}`; }
const strict = {
    apply(a) { arguments.length = 2; return show.apply(null, arguments); },
    fewer(a, b) { arguments.length = 1; return show.apply(null, arguments); },
    reflect(a) { arguments.length = 0; return Reflect.apply(show, null, arguments); },
    construct(a, b) { arguments.length = 1; return Reflect.construct(function () { this.s = show.apply(null, arguments); }, arguments).s; },
    getter(a) { Object.defineProperty(arguments, "length", { get() { return 3; } }); return show.apply(null, arguments); },
    gone(a) { delete arguments.length; return show.apply(null, arguments); },
    same(a, b) { return show.apply(null, arguments); },
};
const sloppy = new Function("show", `return {
    apply: function (a) { arguments.length = 2; return show.apply(null, arguments); },
    fewer: function (a, b) { arguments.length = 1; return show.apply(null, arguments); },
    reflect: function (a) { arguments.length = 0; return Reflect.apply(show, null, arguments); },
    shared: function (a) { a = 7; arguments.length = 2; return show.apply(null, arguments); },
}`)(show);

for (let i = 0; i < 300; i++) {
    assert(strict.apply(1), "2:1,");
    assert(strict.fewer(1, 2), "1:1");
    assert(strict.reflect(1), "0:");
    assert(strict.construct(1, 2), "1:1");
    assert(strict.getter(1), "3:1,,");
    assert(strict.gone(1), "0:");
    assert(strict.same(1, 2), "2:1,2");
    assert(sloppy.apply(1), "2:1,");
    assert(sloppy.fewer(1, 2), "1:1");
    assert(sloppy.reflect(1), "0:");
    assert(sloppy.shared(1), "2:7,");
}
