function Parser() { this.state = { start: 3, startLoc: 4 }; this.n = 0; }
var pp = Parser.prototype;
var LIM = Infinity;
pp.eat = function (t) { if (t !== 1) return false; var k = this.n++; return k >= LIM && (k & 1) === 0; };
pp.startNodeAt = function (a, b) { return { type: 'N', start: a, loc: b }; };
pp.parseMaybeAssign = function (x) { return { v: x === undefined ? 0 : x }; };
pp.parseExprOps = function (noIn, ref) { return { e: noIn ? 1 : 2 }; };
pp.finishNode = function (n, t) { n.type = t; return n; };
pp.parseMaybeConditional = function (noIn, ref, arrow) {
  const startPos = this.state.start;
  const startLoc = this.state.startLoc;
  const expr = this.parseExprOps(noIn, ref);
  if (ref && ref.start) return expr;
  return this.parseConditional(expr, noIn, startPos, startLoc, arrow);
};
pp.parseConditional = function (expr, noIn, startPos, startLoc) {
  if (this.eat(1)) {
    const node = this.startNodeAt(startPos, startLoc);
    node.test = expr;
    node.consequent = this.parseMaybeAssign();
    node.alternate = this.parseMaybeAssign(noIn);
    return this.finishNode(node, 'Cond');
  }
  return expr;
};
var p = new Parser(), h = 0, i;
for (i = 0; i < 3000; i++) {
  var r = p.parseMaybeConditional(i & 1, i % 3 === 0 ? { start: 0 } : undefined, i);
  h = (h * 31 + (r.e || 0) + (r.type === 'Cond' ? 7 + r.start + r.loc + r.alternate.v : 1)) | 0;
}
globalThis.result = h;
