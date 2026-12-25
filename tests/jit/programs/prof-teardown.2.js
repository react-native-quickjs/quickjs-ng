(function () {
  var r;
  var f4 = function (n) { var out = "?"; Array.fromAsync([1, 2, 3]).then(function (a) { out = a.join(","); }); return function () { return out; }; };
  for (var k = 0; k < 200; k++) r = f4(0);
})();
