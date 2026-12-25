/* The functions that initialize the fields of a class have the place of the
   field or of the static block. */
import { assert } from "./assert.js";

const base = "class B { constructor(x) { return x; } }\n";
function lines(src) {
    try { (0, eval)(base + src); } catch (e) {
        assert(!/:0:/.test(e.stack));
        return [...e.stack.matchAll(/<input>:(\d+):(\d+)|<evalScript>:(\d+):(\d+)|eval[^:\n]*:(\d+):(\d+)/g)].map((m) => m.slice(1).filter(Boolean).join(":")).join(" ");
    }
    return "none";
}
const at = (src, ...want) => { for (let i = 0; i < 2; i++) { const got = lines(src) + " "; for (const w of want) assert(got.includes(w + " ") ? w : got, w); } };
at("class D extends B {\n  x = 1;\n}\nnew D(Object.preventExtensions({}));", "3:3");
at("class D extends B {\n  y() {}\n  'a' = 1;\n  b;\n}\nnew D(Object.preventExtensions({ a: 1 }));", "5:3");
at("class D extends B {\n  #p = 1;\n}\nnew D(new D({}));", "3:3");
at("class D {\n  static\n  {\n    null.x;\n  }\n}", "4:3");
at("class D {\n  a = 1;\n  b = null.x;\n}\nnew D;", "4:7");
