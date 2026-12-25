(function () {
  function P(x) { this.x = x; }
  P.prototype.get = function () { return this.x; };
  var s = 0;
  for (var i = 0; i < 300; i++) { var p = new P(i); s += p.get(); }
  return s;
})();
