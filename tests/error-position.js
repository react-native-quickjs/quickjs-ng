/* An error of a property access on null or this reports the line and column of the access, also when nothing before it in the function has
   a position. */
import { assert } from "./assert.js";

const ev = (0, eval);

function check(body, line, col) {
    const f = ev("(function () {\n" + body + "\n})");
    for (let i = 0; i < 3; i++) { /* a function made from source is lowered again after its first call */
        let e = null;
        try { f.call({}); } catch (x) { e = x; }
        assert(e instanceof TypeError, true, body);
        const m = /<input>:(\d+):(\d+)/.exec(e.stack);
        assert(m !== null, true, e.stack);
        assert(m[1] + ":" + m[2], line + ":" + col, body);
    }
}

check("return null.x;", 2, 8);
check("return null[0];", 2, 8);
check("\n    return null\n    .x;", 3, 12);
check("let a = 1;\na++;\nlet b = null.x;", 4, 9);
check("if (null.x) return 1;", 2, 5);
check("null.x = 1;", 2, 1);
check("return this.a.b;", 2, 8);
check("return this.a.b.c;", 2, 8);
check("let a = 1;\na++;\nlet b = this.a.b;", 4, 9);
check("if (this.a.b) return 1;", 2, 5);
