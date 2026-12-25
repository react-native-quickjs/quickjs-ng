(function (e) {
  var r = new Map(), s = [], v = new Map();
  function p(t) { return { localId: t, segmentId: 0 }; }
  e.__d = function (factory, id, deps) { r.set(id, { factory: factory, dependencyMap: deps, isInitialized: false, hasError: false, publicModule: { exports: {} } }); };
  e.__r = function (t) { var o = r.get(t); return o && o.isInitialized ? o.publicModule.exports : h(t, o); };
  var i = e.__r, a = null, l = null;
  function h(t, o) {
    if (!o && s.length > 0) { var n = v.get(t) ?? 0, u = s[n]; null != u && (u(t), o = r.get(t), v.delete(t)); }
    var d = e.nativeRequire;
    if (!o && d) { var f = p(t), c = f.segmentId; d(f.localId, c), o = r.get(t); }
    if (!o) throw Error('Requiring unknown module "' + t + '".');
    if (o.hasError) throw o.error;
    o.isInitialized = !0;
    var h = o, g = h.factory, m = h.dependencyMap;
    try { var _ = o.publicModule; return _.id = t, g(e, i, a, l, _, _.exports, m), o.factory = void 0, o.dependencyMap = void 0, _.exports; }
    catch (e) { throw o.hasError = !0, o.error = e, o.isInitialized = !1, o.publicModule.exports = void 0, e; }
  }
})(globalThis);
var N = 400;
for (var k = 0; k < N; k++) {
  (function (k) {
    __d(function (g, req, a, l, mod, exp, deps) {
      var sum = 0;
      for (var j = 0; j < deps.length; j++) sum += req(deps[j]).v;
      exp.v = sum + k;
    }, k, k > 0 ? [k - 1] : []);
  })(k);
}
globalThis.result = __r(N - 1).v;
