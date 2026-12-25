(function () {
  class A { constructor(a, b) { this.b = a + b; } }
  class B { constructor(a, b) {
    const g = () => new.target; const h = () => super.toString; const k = () => this; const m = () => a + b;
    this.b = arguments.length + (h() ? 1 : 0) + (g() === B ? 1 : 0) + (k() === this ? 1 : 0) + (m() ? 0 : 1);
  } }
  class C { constructor(a, b) { const g = () => new.target; const h = () => super.toString; const k = () => this;
    this.b = arguments.length + (h() ? 1 : 0) + (g() === C ? 1 : 0) + (k() === this ? 1 : 0); } }
  class D extends A { constructor(a, b) {
    const g = () => new.target; const h = () => super.toString; const k = () => this; const m = () => a + b;
    super(a, b); this.c = arguments.length + (h() ? 1 : 0) + (g() === D ? 1 : 0) + (k() === this ? 1 : 0) + m();
  } }
  function kind(f) { try { return 'returned ' + typeof f(); } catch (e) { return e.name + ': ' + e.message; } }
  var out = {}, sum = 0, k, list = [3, 1, 2], pair = [1, 2, 3, 4];
  var boxA = { fA: A }, getA = Object.defineProperty({}, 'gA', { get: A });
  function WA() { this.initA.apply(this, arguments); }
  WA.prototype.initA = A;
  var sitesA = {
    'new': function () { return new A(1, 2, 3, 4).b === 'xA'; },
    construct: function () { return Reflect.construct(A, pair).b === 'xA'; },
    plain: function () { return A(1, 2, 3, 4) === 'xA'; },
    few: function () { return A(1) === 'xA'; },
    method: function () { return boxA.fA(1, 2, 3, 4) === 'xA'; },
    call: function () { return A.call(boxA, 1, 2, 3, 4) === 'xA'; },
    apply: function () { return A.apply(boxA, pair) === 'xA'; },
    spread: function () { return A(...pair) === 'xA'; },
    reflect: function () { return Reflect.apply(A, boxA, pair) === 'xA'; },
    wrapper: function () { return new WA(1, 2, 3, 4) === 'xA'; },
    getter: function () { return getA.gA === 'xA'; },
    map: function () { return list.map(A) === 'xA'; },
    forEach: function () { return list.forEach(A) === 'xA'; },
    reduce: function () { return list.reduce(A, 0) === 'xA'; },
    sort: function () { return list.sort(A) === 'xA'; },
    replace: function () { return 'abc'.replace(/b/, A) === 'xA'; },
    from: function () { return Array.from(list, A) === 'xA'; }
  };
  for (k = 0; k < 300; k++) sum += new A(k & 7, 2, 3).b;
  for (k = 0; k < 60; k++) for (var nA in sitesA) out['A ' + nA + ' ' + kind(sitesA[nA])] = 1;
  var boxB = { fB: B }, getB = Object.defineProperty({}, 'gB', { get: B });
  function WB() { this.initB.apply(this, arguments); }
  WB.prototype.initB = B;
  var sitesB = {
    'new': function () { return new B(1, 2, 3, 4).b === 'xB'; },
    construct: function () { return Reflect.construct(B, pair).b === 'xB'; },
    plain: function () { return B(1, 2, 3, 4) === 'xB'; },
    few: function () { return B(1) === 'xB'; },
    method: function () { return boxB.fB(1, 2, 3, 4) === 'xB'; },
    call: function () { return B.call(boxB, 1, 2, 3, 4) === 'xB'; },
    apply: function () { return B.apply(boxB, pair) === 'xB'; },
    spread: function () { return B(...pair) === 'xB'; },
    reflect: function () { return Reflect.apply(B, boxB, pair) === 'xB'; },
    wrapper: function () { return new WB(1, 2, 3, 4) === 'xB'; },
    getter: function () { return getB.gB === 'xB'; },
    map: function () { return list.map(B) === 'xB'; },
    forEach: function () { return list.forEach(B) === 'xB'; },
    reduce: function () { return list.reduce(B, 0) === 'xB'; },
    sort: function () { return list.sort(B) === 'xB'; },
    replace: function () { return 'abc'.replace(/b/, B) === 'xB'; },
    from: function () { return Array.from(list, B) === 'xB'; }
  };
  for (k = 0; k < 300; k++) sum += new B(k & 7, 2, 3).b;
  for (k = 0; k < 60; k++) for (var nB in sitesB) out['B ' + nB + ' ' + kind(sitesB[nB])] = 1;
  var boxC = { fC: C }, getC = Object.defineProperty({}, 'gC', { get: C });
  function WC() { this.initC.apply(this, arguments); }
  WC.prototype.initC = C;
  var sitesC = {
    'new': function () { return new C(1, 2, 3, 4).b === 'xC'; },
    construct: function () { return Reflect.construct(C, pair).b === 'xC'; },
    plain: function () { return C(1, 2, 3, 4) === 'xC'; },
    few: function () { return C(1) === 'xC'; },
    method: function () { return boxC.fC(1, 2, 3, 4) === 'xC'; },
    call: function () { return C.call(boxC, 1, 2, 3, 4) === 'xC'; },
    apply: function () { return C.apply(boxC, pair) === 'xC'; },
    spread: function () { return C(...pair) === 'xC'; },
    reflect: function () { return Reflect.apply(C, boxC, pair) === 'xC'; },
    wrapper: function () { return new WC(1, 2, 3, 4) === 'xC'; },
    getter: function () { return getC.gC === 'xC'; },
    map: function () { return list.map(C) === 'xC'; },
    forEach: function () { return list.forEach(C) === 'xC'; },
    reduce: function () { return list.reduce(C, 0) === 'xC'; },
    sort: function () { return list.sort(C) === 'xC'; },
    replace: function () { return 'abc'.replace(/b/, C) === 'xC'; },
    from: function () { return Array.from(list, C) === 'xC'; }
  };
  for (k = 0; k < 300; k++) sum += new C(k & 7, 2, 3).b;
  for (k = 0; k < 60; k++) for (var nC in sitesC) out['C ' + nC + ' ' + kind(sitesC[nC])] = 1;
  var boxD = { fD: D }, getD = Object.defineProperty({}, 'gD', { get: D });
  function WD() { this.initD.apply(this, arguments); }
  WD.prototype.initD = D;
  var sitesD = {
    'new': function () { return new D(1, 2, 3, 4).b === 'xD'; },
    construct: function () { return Reflect.construct(D, pair).b === 'xD'; },
    plain: function () { return D(1, 2, 3, 4) === 'xD'; },
    few: function () { return D(1) === 'xD'; },
    method: function () { return boxD.fD(1, 2, 3, 4) === 'xD'; },
    call: function () { return D.call(boxD, 1, 2, 3, 4) === 'xD'; },
    apply: function () { return D.apply(boxD, pair) === 'xD'; },
    spread: function () { return D(...pair) === 'xD'; },
    reflect: function () { return Reflect.apply(D, boxD, pair) === 'xD'; },
    wrapper: function () { return new WD(1, 2, 3, 4) === 'xD'; },
    getter: function () { return getD.gD === 'xD'; },
    map: function () { return list.map(D) === 'xD'; },
    forEach: function () { return list.forEach(D) === 'xD'; },
    reduce: function () { return list.reduce(D, 0) === 'xD'; },
    sort: function () { return list.sort(D) === 'xD'; },
    replace: function () { return 'abc'.replace(/b/, D) === 'xD'; },
    from: function () { return Array.from(list, D) === 'xD'; }
  };
  for (k = 0; k < 300; k++) sum += new D(k & 7, 2, 3).b;
  for (k = 0; k < 60; k++) for (var nD in sitesD) out['D ' + nD + ' ' + kind(sitesD[nD])] = 1;
  print(sum); print(Object.keys(out).join('\n'));
})();
