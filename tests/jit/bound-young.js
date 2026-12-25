// Bound functions made in numbers: called, constructed, bound again, changed, kept in cycles with what they bind.
const out = typeof print === "function" ? print : console.log;
function check(a, b, w) { if (a !== b) throw Error(w + ": " + a + " instead of " + b); }
function dispatch(fiber, queue, x) { queue.n += x; return fiber.id + queue.n; }
function Point(x, y) { this.x = x; this.y = y; }
function self() { return this; }
function many(a, b, c, d, e, f, g, h, i) { return [a, b, c, d, e, f, g, h, i].join(""); }
const kept = [];
for (let r = 0; r < 60000; r++) {
    const fiber = { id: r, queue: null }, queue = { n: 0, dispatch: null };
    fiber.queue = queue; queue.dispatch = dispatch.bind(null, fiber, queue);
    check(queue.dispatch(1), r + 1, "dispatch"); check(queue.dispatch(2), r + 3, "again");
    if (r % 100 === 50 && r % 9 !== 0) kept.push([0, r, queue.dispatch, queue]);
    const P = Point.bind(null, r), p = new P(2); check(p.x + p.y, r + 2, "new"); check(p instanceof P, true, "instanceof"); check(p instanceof Point, true, "instanceof2");
    const s = self.bind(fiber); check(s(), fiber, "this"); check(s.name, "bound self", "name"); check(P.length, 1, "length");
    if (r % 9 === 0) { const t = dispatch.bind(null, fiber).bind(null, queue).bind(1, 5); check(t(), r + 8, "thrice"); check(t.length, 0, "length3"); }
    if (r % 11 === 0) { s.tag = r; s.more = { r }; check(s.tag, r, "tag"); delete s.name; check(s.name, "", "no name"); if (r % 550 === 0) kept.push([1, r, s, fiber]); }
    if (r % 13 === 0) check(many.bind(0, 1, 2, 3, 4, 5, 6, 7, 8, 9)(), "123456789", "many");
    if (r % 17 === 0) { const w = new WeakRef(self.bind(1)); check(typeof w.deref(), "function", "weak"); Object.setPrototypeOf(P, null); check(new P(1).y, 1, "no prototype"); }
}
for (const k of kept) if (k[0] === 0) { check(k[2](1), k[1] + 4, "kept"); check(k[3].dispatch, k[2], "cycle"); } else { check(k[2](), k[3], "kept this"); check(k[2].more.r, k[1], "kept more"); }
out("ok");
