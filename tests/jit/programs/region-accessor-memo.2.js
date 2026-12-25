var TRAIN = true; 
const out = [];
let h = 0; const mix = (v) => { const s = String(v); for (let k = 0; k < s.length; k++) h = (h * 31 + s.charCodeAt(k)) | 0; };
var side = false;
const { Parser, Sub } = (function () {
  var Scope = function Scope(flags) { this.flags = flags; this.var = []; this.lexical = []; this.functions = []; };
  var Parser = function Parser(options, input) { this.options = options; this.input = input; this.inModule = false; this.scopeStack = []; this.undefinedExports = {}; this.count = 0; this.enterScope(1); };
  var acc = { treat: { configurable: true } };
  var pp = Parser.prototype;
  // an accessor that runs code; with `side` it gives the parser another stack of scopes, which the function that reads it only reads
  acc.treat.get = function () { if (side) { this.scopeStack = [new Scope(5), new Scope(9)]; this.count++; } return this.treatIn(this.currentScope()); };
  Object.defineProperties(Parser.prototype, acc);
  pp.enterScope = function (flags) { this.scopeStack.push(new Scope(flags)); };
  pp.exitScope = function () { this.scopeStack.pop(); };
  pp.treatIn = function (scope) { return (scope.flags & 2) || !this.inModule && (scope.flags & 1); };
  pp.currentScope = function () { return this.scopeStack[this.scopeStack.length - 1]; };
  pp.declareName = function (name, type, pos) {
    var redeclared = false;
    if (type === 2) {
      var scope = this.currentScope();
      redeclared = scope.lexical.indexOf(name) > -1 || scope.functions.indexOf(name) > -1 || scope.var.indexOf(name) > -1;
      scope.lexical.push(name);
    } else if (type === 3) {
      var scope$2 = this.currentScope();
      if (this.treat) { redeclared = true; }
      else { redeclared = false; }
      this.currentScope().functions.push(name);
    } else {
      for (var i = this.scopeStack.length - 1; i >= 0; --i) {
        var scope$3 = this.scopeStack[i];
        if (scope$3.lexical.indexOf(name) > -1 || !this.treatIn(scope$3) && scope$3.functions.indexOf(name) > -1) { redeclared = true; break; }
        scope$3.var.push(name);
        if (scope$3.flags & 1) { break; }
      }
    }
    if (redeclared) { this.count++; }
  };
  class Sub extends Parser { constructor(o, i) { super(o, i); this.extra = 1; } }
  return { Parser, Sub };
})();
const N = ['a', 'b', 'c', 'dd', 'e', 'fgh'];
const show = (p) => p.count + ':' + p.scopeStack.map((s) => s.flags + '/' + s.var + '/' + s.lexical + '/' + s.functions).join('|');
function one(i) {
  const p = i % 3 ? new Parser(N, 'x') : new Sub(N, 'y');
  for (let k = 0; k < 14; k++) { if (k === 4) p.enterScope(0); if (k === 10) p.exitScope(); p.declareName(N[(i + k * 5) % 6], 1 + (i + k) % 3, k); }
  return show(p);
}
for (let i = 0; i < 2500; i++) [i].forEach((v) => mix(one(v)));
out.push(h);
if (!TRAIN) { side = true; for (let i = 0; i < 24; i++) out.push(one(i)); }
globalThis.result = out.join('\n');
