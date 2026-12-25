  var S = Symbol('s'), log = 0;
  var get = [function (o) { return o.a; }, function (o) { return o.b; }, function (o) { return o.m; }, function (o) { return o.length; },
             function (o) { return o[S]; }, function (o) { return o?.c?.d; }];
  var call = [function (o) { return o.m(1); }, function (o) { return o.a(2, 3); }, function (o) { return o.toString(); },
              function (o) { return o.hasOwnProperty('a'); }, function (o) { return o.c.m(4); }, function (o, a) { return o.m(...a); }];
  var put = [function (o, v) { o.a = v; }, function (o, v) { 'use strict'; o.b = v; }, function (o, v) { o.m = v; }, function (o, v) { o.z = v; }];
  var gA = 1, gF = function (x) { return x + 1; };
  var glob = [function () { return gA; }, function (v) { gA = v; }, function () { return typeof gB; }, function () { return gB; }, function (v) { gB = v; },
              function () { return gF(1); }, function (v) { 'use strict'; gB = v; }];
  function m(x) { log++; return x; }
  function one(kind, i, o, v) {
    switch (kind) {
      case 0: return get[i % 6](o);
      case 1: return call[i % 6](o, [1, 2]);
      case 2: return put[i % 4](o, v);
      case 3: return typeof o;
      default: return glob[i % 7](v);
    }
  }
  function mk(i) {
    switch (i % 5) {
      case 0: return { a: m, b: 2, m: m, c: { m: m, d: 1 } };
      case 1: return [m, 2, 3];
      case 2: return { m: m, a: m, c: { d: 4, m: m }, [S]: 5 };
      case 3: return Object.create({ a: m, m: m, c: { m: m } });
      default: return 'text';
    }
  }
  var out = [], i, r, h = 0, x = 7, pool = [mk(0), mk(1), mk(2), mk(3), mk(4)];
  function rnd(n) { x = (Math.imul(x, 1103515245) + 12345) >>> 0; return (x >>> 8) % n; }
  for (i = 0; i < 60000; i++) {
    try { r = one(rnd(5), rnd(30), pool[rnd(5)], rnd(9) === 0 ? m : i & 63); } catch (e) { r = e.name; }
    if (typeof r === 'number') h = (h + r) | 0; else if (typeof r === 'string') h = (h + r.length) | 0;
    if (i % 5000 < 12) out.push(typeof r === 'function' ? 'f' : typeof r === 'object' ? 'o' : String(r));
  }
  print(h + ' ' + log + ' ' + out.join());
