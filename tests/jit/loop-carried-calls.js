// values a loop carries across calls: read at the head of the next turn, swapped, kept for an exit, for a handler and for after the loop
function Node(v, next) { this.v = v; this.next = next; }
var calls = 0;
function look(a, b) { calls++; return a.v < 0 ? look(a.next, b) : a.v + b; }
function thrower(a, n) { if (a.v === n) throw a; return a.v; }
function walk(p, q) { var s = 0; while (p !== null) { if (q === null) q = p; s = (s + look(p, q.v)) | 0; p = p.next; q = q.next; } return s; }
function swap(p, q, n) { var s = 0; while (n > 0) { var t = p; s = (s * 3 + look(p, q.v)) | 0; p = q; q = t; n = n - 1; } return s + p.v; }
function find(p, n) { var last = null; while (p !== null) { try { thrower(p, n); } catch (e) { return [e === p, last === null ? -1 : last.v]; } last = p; p = p.next; } return last.v; }
function dbl(x, n) { var a = x, b = 0.5; while (n-- > 0) { var c = a + b; b = Math.min(look({ v: a }, 0.25), 1e6); a = c / 2; } return a + b; }
function nest(p) { var s = 0; while (p !== null) { var q = p; while (q !== null) { s = (s + look(q, p.v)) | 0; q = q.next; } p = p.next; } return s; }
var list = null, i, out = [];
for (i = 29; i >= 0; i--) list = new Node(i % 7 === 3 ? i : i + 1, list);
for (i = 0; i < 4000; i++) {
    out = [walk(list, list.next), swap(list, list.next, i % 9), find(list, 12).join(), find(list, 1000), dbl(i % 5, 6), nest(list)];
}
// another shape, a double and an accessor where objects of one shape were
var odd = { next: list.next, get v() { return 2.5; } };
for (i = 0; i < 300; i++) out.push(walk(odd, list), swap(odd, list, 5), nest(odd));
var h = 0, text = out.join("|") + calls;
for (i = 0; i < text.length; i++) h = (h * 31 + text.charCodeAt(i)) | 0;
print("loop-carried-calls", h, text.slice(0, 60));
