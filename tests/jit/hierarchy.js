var ext = function (d, b) { function __() { this.constructor = d; } __.prototype = b.prototype; d.prototype = new __(); };
var Span = (function () { function Span() { this.minChar = -1; this.limChar = -1; } return Span; })();
var AST = (function (_super) { ext(AST, _super); function AST(nodeType) { _super.call(this); this.nodeType = nodeType; this.type = null; this.flags = 0; this.passCreated = 1; this.pre = null; this.post = null; this.a1 = 0; this.a2 = true; } AST.prototype.isX = function () { return this.nodeType > 3; }; return AST; })(Span);
var subs = []; for (let i = 0; i < 24; i++) subs.push(new Function("ext", "AST", `return (function (_super) { ext(S${i}, _super); function S${i}(v) { _super.call(this, ${i}); this.v${i} = v; this.w = v; } return S${i}; })(AST)`)(ext, AST));
var src = "return function mk(i) { switch (i % 24) {" + subs.map((s, i) => `case ${i}: return new S[${i}](i);`).join(" ") + "} }"; var mk = new Function("S", src)(subs);
function run(n) { let t = 0; for (let i = 0; i < n; i++) { const o = mk(i); t = (t + o.nodeType + (o.isX() ? 1 : 0) + o.w) | 0; } return t; } console.log(run(300000));
