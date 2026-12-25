// Whether a literal is an assignment pattern is told without reading the functions in it, also when its targets are unusual.
import { assert } from "./assert.js";

const o = {}, f = () => o;
[(o).a, (o.b), ((o)).c, (o[(1, "d")])] = [1, 2, 3, 4];
assert([o.a, o.b, o.c, o.d].join(), "1,2,3,4");
[(0, o).a, (function () { return o; })().b, (() => o)().c, ((x, y) => y)(1, o).d] = [5, 6, 7, 8];
assert([o.a, o.b, o.c, o.d].join(), "5,6,7,8");
({ p: (function () { return o; }()).a, q: (async function () {}, o).b, r: (f()).c = 9, ...(o).rest } = { p: 1, q: 2, s: 3 });
assert([o.a, o.b, o.c, o.rest.s].join(), "1,2,9,3");
for ([(function () { return o; })().a, (f(), o).b] of [[1, 2], [3, 4]]);
for ({ x: (o => o)(o).c } of [{ x: 5 }]);
assert([o.a, o.b, o.c].join(), "3,4,5");
[[(function () { return o; })().a], { k: ((f)()).b }] = [[10], { k: 11 }];
assert(o.a + o.b, 21);

const e = 0;
const t = ({ "./m": (function (e, x) { return e + x; }), n: ((e, x) => e * x), l: (e => -e), g: (function* () { yield 1; }), h: (async (e) => e),
             i: (e, x) => e - x, j: ({ e }, [x]) => e + x, k: (((e))), z: (x = (function () { return 2; })) => x() });
assert([t["./m"](1, 2), t.n(3, 4), t.l(5), [...t.g()][0], t.i(5, 3), t.j({ e: 1 }, [2]), t.k, t.z()].join(), "3,12,-5,1,2,3,0,2");
const list = [(function () { return 1; }), ((a, b) => a + b), (a => a)];
assert(list[0]() + list[1](2, 3) + list[2](4), 10);
for (const bad of ["[(a, b)] = [1]", "({ x: (function () {}) } = {})", "[(a => a)] = [1]", "({ x: ({ y }) } = {})", "[(a = 1)] = [2]"]) {
    let name = "";
    try { (0, eval)("var a, b, y; " + bad); } catch (e) { name = e.name; }
    assert(name, "SyntaxError", bad);
}
