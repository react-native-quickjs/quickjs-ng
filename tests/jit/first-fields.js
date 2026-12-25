// The first run of a class's field initialiser, when the saved code is asked whether it knows it but cannot be used yet: the new object has to
// arrive as `this`. When that comes together depends on how often the JIT looks (QJS_JIT_TICK=7, 10 and 17 did it).
if (typeof print === "undefined") globalThis.print = console.log;
var __seen = [];
function show(v, d) {
  switch (typeof v) {
    case 'number': return Object.is(v, -0) ? '-0' : String(v);
    case 'string': return JSON.stringify(v);
    case 'function': return 'function:' + typeof v.name;
    case 'boolean': return String(v);
  }
  if (d > 4 || __seen.indexOf(v) >= 0) return '<cycle-or-deep>';
  __seen.push(v);
  try {
    if (ArrayBuffer.isView(v)) return Object.prototype.toString.call(v) + '[' + Array.prototype.map.call(v, function (x) { return show(x); }).join(',') + ']';
    var keys = Reflect.ownKeys(v), o = [];
    for (var j = 0; j < keys.length && j < 40; j++) {
      var desc = Object.getOwnPropertyDescriptor(v, keys[j]);
      var kk = typeof keys[j] === 'symbol' ? show(keys[j]) : keys[j];
      o.push(kk + ':' + (desc && 'value' in desc ? show(desc.value, d + 1) : '<accessor>'));
    }
    var p = Object.getPrototypeOf(v);
    return (p === Object.prototype ? '' : p === null ? 'null-proto' : '~') + '{' + o.join(',') + '}';
  } finally { __seen.pop(); }
}
function out(label, v) { print(label + ' = ' + show(v)); }
function __ap(x) {
  print('@ap ' + show(x));
  return x;
}
function err(label, e) { print(label + ' ! ' + (e && typeof e === 'object' && e.constructor ? e.constructor.name : typeof e)); }
function t0() {
var d = new Date(Date.UTC(2024, 1, 29, 12));
e.setUTCMonth(e.getUTCMonth() + 3); out('t0.set', e.getTime());
}
try { t0(); } catch (e) { err('t0.top', e); }
function t1() {
class A {
  #p = (__ap(Math.tanh((~ ('\ud800' * 'Infinity')))) ^ Number.EPSILON); static s = 10; x;
  constructor(v) { this.x = v; }
  get p() { return this.#p; } set p(v) { this.#p = v; }
  static isA(o) { return #p in o; }
  m(k) { return [this.x, k, this.#priv()]; }
  #priv() { return typeof this.x; }
  static { A.init = A.s + 1; }
}
class B extends A {
  constructor(v) { super(v * 2); this.y = super.m(({toString() { return 'ts'; }})); }
  m(k) { return ['B', super.m(k)]; }
  static make() { return new this([1, 2, 3]); }
}
var b = B.make();
out('t1.b', b); out('t1.m', b.m((('\u{1F600}' / (Boolean(31) >>> __ap(Math.log1p((-1))))) >> ((typeof  Symbol.iterator) | (0.1 + 0.2))))); out('t1.p', b.p); b.p = __ap(Math.sin(String(([] ? ('ß' * 1e-7) : ('ß' ^ 10n))).at(String((2147483648 ? [, 1] : 1.5)).charCodeAt((4294967295 >> undefined))))); out('t1.p2', b.p);
out('t1.isA', [A.isA(b), A.isA({}), b instanceof A, Object.getPrototypeOf(B) === A, A.init]);
try { out('t1.call', A()); } catch (e) { err('t1.call', e); }
try { out('t1.priv', A.prototype.m.call({x: 1})); } catch (e) { err('t1.priv', e); }
var objs = [new A(1), new B(2), new A('s'), b];
var hot = 0; for (var i = 0; i < 2000; i++) hot += objs[i & 3].m(i).length;
}
try { t1(); } catch (e) { print(e.message + ' ' + e.stack); }
function t2() {
function f(k) {
  outer: for (var i = 0; i < 4; i++) {
    try {
    } catch (e) { note('c' + e.constructor.name); break outer; }
  }
}
}
function t8() {
}
function t9() {
}
