// Generators that are only begun, that end, throw, return or are closed at their first step, that take what is sent, and that start each other.
var log = typeof console !== "undefined" ? console.log : print, out = [];
function* two(a, b = 7) { var x = yield a; try { x = yield [x, b]; } finally { out.push("f" + x); } return x; }
function* none() { } function* thrower(n) { if (n) throw new Error("n" + n); yield n; } function* bare() { yield; } function* first(...r) { yield* r; }
function* self() { yield this === undefined ? "u" : typeof this; } function* many(n) { let s = []; for (let i = 0; i < n; i++) { s.push(() => i); yield s.length; } return s.map(f => f()); }
function* begun() { it2 = begun2(); it2.next(); yield 1; } function* begun2() { try { again.next(); } catch (e) { out.push(e.name); } yield 2; } var it2, again;
function* args() { yield arguments.length; arguments[0] = 5; yield arguments[0]; } class C { *m() { yield this.v; } constructor() { this.v = 3; } static *s() { yield super.toString === Object.prototype.toString; } }
function* big(a) { var [b, c, d, e, f, g, h, i, j] = a; yield b + c + d + e + f + g + h + i + j; yield a.length; }
function run(k) {
    out.length = 0; var g = two(1), r = [g.next("lost"), g.next("x"), g.next("y"), g.next()]; g = two(2); r.push(g.next(), g.return(9)); g = two(3, null); r.push(g.next(), g.next(k)); try { g.throw(new TypeError("t")); } catch (e) { r.push(e.message); }
    r.push(none().next(), [...none()], bare().next(), [...first(1, 2, 3)], self().next(), self.call(5).next(), two(4).return(1)); try { two(5).throw(new RangeError("r")); } catch (e) { r.push(e.name); }
    for (var n of [0, 1]) try { r.push(thrower(n).next()); } catch (e) { r.push(e.message); }
    r.push([...many(4)]); var m = many(2), q; while (!(q = m.next()).done); r.push(q.value);
    again = begun(); again.next(); r.push(again.next(), it2.next()); r.push([...args(1, 2)], [...new C().m()], [...C.s()]);
    r.push([...big([1, 2, 3, 4, 5, 6, 7, 8, 9])]); for (var x of two(6)) { r.push(x); break; } var [y] = two(8); r.push(y); two(9); r.push(k % 3 ? 0 : [...two(10)]);
    return JSON.stringify([r, out]);
}
var last = []; for (var k = 0; k < 600; k++) { var s = run(k); if (k % 60 === 0) last.push(s); }
log(last.join("\n"));
