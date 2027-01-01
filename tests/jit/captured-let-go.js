// What a captured variable held is freed after compiled code left for the interpreter in the middle of the function that made it.
import * as std from "qjs:std";
class Node { constructor(l) { this.definitions = l; this.start = null; }
  _walk(visitor) { return visitor._visit(this, function () { var d = this.definitions; for (var i = 0, len = d.length; i < len; i++) d[i]._walk(visitor); }); } }
class Leaf { constructor(v) { this.value = v; this.name = { v }; }
  _walk(visitor) { return visitor._visit(this, function () { this.name._walk && this.name._walk(visitor); }); } }
class Walker { constructor(cb) { this.visit = cb; this.stack = []; }
  _visit(node, descend) { this.push(node); const ret = this.visit(node, descend ? function () { descend.call(node); } : noop); if (!ret && descend) descend.call(node); this.pop(); return ret; }
  push(n) { this.stack.push(n); } pop() { return this.stack.pop(); } }
function noop() { }
let sum = 0;
const refs = [];
function round(r) {
    const root = new Node([]);
    for (let i = 0; i < 200; i++) {
        const n = new Node([]);
        n.start = root;
        for (let j = 0; j < 5; j++) { const l = new Leaf(j); l.up = n; n.definitions.push(l); }
        root.definitions.push(n);
    }
    root._walk(new Walker(function (node) { if (node instanceof Leaf) sum += node.value; else if (node === root) return; }));
    refs.push(new WeakRef(root));
}
for (let r = 0; r < 60; r++) { round(r); await null; }
for (let i = 0; i < 4; i++) { round(-1); refs.pop(); await null; std.gc(); }
const left = refs.filter((x) => x.deref() !== undefined).length;
if (sum !== 64 * 200 * 10) throw Error("sum " + sum);
if (left !== 0) throw Error(left + " of 60 trees are still there");
(typeof print === "function" ? print : console.log)("ok");
